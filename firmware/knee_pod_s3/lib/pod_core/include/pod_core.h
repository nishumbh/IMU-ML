/* Pure C core for the knee pod firmware: no Arduino, no ESP-IDF, host-testable.
 *
 * Ported from tech/iot/app/protocol.py (wire v1) and its Pairer / RequestGate
 * state machines. Only the idea is ported; MicroPython code is not.
 *
 * Wire v2, little endian (v1 packets are rejected by the version byte):
 *   request  (19 B): version u8, kind u8, session 8 B, sequence u32, ticks u32,
 *                    flags u8 (POD_REQ_*; reserved bits must be 0)
 *   response (42 B): the 18 B header (version, kind, session, sequence, ticks)
 *                    followed by ax,ay,az,gx,gy,gz float32 (m/s^2 and rad/s).
 *                    Shank ticks are diagnostic only.
 * The Python reference tech/iot/app/protocol.py is still wire v1.
 *
 * Row storage keeps the sensor's raw int16 counts. The shank float values are converted
 * back to counts with the exact inverse of the driver scale, so nothing is re-quantised
 * on the way.
 */
#ifndef POD_CORE_H
#define POD_CORE_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---- constants ------------------------------------------------------------ */
#define POD_WIRE_VERSION 2u
#define POD_KIND_REQUEST 1u
#define POD_KIND_RESPONSE 2u
#define POD_HEADER_SIZE 18u
#define POD_REQUEST_SIZE 19u  /* header + flags */
#define POD_RESPONSE_SIZE 42u

/* Request flags (byte 18 of a request) */
#define POD_REQ_RECORDING 0x01u  /* the thigh is recording: the shank should log */
#define POD_REQ_ENTER_SYNC 0x02u /* the shank should stop logging and open BLE for the phone */
#define POD_REQ_FLAGS_KNOWN (POD_REQ_RECORDING | POD_REQ_ENTER_SYNC)
#define POD_CHANNELS 12u       /* thigh ax,ay,az,gx,gy,gz then shank ax..gz */
#define POD_SESSION_LEN 8u
#define POD_SAMPLE_PERIOD_MS 40u /* 25 Hz (was 50 Hz until fw 1.1: halved for power/heat) */
#define POD_PAIR_DEADLINE_US 15000 /* must be shorter than the 40 ms period */

/* MPU6050 configuration: +/-4 g, +/-500 deg/s, DLPF 10 Hz, 25 Hz output. */
#define POD_ACCEL_LSB_PER_G 8192.0f
/* The project spec fixes 65.536 (datasheet typical 65.5; 0.07% apart). The shank
 * conversion and the host decoder use this value so raw x lsb is self-consistent. */
#define POD_GYRO_LSB_PER_DPS 65.536f
#define POD_G_MS2 9.80665f
#define POD_PI_F 3.14159265358979f
#define POD_PI_D 3.14159265358979323846

/* Row flags */
#define POD_FLAG_LINK_LOSS 0x01u   /* shank sample missing or late */
/* 0x02 and 0x04 are RESERVED: never set by this firmware (decoders must accept and ignore
 * them). A failed thigh IMU read is not a row at all (the seq is missing: GAP not_captured
 * on STREAM, a seq jump in the log); a shank that cannot read its IMU does not answer, so
 * the thigh's row carries POD_FLAG_LINK_LOSS. */
#define POD_FLAG_RESERVED_02 0x02u
#define POD_FLAG_RESERVED_04 0x04u
#define POD_FLAG_LOG_DROP 0x08u    /* flash log only: rows before this one were dropped
                                      because the log queue was full */
#define POD_FLAG_MARK_ZERO 0x10u   /* MARK kind 1: the wearer stands still for the knee zero
                                      (first row with seq >= the MARK seq) */
#define POD_FLAG_MARK_MARKER 0x20u /* MARK kind 2 "marker": a plain time marker */

/* ---- raw IMU conversion --------------------------------------------------- */
/* Signed 16-bit counts -> SI units, and back (round to nearest). */
float pod_accel_to_ms2(int16_t counts);
float pod_gyro_to_rads(int16_t counts);
int16_t pod_accel_to_counts(float ms2);
int16_t pod_gyro_to_counts(float rads);

/* Big-endian MPU6050 register block (0x3B..0x48, 14 bytes) -> six raw counts
 * ax,ay,az,gx,gy,gz. The temperature word is skipped. */
void pod_mpu_parse_block(const uint8_t block[14], int16_t out[6]);

/* ---- session identity ------------------------------------------------------ */
/* The 8-byte session: a monotonic u32 counter (little endian, bytes 0..3; the thigh
 * keeps it in NVS and adds 1 per boot) followed by 4 random bytes. One power-on of the
 * thigh = one session. Counter 0 is never used. */
void pod_session_make(uint8_t out[8], uint32_t counter, const uint8_t rand4[4]);
uint32_t pod_session_counter(const uint8_t session[8]);

/* ---- packets -------------------------------------------------------------- */
typedef struct {
    uint8_t kind;
    uint8_t session[POD_SESSION_LEN];
    uint32_t seq;
    uint32_t ticks;
    uint8_t flags;   /* POD_REQ_*; valid only for requests (0 for responses) */
    float values[6]; /* valid only for responses */
} pod_packet_t;

/* Encoders return the number of bytes written, or -1 on invalid input
 * (including request flags outside POD_REQ_FLAGS_KNOWN). */
int pod_encode_request(uint8_t *out, size_t cap, const uint8_t session[8],
                       uint32_t seq, uint32_t ticks, uint8_t flags);
int pod_encode_response(uint8_t *out, size_t cap, const uint8_t session[8],
                        uint32_t seq, uint32_t ticks, const float values[6]);

/* Strict decode: version, kind, exact length, reserved request flag bits and value
 * ranges are checked.
 * Returns 0 on success, -1 otherwise. */
int pod_decode(const uint8_t *data, size_t len, pod_packet_t *out);

/* Range check used by decode and by the shank before it sends. */
int pod_valid_sample(const float values[6]);

/* ---- master pairing (thigh) ----------------------------------------------- */
typedef struct {
    uint32_t timeouts;
    uint32_t paired;
    uint32_t wrong_sender;
    uint32_t invalid;
    uint32_t stale_session;
    uint32_t unmatched;
    uint32_t send_errors;
} pod_pair_counts_t;

typedef struct {
    uint8_t session[POD_SESSION_LEN];
    int has_pending;
    uint32_t pending_seq;
    int64_t pending_us;
    uint32_t pending_ticks;
    int16_t pending_thigh[6];
    uint8_t pending_flags;
    int has_last;
    uint32_t last_seq;
    pod_pair_counts_t counts;
} pod_pairer_t;

/* One merged row: thigh counts (raw) and shank counts (raw). */
typedef struct {
    uint32_t seq;
    uint32_t t_ms;     /* thigh tick, ms since session start (diagnostic) */
    uint8_t flags;     /* POD_FLAG_* */
    uint8_t pad;
    int16_t raw[POD_CHANNELS];
} pod_row_t;

void pod_pairer_init(pod_pairer_t *p, const uint8_t session[8]);

/* Called once per 50 Hz tick. Order of checks:
 *  - seq must be strictly greater than the last one (else returns -1);
 *  - the previous request must have expired (else returns -2, nothing changes);
 *  - the request is encoded into request_out (*request_len set);
 *  - an expired previous request is emitted as a loss row (returns 1).
 * Returns 0 when no row was emitted. extra_flags carries local IMU errors (row flags);
 * req_flags (POD_REQ_*) goes into the request. */
int pod_pairer_tick(pod_pairer_t *p, int64_t now_us, uint32_t seq, uint32_t ticks_ms,
                    const int16_t thigh[6], uint8_t extra_flags, uint8_t req_flags,
                    uint8_t *request_out, size_t request_cap, size_t *request_len,
                    pod_row_t *loss_row);

/* Process a received packet. sender_ok is the MAC check done by the caller.
 * Returns 1 and fills *row when a response matches the pending request and
 * arrived before its deadline. A late match is rejected (counted as unmatched);
 * the tick emits it as a loss row instead. */
int pod_pairer_accept(pod_pairer_t *p, int sender_ok, const uint8_t *data, size_t len,
                      int64_t now_us, pod_row_t *row);

/* Count a request that the radio did not accept. */
void pod_pairer_note_send_error(pod_pairer_t *p);

/* ---- slave request gate (shank) ------------------------------------------- */
typedef struct {
    uint8_t session[POD_SESSION_LEN];
    int has_session;
    int has_last;
    uint32_t last_seq;
    uint32_t floor; /* highest session counter accepted (0 = none yet) */
    uint32_t accepted, wrong_sender, invalid, new_session, replay, old_session;
} pod_gate_t;

void pod_gate_init(pod_gate_t *g);
/* Restores a previously accepted session as the current one (seq tracking restarts)
 * and sets floor to its counter. Used by the shank at boot from NVS. */
void pod_gate_restore(pod_gate_t *g, const uint8_t session[8]);

/* Accepts a valid request from the paired sender. A request whose session differs
 * from the current one (a thigh reboot or a new thigh session) is accepted and
 * becomes the current session: the sequence tracking restarts from its seq. Within a
 * session only strictly increasing seqs are accepted (older or equal = replay).
 * Returns 0 when rejected, 1 when accepted in the current session, 2 when accepted
 * as a new session. seq_out, ticks_out and flags_out may be NULL; they are written
 * only on acceptance.
 *
 * Session counter rule (closes the old-session replay hole): a request whose session
 * differs from the current one is adopted only if its session counter (the first 4
 * bytes, pod_session_counter) is strictly GREATER than the highest counter this gate
 * has accepted (floor). Otherwise it is rejected and counted in old_session. The
 * shank persists the accepted session in NVS and restores it with pod_gate_restore at
 * boot, so a shank reboot inside a thigh session keeps answering that session.
 * Limit: after pod_gate_restore the seq tracking restarts, so requests of the current
 * session recorded before the shank reboot can be replayed until the first live one. */
int pod_gate_accept(pod_gate_t *g, int sender_ok, const uint8_t *data, size_t len,
                    uint32_t *seq_out, uint32_t *ticks_out, uint8_t *flags_out);

/* ---- fixed ring of rows (PSRAM storage supplied by the caller) ------------ */
typedef struct {
    pod_row_t *buf;
    uint32_t cap;
    uint32_t head; /* next write */
    uint32_t tail; /* next read */
    uint32_t count;
    uint32_t overflow; /* rows dropped because the ring was full */
} pod_ring_t;

void pod_ring_init(pod_ring_t *r, pod_row_t *storage, uint32_t cap);
/* Returns 1 when stored, 0 when full (the row is dropped and counted). */
int pod_ring_push(pod_ring_t *r, const pod_row_t *row);
/* Returns 1 and copies the oldest row out, 0 when empty. */
int pod_ring_pop(pod_ring_t *r, pod_row_t *row);

/* ---- knee angle (complementary filter) ------------------------------------ */
/* Same convention as knee_rehab.knee_angle: tilt = atan2(-ax, az) in degrees,
 * gyro rate about +Y in rad/s equals the derivative of that tilt. Verified by
 * the host test against exact rigid-body motion. */
float pod_accel_tilt_deg(float ax, float az);

typedef struct {
    float alpha;      /* gyro weight, 0.98 by default */
    float max_gap_s;  /* longer gaps restart from the accelerometer */
    float angle_deg;  /* current filtered tilt */
    float prev_t_s;
    int has_prev;
} pod_tilt_t;

void pod_tilt_init(pod_tilt_t *f, float alpha, float max_gap_s);
/* Returns the filtered tilt (degrees) for one sample. t_s is seconds, monotonic. */
float pod_tilt_update(pod_tilt_t *f, float ax, float az, float gy_rad_s, float t_s);

/* Knee flexion = thigh tilt - shank tilt, zeroed by a standing reference: the
 * caller feeds the first standing samples through pod_knee_zero_add and then
 * calls pod_knee_zero_done. Flexion before zeroing is reported raw. */
typedef struct {
    double sum;
    uint32_t n;
    float zero_deg;
    int zeroed;
} pod_knee_zero_t;

void pod_knee_zero_init(pod_knee_zero_t *z);
void pod_knee_zero_add(pod_knee_zero_t *z, float raw_flex_deg);
void pod_knee_zero_done(pod_knee_zero_t *z);
float pod_knee_flexion(const pod_knee_zero_t *z, float raw_flex_deg);

/* ---- history indexed by seq (thigh; BLE backfill) ------------------------- */
/* Holds the most recent rows of the current session, one slot per seq
 * (slot = seq % cap). Overwrites the oldest row: it is a window, not a queue.
 * Missing seqs (no row) read back as not stored. */
typedef struct {
    pod_row_t *buf;  /* cap slots; empty slots carry seq POD_HIST_EMPTY */
    uint32_t cap;
    uint32_t first;  /* first seq of the session; earlier seqs were never captured */
    uint32_t next;   /* one past the newest stored seq */
} pod_hist_t;

#define POD_HIST_EMPTY 0xFFFFFFFFu

void pod_hist_init(pod_hist_t *h, pod_row_t *storage, uint32_t cap);
/* Empties the window and starts a new session at first_seq. */
void pod_hist_clear(pod_hist_t *h, uint32_t first_seq);
/* Returns 1 when stored. 0 when the row is before the session or older than the window. */
int pod_hist_put(pod_hist_t *h, const pod_row_t *row);
/* Returns 1 and copies the row when seq is still in the window and was stored. */
int pod_hist_get(const pod_hist_t *h, uint32_t seq, pod_row_t *out);
/* First seq still in the window (rows below it have aged out or were never captured).
 * Never POD_HIST_EMPTY: the window is EMPTY exactly when pod_hist_oldest == pod_hist_next
 * (after pod_hist_clear, and with cap 0). Status and RANGE carry these two values as is. */
uint32_t pod_hist_oldest(const pod_hist_t *h);
/* One past the newest stored seq. */
uint32_t pod_hist_next(const pod_hist_t *h);

/* ---- IMU row chunks: codec v2 (prediction + Rice coding) ------------------- */
/* A chunk holds 1..50 consecutive rows (1 s at 50 Hz) of n_ch channels (1..12),
 * raw[0..n_ch) of each row. Channel c is an accelerometer axis when (c % 6) < 3,
 * otherwise a gyro axis (6 = one pod: ax ay az gx gy gz; 12 = thigh then shank).
 * The Python mirror is tech/iot/tools/chunk_codec.py. Layout:
 *   magic    u8    0x02 (codec version)
 *   seq0     u32   seq of row 0 (little endian)
 *   t0       u32   t_ms of row 0 (little endian)
 *   n        u8    row count, 1..50
 *   n_ch     u8    channel count, 1..12
 *   flags    u8    OR of all row flags
 *   ash      u8    accel shift 0..15 (the rounding applied before encoding; 0 = lossless)
 *   gsh      u8    gyro shift 0..15
 *   [flags]  n u8  per-row flags, present only when the flags byte above is nonzero
 *                  (the OR cannot say which row)
 *   deltas   rows 1..n-1: varint (seq_i - seq_{i-1}) mod 2^32, varint (t_i - t_{i-1})
 *            mod 2^32. Varints are LEB128, minimal, at most 5 bytes.
 *   payload  bit stream, MSB first, for c = 0..n_ch-1 in order:
 *              k_c (4 bits, 0..15), then n Rice codes of zigzag(e_i) where
 *              e_0 = x_0, e_1 = x_1 - x_0, e_i = x_i - 2 x_{i-1} + x_{i-2}
 *            Rice code of u with parameter k: q = u >> k.
 *              q < 24:  q zero bits, a one bit, then the k low bits of u
 *              q >= 24: 24 zero bits, then u in 18 bits (escape; |e| <= 131070 so
 *                       zigzag(e) < 2^18). An escape with q < 24 is rejected.
 *            The encoder picks each k_c to minimise the bits (lowest k on ties).
 *            Zero padding to a whole byte; the payload must end at the CRC.
 *   crc32    u32   IEEE CRC-32 (as zlib.crc32) over every byte before it
 * Stored values are the shifted counts (x = pod_round_shift(count, shift)) and must lie
 * in [-(32768 >> shift), 32767 >> shift] so that pod_unround cannot overflow. */
#define POD_CHUNK_MAGIC 0x02u
#define POD_CHUNK_MAX_ROWS 50u
#define POD_CHUNK_MAX_CH 12u
#define POD_CHUNK_MAX_SHIFT 15u
#define POD_CHUNK_HEADER_SIZE 14u
#define POD_CHUNK_CRC_SIZE 4u
#define POD_CHUNK_RICE_ESC_ZEROS 24u
#define POD_CHUNK_RICE_ESC_BITS 18u
/* Worst case of the encoder: 14 + 50 flags + 49 * 10 delta bytes + payload + 4. With
 * k = 15 every code is at most 23 bits, so a channel costs at most 4 + 50 * 23 bits:
 * 12 channels = 13848 bits = 1731 bytes. */
#define POD_CHUNK_MAX_BYTES 2289u

/* Negative return codes of the chunk codec. */
#define POD_CHUNK_ERR_ARG (-1)      /* NULL pointer, n == 0 or n > 50, bad n_ch or shift */
#define POD_CHUNK_ERR_SPACE (-2)    /* output buffer too small */
#define POD_CHUNK_ERR_TRUNC (-3)    /* input ends inside a field or a code */
#define POD_CHUNK_ERR_CRC (-4)      /* CRC mismatch */
#define POD_CHUNK_ERR_VARINT (-5)   /* over-long or non-minimal varint */
#define POD_CHUNK_ERR_RANGE (-6)    /* value outside the shifted int16 range */
#define POD_CHUNK_ERR_COUNT (-7)    /* row count 0, above 50 or above max_rows */
#define POD_CHUNK_ERR_TRAILING (-8) /* payload not consumed exactly, or nonzero padding */
#define POD_CHUNK_ERR_FLAGS (-9)    /* header flags do not equal the OR of row flags */
#define POD_CHUNK_ERR_FORMAT (-10)  /* bad magic, n_ch outside 1..12 or shift above 15 */
#define POD_CHUNK_ERR_CODE (-11)    /* non-canonical Rice escape */

typedef struct {
    uint8_t n_ch;        /* 1..12 */
    uint8_t accel_shift; /* 0..15 */
    uint8_t gyro_shift;  /* 0..15 */
} pod_chunk_fmt_t;

/* IEEE CRC-32 (reflected, poly 0xEDB88320, init and final xor 0xFFFFFFFF). */
uint32_t pod_crc32(const uint8_t *data, size_t len);
/* Running CRC-32 like zlib.crc32(data, crc): start with crc = 0 and feed the parts in
 * order; the result equals pod_crc32 over the concatenation. */
uint32_t pod_crc32_update(uint32_t crc, const uint8_t *data, size_t len);

/* Rounding for the log writer (not the live stream): round half up of v / 2^k
 * (floor(v / 2^k + 1/2)), saturated to [-(32768 >> k), 32767 >> k]. k = 0 returns v;
 * k above 15 is treated as 15. */
int16_t pod_round_shift(int16_t v, unsigned k);
/* Inverse for decoders: v * 2^k, saturated to int16 (exact for values in range). */
int16_t pod_unround(int16_t v, unsigned k);
/* Shift that applies to channel c under fmt (accel when c % 6 < 3). */
unsigned pod_chunk_shift(const pod_chunk_fmt_t *fmt, unsigned c);

/* Encodes rows[0..n), channels raw[0..fmt->n_ch), into out. The values must already
 * be shifted (pod_round_shift) when fmt carries a shift. Returns the bytes written or
 * a POD_CHUNK_ERR_*. Only seq, t_ms, flags and raw[0..n_ch) are read. */
int pod_chunk_encode(const pod_row_t *rows, size_t n, const pod_chunk_fmt_t *fmt,
                     uint8_t *out, size_t out_cap);

/* Decodes one chunk into out_rows (room for max_rows rows). raw[0..n_ch) receive the
 * stored (shifted) values, raw[n_ch..12) and pad are 0; fmt_out (may be NULL) gets
 * n_ch and the shifts. Returns the row count (1..max_rows) or a POD_CHUNK_ERR_*. On
 * error out_rows may hold partly written rows. The input is never read past len and
 * the work is bounded by len. */
int pod_chunk_decode(const uint8_t *in, size_t len, pod_row_t *out_rows, size_t max_rows,
                     pod_chunk_fmt_t *fmt_out);

/* ---- flash log segments ----------------------------------------------------- */
/* Each pod logs only its OWN 6 channels to LittleFS (partition "log"). A segment file
 * /s/<session counter 8 hex>_<segment 4 hex>.kpl (.kpa once the phone acked it) is:
 *   header  POD_SEG_HEADER_SIZE (80) bytes, little endian:
 *     0  magic "KPL1"           4  version u8 (1)       5  role u8 (1 thigh, 2 shank)
 *     6  header_len u16 (80)    8  session 8 B (counter u32 LE + 4 random)
 *     16 segment u16            18 n_ch u8 (6)          19 exercise u8 (0xFF unknown)
 *     20 first_seq u32          24 first_t_ms u32       28 sample_hz u16 (50)
 *     30 accel_shift u8 (3)     31 gyro_shift u8 (1)
 *     32 accel_lsb_per_g f32 (8192)                     36 gyro_lsb_per_dps f32 (65.536)
 *     40 calib_version u16 (0 = none)  42 calib_offset 6 x i16  54 gyro_bias 3 x i16
 *     60 time_unix_s u32 (0 = unknown) 64 time_unix_ms u16      66 time_t_ms u32
 *     70 reserved 6 B (zero)    76 crc32 u32 over bytes 0..75
 *   frames  back to back: len u16 LE, then one codec v2 chunk of len bytes (n_ch 6,
 *           values rounded with pod_round_shift by the header shifts).
 * The length prefix is needed because a chunk is not self-delimiting (its CRC sits at
 * the end). A frame that does not check (bad length, format or CRC) is skipped: readers
 * resynchronise at the next byte offset where a whole frame checks (pod_seg_resync; its
 * CRC-32 makes a false match negligible), report the skipped bytes as a gap and continue.
 * Bytes after the last frame that checks are a torn tail: the pod truncates the file to
 * the end of that frame at mount (power cut) and serves only that size. */
#define POD_SEG_MAGIC "KPL1"
#define POD_SEG_VERSION 1u
#define POD_SEG_HEADER_SIZE 80u
#define POD_SEG_FRAME_PREFIX 2u
#define POD_SEG_EXERCISE_UNKNOWN 0xFFu
#define POD_SEG_ROLE_THIGH 1u
#define POD_SEG_ROLE_SHANK 2u
#define POD_LOG_ACCEL_SHIFT 3u
#define POD_LOG_GYRO_SHIFT 1u
#define POD_LOG_CHANNELS 6u
#define POD_SEG_NAME_MAX 24u /* "/s/xxxxxxxx_xxxx.kpl" + NUL = 21 */

typedef struct {
    uint8_t version;
    uint8_t role;
    uint8_t session[POD_SESSION_LEN];
    uint16_t segment;
    uint8_t n_ch;
    uint8_t exercise;
    uint32_t first_seq;
    uint32_t first_t_ms;
    uint16_t sample_hz;
    uint8_t accel_shift;
    uint8_t gyro_shift;
    float accel_lsb_per_g;
    float gyro_lsb_per_dps;
    uint16_t calib_version;
    int16_t calib_offset[6];
    int16_t gyro_bias[3];
    uint32_t time_unix_s;
    uint16_t time_unix_ms;
    uint32_t time_t_ms;
} pod_seg_header_t;

/* Fills the fixed fields (version, n_ch 6, 50 Hz, LSBs, log shifts, no calibration,
 * no time anchor, exercise unknown). The caller sets role, session, segment, seqs. */
void pod_seg_header_defaults(pod_seg_header_t *h);
/* Writes POD_SEG_HEADER_SIZE bytes. Returns the size, or -1 on a NULL or short buffer. */
int pod_seg_header_put(uint8_t *out, size_t cap, const pod_seg_header_t *h);
/* Returns 0 when valid; -1 short/NULL, -2 magic, -3 version or length, -4 CRC,
 * -5 n_ch or shift out of range. */
int pod_seg_header_get(const uint8_t *in, size_t len, pod_seg_header_t *h);

/* One frame at in[0..avail): length prefix, then a chunk of format fmt (n_ch and both
 * shifts must match; fmt NULL accepts any valid format). Returns 2 + len for a whole frame
 * that decodes (rows, *n_rows filled; rows needs POD_CHUNK_MAX_ROWS slots), 0 when the
 * bytes cannot start a frame, -1 when more bytes are needed to decide (avail too short). */
int pod_seg_frame_check(const uint8_t *in, size_t avail, const pod_chunk_fmt_t *fmt,
                        pod_row_t *rows, int *n_rows);
/* First offset q in [from, len) at which a frame checks (pod_seg_frame_check > 0), or, when
 * final is 0 (more bytes follow in[len..)), may check once more bytes are read (-1).
 * final 1: in[len) is the end of the file, so "needs more" counts as no frame. Returns
 * len when there is none. rows: scratch of POD_CHUNK_MAX_ROWS rows. */
size_t pod_seg_resync(const uint8_t *in, size_t len, size_t from, int final,
                      const pod_chunk_fmt_t *fmt, pod_row_t *rows);

/* "/s/%08x_%04x.kpl" (or .kpa when acked). Returns the length or -1. */
int pod_seg_name(char *out, size_t cap, uint32_t counter, uint16_t segment, int acked);
/* Parses a bare file name ("0000002a_0003.kpl", no directory). Returns 0 and fills the
 * outputs, or -1 if the name is not a segment file. Hex is lower case only. */
int pod_seg_parse_name(const char *name, uint32_t *counter, uint16_t *segment, int *acked);

/* Rotation choice. Segments are ordered by (counter, segment). locked entries (the
 * open segment, or one being read over BLE) are never picked. Picks the oldest acked
 * segment; if none, the oldest unlocked one and sets *unsynced = 1 (the caller counts
 * it as "overwritten unsynced"). Returns the index, or -1 if nothing can be deleted. */
typedef struct {
    uint32_t counter;
    uint16_t segment;
    uint8_t acked;
    uint8_t locked;
} pod_seg_info_t;
int pod_seg_pick_victim(const pod_seg_info_t *segs, size_t n, int *unsynced);

/* ---- BLE record stream (thigh -> host) ------------------------------------ */
/* The data characteristic carries a byte stream of records. Each record is
 * type u8, payload length u8, payload. Notifications cut the stream at any byte
 * (ATT MTU - 3); the host reassembles it. All integers little endian. */
#define POD_BLE_REC_ROW 0x01u   /* payload 33 B: seq u32, t_ms u32, flags u8, raw 12 x i16 */
#define POD_BLE_REC_END 0x02u   /* payload 4 B: next u32 (resume point for the next request) */
#define POD_BLE_REC_GAP 0x03u   /* payload 9 B: first u32, count u32, reason u8 */
#define POD_BLE_REC_EVENT 0x04u /* payload 5 B: seq u32, exercise code u8 (effective from seq) */
#define POD_BLE_REC_RANGE 0x05u /* payload 8 B: oldest u32, next u32 (window at stream start) */
/* Storage records (answers to the 0x10..0x14 opcodes). */
#define POD_BLE_REC_SEG 0x06u     /* payload 19 B: session u32, segment u16, size u32,
                                     first_seq u32, last_seq u32, acked u8 */
#define POD_BLE_REC_SEGDATA 0x07u /* payload 5..204 B: offset u32, 1..200 file bytes */
#define POD_BLE_REC_SEGEND 0x08u  /* payload 14 B: session u32, segment u16, size u32,
                                     crc32 u32 of the whole served file */
#define POD_BLE_REC_ERROR 0x09u   /* payload 8 B: opcode u8, code u8, session u32, segment u16 */
#define POD_BLE_REC_LISTEND 0x0Au /* payload 2 B: count u16 (SEG records sent) */
#define POD_BLE_REC_OK 0x0Bu      /* payload 7 B: opcode u8, session u32, segment u16 */
#define POD_BLE_SEG_PAYLOAD 19u
#define POD_BLE_SEGDATA_MAX 200u
#define POD_BLE_SEGEND_PAYLOAD 14u
#define POD_BLE_ERROR_PAYLOAD 8u
#define POD_BLE_LISTEND_PAYLOAD 2u
#define POD_BLE_OK_PAYLOAD 7u
#define POD_BLE_MAX_STORE_RECORD 206u /* SEGDATA with 200 bytes */
/* ERROR codes */
#define POD_BLE_ERR_NOT_FOUND 1u  /* no such segment */
#define POD_BLE_ERR_NOT_SEALED 2u /* the segment is still being written */
#define POD_BLE_ERR_NOT_ACKED 3u  /* DELETE of a segment the phone has not acked */
#define POD_BLE_ERR_RANGE 4u      /* READ offset beyond the segment size */
#define POD_BLE_ERR_IO 5u         /* flash read, rename or delete failed */
#define POD_BLE_ERR_NO_LOG 6u     /* the log file system is not mounted */
/* Setup opcodes (0x20..0x23). session and segment are 0 unless noted. */
#define POD_BLE_ERR_RECORDING 7u     /* refused while recording: send STOP first */
#define POD_BLE_ERR_NOT_RECORDING 8u /* MARK while not recording */
#define POD_BLE_ERR_BAD_ARG 9u       /* wrong length or invalid field; segment = detail code */
#define POD_BLE_ERR_WRONG_ROLE 10u   /* PROVISION blob role differs from the flashed role */
#define POD_BLE_ERR_NOT_STILL 11u    /* CAL_STILL rejected; the CAL record says why */
#define POD_BLE_ERR_NOT_READY 12u    /* not provisioned, IMU or sampler not running, busy */
#define POD_BLE_ERR_NOT_SUPPORTED 13u /* opcode not served by this pod's role (shank: START,
                                         STOP, EXERCISE, STREAM, MARK, SHANK_SYNC, WIFI_*), or
                                         an unknown opcode */
#define POD_BLE_ERR_QUEUE_FULL 14u   /* the pod's job queue was full: nothing was done, retry */
#define POD_BLE_ERR_BUSY 15u         /* STREAM while a STREAM runs; START while CAL_STILL runs */
#define POD_BLE_ERR_NOT_CALIBRATED 16u /* GETCAL: no calibration stored */
#define POD_BLE_ERR_BATTERY 17u      /* reserved, no longer sent: the battery-critical refusal was removed */
/* Detail codes (ERROR segment field) for bad_arg on the opcodes without their own table. */
#define POD_BLE_DETAIL_LENGTH 1u     /* wrong write length */
#define POD_BLE_DETAIL_VALUE 2u      /* an argument out of range (EXERCISE code > 3) */
#define POD_BLE_ROW_PAYLOAD 33u
#define POD_BLE_MAX_RECORD 35u
/* GAP reasons */
#define POD_BLE_GAP_AGED 0u          /* was in the session but has left the RAM window */
#define POD_BLE_GAP_NOT_CAPTURED 1u  /* no row exists: before START, or the IMU read failed */
#define POD_BLE_GAP_SYNC 2u          /* thigh: not recorded because a Wi-Fi sync ran (the seqs
                                        between the sync's STOP and its resumed START) */

/* Each encoder writes one whole record and returns its length, or -1 if cap is too small. */
int pod_ble_put_row(uint8_t *out, size_t cap, const pod_row_t *row);
int pod_ble_put_gap(uint8_t *out, size_t cap, uint32_t first, uint32_t count, uint8_t reason);
int pod_ble_put_event(uint8_t *out, size_t cap, uint32_t seq, uint8_t exercise);
int pod_ble_put_end(uint8_t *out, size_t cap, uint32_t next);
int pod_ble_put_range(uint8_t *out, size_t cap, uint32_t oldest, uint32_t next);
int pod_ble_put_seg(uint8_t *out, size_t cap, uint32_t session, uint16_t segment, uint32_t size,
                    uint32_t first_seq, uint32_t last_seq, uint8_t acked);
/* n must be 1..POD_BLE_SEGDATA_MAX, else -1. */
int pod_ble_put_segdata(uint8_t *out, size_t cap, uint32_t offset, const uint8_t *data, size_t n);
int pod_ble_put_segend(uint8_t *out, size_t cap, uint32_t session, uint16_t segment,
                       uint32_t size, uint32_t crc);
int pod_ble_put_error(uint8_t *out, size_t cap, uint8_t opcode, uint8_t code, uint32_t session,
                      uint16_t segment);
int pod_ble_put_listend(uint8_t *out, size_t cap, uint16_t count);
int pod_ble_put_ok(uint8_t *out, size_t cap, uint8_t opcode, uint32_t session, uint16_t segment);

/* ---- BLE control and status ----------------------------------------------- */
/* Control characteristic (write with response). Byte 0 is the opcode.
 * Every write gets exactly one TERMINAL answer record on the data characteristic: OK or
 * ERROR for most opcodes; LISTEND (LIST), SEGEND (READ), END (STREAM), INFO (GETINFO) and CAL
 * (GETCAL) on success, ERROR otherwise. Answers leave in the order the writes arrived (pod
 * side: tickets, pod_rq_*). ERROR queue_full means the command was not run at all. */
#define POD_BLE_CMD_START 0x01u    /* [1] OK(session counter, 0), or ERROR recording (already),
                                      not_ready (unprovisioned, no RAM window, Wi-Fi sync),
                                      busy (CAL_STILL running), battery */
#define POD_BLE_CMD_STOP 0x02u     /* [1] OK(session counter, 0) (also when it ends a Wi-Fi
                                      sync), or ERROR not_recording */
#define POD_BLE_CMD_EXERCISE 0x03u /* [2] code u8 (0 none, 1 squat, 2 extension, 3 gait):
                                      OK(session counter, segment = code), or ERROR bad_arg
                                      (detail 2) / not_ready (Wi-Fi sync) */
#define POD_BLE_CMD_STREAM 0x04u   /* [5] start_seq u32: RANGE .. END, or ERROR busy */
/* Flash log (exact lengths including the opcode byte in brackets). Answers go on the
 * data characteristic; every failure is an ERROR record. */
#define POD_BLE_CMD_LIST 0x10u   /* [1] SEG per sealed segment, then LISTEND */
#define POD_BLE_CMD_READ 0x11u   /* [11] session u32, segment u16, offset u32: SEGDATA
                                    from offset to the end, then SEGEND */
#define POD_BLE_CMD_ACK 0x12u    /* [7] session u32, segment u16: mark synced; OK */
#define POD_BLE_CMD_DELETE 0x13u /* [7] session u32, segment u16: only if acked; OK */
#define POD_BLE_CMD_TIME 0x14u   /* [7] unix seconds u32, ms u16: time anchor; EVENT + OK */
#define POD_BLE_LEN_LIST 1u
#define POD_BLE_LEN_READ 11u
#define POD_BLE_LEN_ACK 7u
#define POD_BLE_LEN_DELETE 7u
#define POD_BLE_LEN_TIME 7u
/* Setup opcodes. Answers on the data characteristic, every failure is an ERROR. */
#define POD_BLE_CMD_GETINFO 0x20u   /* [1] INFO record */
#define POD_BLE_CMD_PROVISION 0x21u /* [48] pairing blob (pod_prov_*); stored, used at the next
                                       boot; OK. Refused while recording. */
#define POD_BLE_CMD_CAL_STILL 0x22u /* [2] duration_s u8 (2..10): CAL record, then OK or ERROR */
#define POD_BLE_CMD_MARK 0x23u      /* [2] kind u8 (1 standing zero, 2 marker): MARK + OK */
/* Thigh only: set POD_REQ_ENTER_SYNC in the ESP-NOW requests for POD_SHANK_SYNC_REQ_MS so
 * the shank opens BLE now (instead of after POD_SBLE_IDLE_MS). Refused while recording
 * (ERROR recording: STOP first) and without a running link (ERROR not_ready). OK. */
#define POD_BLE_CMD_SHANK_SYNC 0x24u /* [1] */
#define POD_BLE_LEN_SHANK_SYNC 1u
#define POD_SHANK_SYNC_REQ_MS 5000u
#define POD_BLE_LEN_GETINFO 1u
#define POD_BLE_LEN_PROVISION 48u
#define POD_BLE_LEN_CAL_STILL 2u
#define POD_BLE_LEN_MARK 2u
/* Thigh only: Wi-Fi sync (README "Wi-Fi sync", pod_wsync.h). The shank answers
 * not_supported. Answers on the data characteristic (OK / ERROR, WIFI records). */
#define POD_BLE_CMD_WIFI_SET 0x25u   /* [35 + s + p] ssid_len u8 (s 1..32), ssid, pass_len u8
                                        (p 0 or 8..64), pass, sync_key 32 B: stored in NVS
                                        "kpwifi"; OK. Refused while recording or syncing. */
#define POD_BLE_CMD_WIFI_CLEAR 0x26u /* [1] erases "kpwifi"; OK. Refused while syncing. */
#define POD_BLE_CMD_WIFI_SYNC 0x27u  /* [1] starts a sync: OK, then WIFI records */
#define POD_BLE_LEN_WIFI_SET_MIN 36u
#define POD_BLE_LEN_WIFI_SET_MAX 131u
#define POD_BLE_LEN_WIFI_CLEAR 1u
#define POD_BLE_LEN_WIFI_SYNC 1u
/* Both pods. */
#define POD_BLE_CMD_GETCAL 0x28u      /* [1] the stored calibration as a CAL record with status
                                         POD_CAL_STORED (n 0, norm and stds 0), or ERROR
                                         not_calibrated */
#define POD_BLE_CMD_CLEAR_BONDS 0x29u /* [1] OK, then every bond is deleted once this link
                                         disconnects (pair a new phone); the passkey is printed
                                         again while no bond exists */
#define POD_BLE_LEN_GETCAL 1u
#define POD_BLE_LEN_CLEAR_BONDS 1u
/* BLE OTA (phone-delivered firmware update, A/B partitions). Both roles serve all four.
 * Control writes are at most 237 B (POD_BLE_CONTROL_MAX). OTA_BEGIN payload after the opcode:
 * version u16 LE, total_size u32 LE, sha256 32 B (38 B total). OTA_WRITE payload: offset u32 LE +
 * chunk 1..232 B (POD_OTA_CHUNK_MAX; 128 B before fw 1.1). OK records carry session = bytes_written u32, segment = 0.
 * OTA_WRITE with offset != written: ERROR bad_arg(9) with session = expected_offset. Idempotent
 * re-ACK when offset + len <= written. OTA_END: verify size + SHA256, set boot partition, OK;
 * the pod reboots ~500 ms later (link drop after END-OK is success). OTA_ABORT: abort txn, OK.
 * OTA_STREAM (fw 1.1+): same payload as OTA_WRITE but never answered (no OK, no ERROR): the
 * phone streams chunks and sends an acknowledged OTA_WRITE as a checkpoint every few dozen;
 * a lost or out-of-order chunk shows up there as ERROR bad_arg with the expected offset, and
 * the phone rewinds to it. The SHA-256 at OTA_END still decides. OTA_BEGIN while a
 * transaction is active (fw 1.1+) aborts the old one and starts again.
 * Errors: recording(7) thigh only, busy(15) txn active, bad_arg(9) detail segment 1 = length,
 * 2 = value, 3 = no transaction, io(5). Thigh refuses OTA_BEGIN while recording; the shank can
 * OTA only while its BLE window is open (inherent: BLE off while logging). */
#define POD_BLE_CMD_OTA_BEGIN 0x2Au
#define POD_BLE_CMD_OTA_WRITE 0x2Bu
#define POD_BLE_CMD_OTA_END 0x2Cu
#define POD_BLE_CMD_OTA_ABORT 0x2Du
#define POD_BLE_CMD_OTA_STREAM 0x2Eu /* fw 1.1+: unanswered OTA_WRITE (see above) */
#define POD_OTA_CHUNK_MAX 232u       /* 5 + 232 = 237 B fits ATT MTU 247 (244 B writes) */
#define POD_BLE_LEN_OTA_BEGIN 39u  /* opcode + version u16 + total_size u32 + sha256 32 B */
#define POD_BLE_LEN_OTA_WRITE_MIN 6u  /* opcode + offset u32 + chunk 1 B */
#define POD_BLE_LEN_OTA_WRITE_MAX (5u + POD_OTA_CHUNK_MAX) /* opcode + offset u32 + chunk */
#define POD_BLE_LEN_OTA_END 1u
#define POD_BLE_LEN_OTA_ABORT 1u
#define POD_BLE_DETAIL_NO_TXN 3u /* bad_arg detail: no OTA transaction active */
#define POD_BLE_CONTROL_MAX 237u /* control characteristic max length: OTA_WRITE/STREAM with a
                                    232 B chunk (WIFI_SET is up to 131 B). Needs MTU >= 240. */

/* Status characteristic (read, notify): 80 bytes, version 3. Bytes 0..47 are the v2
 * layout unchanged; v3 appends the timing counters at 48..79 (all u32 LE):
 *   48 tick_late_max_us  52 tick_late_total_ms  56 tick_late_count  60 pair_timeouts
 *   64 pair_late         68 log_write_max_us    72 log_sync_max_us  76 log_fs_max_us
 * Byte 47 (reserved in v2) is the thigh's Wi-Fi sync byte (pod_ws_status_byte): bit 0
 * credentials stored, bits 1..3 sync state (POD_WS_ST_*), bits 4..7 last result
 * (POD_WS_RES_*). 0 on the shank and on older thigh firmware; the version stays 3.
 * 80 B is more than one notification at the default MTU (23): a read works (long read),
 * but the central must negotiate MTU >= 83 to get whole status notifications. */
#define POD_STATUS_LEN 80u
#define POD_STATUS_VERSION 3u
#define POD_STATUS_LOG_MOUNTED 0x01u /* log_flags: LittleFS mounted */
#define POD_STATUS_LOG_OPEN 0x02u    /* log_flags: a segment is being written */
#define POD_STATE_IDLE 0u
#define POD_STATE_RECORDING 1u
#define POD_STATUS_FLAG_IMU_OK 0x01u
#define POD_STATUS_FLAG_CONFIG_OK 0x02u
#define POD_STATUS_FLAG_STREAM_BUSY 0x04u
/* Shank status: this bit is set and the thigh-only fields carry POD_STATUS_NA:
 * exercise 0xFF; oldest, next, pair_timeouts, pair_late 0xFFFFFFFF. samples = rows the
 * shank logged this boot, link_loss = requests it could not answer (stale sample).
 * state is POD_STATE_* plus the shank's BLE window (POD_STATE_SHANK_*). */
#define POD_STATUS_FLAG_SHANK 0x08u
#define POD_STATUS_NA_U8 0xFFu
#define POD_STATUS_NA_U32 0xFFFFFFFFu
#define POD_STATE_SHANK_SETUP 2u   /* shank setup mode (3 quick power cycles) */
#define POD_STATE_SHANK_SYNC 3u    /* shank BLE open for the phone (idle or ENTER_SYNC) */
#define POD_STATE_SHANK_UNPROV 4u  /* shank not provisioned */

typedef struct {
    uint8_t state;      /* POD_STATE_* */
    uint8_t exercise;   /* KP exercise code */
    uint8_t flags;      /* POD_STATUS_FLAG_* */
    uint8_t fw_major;
    uint8_t fw_minor;
    uint16_t battery_mv;
    uint32_t samples;   /* rows recorded this session */
    uint32_t link_loss; /* rows that were link-loss rows (shank missing) this session */
    uint32_t oldest;    /* pod_hist_oldest */
    uint32_t next;      /* pod_hist_next */
    /* v2: flash log */
    uint32_t stored_bytes;      /* bytes in segment files */
    uint32_t free_bytes;        /* free space in the log file system */
    uint32_t session_counter;   /* this boot's session counter */
    uint32_t overwritten;       /* unsynced segments deleted by rotation (persistent) */
    uint32_t log_drops;         /* rows the log queue dropped this boot */
    uint16_t unsynced_segments; /* segments not acked by the phone (open one included) */
    uint8_t log_flags;          /* POD_STATUS_LOG_* */
    uint8_t wifi;               /* byte 47 (was reserved): pod_ws_status_byte, 0 on the shank */
    /* v3: timing (this boot), to judge flash stalls against the 50 Hz clock */
    uint32_t tick_late_max_us;   /* worst sampler lateness */
    uint32_t tick_late_total_ms; /* sum of all lateness */
    uint32_t tick_late_count;    /* ticks more than POD_LATE_COUNT_US late */
    uint32_t pair_timeouts;      /* requests with no response by the deadline (also while
                                    the shank is off) */
    uint32_t pair_late;          /* responses that arrived after the deadline */
    uint32_t log_write_max_us;   /* longest single chunk write */
    uint32_t log_sync_max_us;    /* longest flush + fsync */
    uint32_t log_fs_max_us;      /* longest open, close, remove or rename */
} pod_status_t;

/* Writes POD_STATUS_LEN bytes. Returns POD_STATUS_LEN, or -1 if out is NULL. */
int pod_status_put(uint8_t *out, size_t cap, const pod_status_t *s);

/* ---- setup: pairing blob (PROVISION) ----------------------------------------- */
/* The phone sets up both pods at the first connection. It reads GETINFO from both
 * (role, Wi-Fi STA MAC = ESP-NOW address), generates PMK and LMK with a CSPRNG and sends
 * each pod this 47-byte blob after the PROVISION opcode (48 B write). Identical for both
 * pods except the role byte. Layout:
 *   0 version u8 (1)   1 role u8 (1 thigh, 2 shank: the role the receiving pod must have)
 *   2 channel u8 (1..13)   3 pmk 16 B   19 lmk 16 B   35 thigh_mac 6 B   41 shank_mac 6 B
 * Checks: exact length, version, role == the flashed role, channel, neither key all zero,
 * both MACs unicast and nonzero and different, and (when own_mac is given) the MAC for
 * this pod's role equals its own STA MAC. */
#define POD_PROV_VERSION 1u
#define POD_PROV_BLOB_LEN 47u
#define POD_PROV_ERR_LEN (-1)
#define POD_PROV_ERR_VERSION (-2)
#define POD_PROV_ERR_ROLE (-3)
#define POD_PROV_ERR_CHANNEL (-4)
#define POD_PROV_ERR_KEY (-5)
#define POD_PROV_ERR_MAC (-6)
#define POD_PROV_ERR_OWN_MAC (-7)

typedef struct {
    uint8_t version;
    uint8_t role;
    uint8_t channel;
    uint8_t pmk[16];
    uint8_t lmk[16];
    uint8_t thigh_mac[6];
    uint8_t shank_mac[6];
} pod_prov_t;

/* Writes POD_PROV_BLOB_LEN bytes (no validation). Returns the length or -1. */
int pod_prov_pack(uint8_t *out, size_t cap, const pod_prov_t *p);
/* Parses and validates a blob (without the opcode). Returns 0 or POD_PROV_ERR_*. out is
 * written only on success. own_mac may be NULL (no own-MAC check). */
int pod_prov_parse(const uint8_t *in, size_t len, uint8_t expected_role,
                   const uint8_t own_mac[6], pod_prov_t *out);
/* The other pod's MAC (thigh: shank_mac; shank: thigh_mac). */
const uint8_t *pod_prov_peer_mac(const pod_prov_t *p);
/* Overwrites the struct (keys included) through a volatile pointer. */
void pod_prov_wipe(pod_prov_t *p);

/* ---- setup: still-pose calibration (CAL_STILL) -------------------------------- */
/* The pod averages its own raw counts while lying still. Results are METADATA: raw counts
 * stay raw on flash; the app and inference apply them. Convention (all in raw counts):
 *   corrected_accel = raw_accel - accel_offset, corrected_gyro = raw_gyro - gyro_bias
 *   gyro_bias = mean gyro; accel_offset = m - m * 8192 / |m| (m = mean accel vector), so the
 *   corrected still vector has magnitude 8192 (1 g) along its measured direction. No axis is
 *   assumed vertical.
 * Rejected (in this order) when: fewer than min_samples samples; any gyro axis std above
 * POD_CAL_GYRO_STD_MAX; any accel axis std above POD_CAL_ACCEL_STD_MAX; |m| outside
 * [POD_CAL_G_MIN, POD_CAL_G_MAX]. MPU6050 at DLPF 10 Hz: accel noise is about 13 counts
 * rms (400 ug/rtHz), gyro about 1-2 counts rms; hand tremor is several deg/s. The |m| band
 * (+/-15 %) covers the datasheet zero-g offset (+/-80 mg) and sensitivity (+/-3 %). */
/* fw 1.1: loosened 3x (were 33 and 82) so a pod that sways a little (propped up, hanging
 * on its wires) still calibrates. Averaged over the 2-10 s window the gyro bias error stays
 * near std / sqrt(n), about 0.1 deg/s; the |g| band below is unchanged, so a pod that is
 * really moving or reads a wrong gravity is still refused. */
#define POD_CAL_GYRO_STD_MAX 100.0f  /* counts, about 1.5 deg/s */
#define POD_CAL_ACCEL_STD_MAX 245.0f /* counts, about 0.03 g (a few degrees of sway) */
#define POD_CAL_G_MIN 6963.0f        /* counts, 0.85 g */
#define POD_CAL_G_MAX 9421.0f        /* counts, 1.15 g */
#define POD_CAL_MIN_SECONDS 2u
#define POD_CAL_MAX_SECONDS 10u
#define POD_CAL_OK 0u
#define POD_CAL_GYRO_MOVING 1u
#define POD_CAL_ACCEL_MOVING 2u
#define POD_CAL_GRAVITY 3u
#define POD_CAL_FEW_SAMPLES 4u
#define POD_CAL_STORED 5u /* CAL record from GETCAL: the stored record, not a fresh measurement */

typedef struct {
    uint32_t n;
    int64_t sum[6];
    int64_t sumsq[6];
} pod_cal_acc_t;

typedef struct {
    uint8_t status;          /* POD_CAL_* */
    uint16_t n;              /* samples used (saturated) */
    int16_t gyro_bias[3];
    int16_t accel_offset[3];
    float accel_norm;        /* |mean accel|, counts */
    float gyro_std[3];       /* counts */
    float accel_std[3];      /* counts */
} pod_cal_result_t;

/* Stored calibration (NVS "kpstate"/"cal", 19 B) and copied into segment headers
 * (calib_version, calib_offset[0..2] = accel_offset, calib_offset[3..5] = 0,
 * gyro_bias[0..2]). version 0 = none. */
typedef struct {
    uint16_t version;
    int16_t gyro_bias[3];
    int16_t accel_offset[3];
    uint32_t unix_s; /* 0 = unknown (no TIME anchor this session) */
} pod_cal_rec_t;
#define POD_CAL_REC_FORMAT 1u
#define POD_CAL_REC_LEN 19u /* format u8, version u16, gyro_bias 3 x i16, accel_offset
                               3 x i16, unix_s u32 */

void pod_cal_acc_init(pod_cal_acc_t *a);
void pod_cal_acc_add(pod_cal_acc_t *a, const int16_t raw[6]);
/* Fills *out and returns its status (POD_CAL_*). */
uint8_t pod_cal_compute(const pod_cal_acc_t *a, uint32_t min_samples, pod_cal_result_t *out);
int pod_cal_rec_put(uint8_t *out, size_t cap, const pod_cal_rec_t *r);
/* Returns 0, or -1 on a short buffer or an unknown format. */
int pod_cal_rec_get(const uint8_t *in, size_t len, pod_cal_rec_t *r);
/* Copies the record into a segment header's calibration fields. */
void pod_cal_to_header(const pod_cal_rec_t *r, pod_seg_header_t *h);

/* ---- setup: markers (MARK) ---------------------------------------------------- */
/* A pending marker: the first stored row with seq >= seq gets the flag. */
#define POD_MARK_STANDING_ZERO 1u
#define POD_MARK_MARKER 2u
typedef struct {
    uint32_t seq;
    uint8_t flags; /* 0 = none pending */
} pod_mark_t;
/* Row flag for a MARK kind, 0 if the kind is unknown. */
uint8_t pod_mark_flag(uint8_t kind);
/* Returns the flags to OR into a row with this seq (and clears the pending mark). */
uint8_t pod_mark_take(pod_mark_t *m, uint32_t row_seq);

/* ---- sampler lateness --------------------------------------------------------- */
/* Tick n (0-based) is due at base_us + (n + 1) * period_us (esp_timer periodic catches
 * up after a stall, so every tick runs). */
#define POD_LATE_COUNT_US 5000u
typedef struct {
    int64_t base_us;
    uint32_t period_us;
    uint32_t max_us;
    uint64_t total_us;
    uint32_t count; /* ticks later than POD_LATE_COUNT_US */
} pod_late_t;
void pod_late_init(pod_late_t *l, int64_t base_us, uint32_t period_us);
/* Returns the lateness of tick n in us (0 if early or on time). */
uint32_t pod_late_update(pod_late_t *l, uint32_t n, int64_t now_us);

/* ---- setup records (data characteristic) -------------------------------------- */
#define POD_BLE_REC_INFO 0x0Cu /* payload 17 B: info_version u8 (1), role u8, sta_mac 6 B,
                                  fw_major u8, fw_minor u8, flags u8 (POD_INFO_*),
                                  calib_version u16, session_counter u32 */
#define POD_BLE_REC_CAL 0x0Du  /* payload 49 B: status u8, calib_version u16, n u16,
                                  gyro_bias 3 x i16, accel_offset 3 x i16, accel_norm f32,
                                  gyro_std 3 x f32, accel_std 3 x f32, unix_s u32 */
#define POD_BLE_REC_MARK 0x0Eu /* payload 9 B: session u32 (counter), seq u32, kind u8 */
#define POD_BLE_INFO_PAYLOAD 17u
#define POD_BLE_CAL_PAYLOAD 49u
#define POD_BLE_MARK_PAYLOAD 9u
#define POD_BLE_MAX_SETUP_RECORD 51u
#define POD_INFO_VERSION 1u
#define POD_INFO_PROVISIONED 0x01u /* the config in use this boot is complete */
#define POD_INFO_CALIBRATED 0x02u  /* a calibration record exists */
#define POD_INFO_RECORDING 0x04u
#define POD_INFO_PENDING 0x08u     /* PROVISION stored this boot: reboot to apply */
#define POD_INFO_WIFI_CREDS 0x10u  /* thigh: Wi-Fi credentials and sync key stored */
#define POD_INFO_WIFI_ACTIVE 0x20u /* thigh: a Wi-Fi sync is running */

typedef struct {
    uint8_t role;
    uint8_t mac[6];
    uint8_t fw_major;
    uint8_t fw_minor;
    uint8_t flags;
    uint16_t calib_version;
    uint32_t session_counter;
} pod_info_t;

int pod_ble_put_info(uint8_t *out, size_t cap, const pod_info_t *info);
/* calib_version and unix_s: the stored record (rejected: the current version, unix 0). */
int pod_ble_put_cal(uint8_t *out, size_t cap, const pod_cal_result_t *r, uint16_t calib_version,
                    uint32_t unix_s);
int pod_ble_put_mark(uint8_t *out, size_t cap, uint32_t session, uint32_t seq, uint8_t kind);
/* GETCAL answer: a CAL record with status POD_CAL_STORED built from the stored record. -1 when
 * r is NULL or r->version is 0 (not calibrated: answer ERROR not_calibrated). */
int pod_ble_put_cal_stored(uint8_t *out, size_t cap, const pod_cal_rec_t *r);

/* ---- reply ordering (both pods) -------------------------------------------------
 * Every control write takes the next ticket (mod 2^32) in the NimBLE task. Writes that need
 * the data task go into its job queue with their ticket; writes answered at once (START,
 * STOP, EXERCISE, SHANK_SYNC, CLEAR_BONDS, every refusal, queue_full) put their OK or ERROR
 * into this ring instead. Before each job the data task sends the ring entries with an older
 * ticket, and the whole ring when the queue is empty, so answers keep the write order. */
#define POD_RQ_CAP 16u
typedef struct {
    uint32_t ticket;
    uint8_t op;
    uint8_t code; /* 0 = OK, else a POD_BLE_ERR_* */
    uint16_t segment;
    uint32_t session;
} pod_rq_item_t;
typedef struct {
    pod_rq_item_t item[POD_RQ_CAP];
    uint32_t head, count;
    uint32_t lost; /* replies dropped because the ring was full */
} pod_rq_t;
void pod_rq_init(pod_rq_t *q);
/* 1 when stored, 0 when full (counted in lost). */
int pod_rq_push(pod_rq_t *q, const pod_rq_item_t *it);
uint32_t pod_rq_space(const pod_rq_t *q);
/* Pops the oldest entry if its ticket is before `before` (wrap-safe), or any entry when all
 * is nonzero. Returns 1 and fills *out, else 0. */
int pod_rq_pop_before(pod_rq_t *q, uint32_t before, int all, pod_rq_item_t *out);
/* Writes the OK or ERROR record for an entry. Returns its length or -1. */
int pod_rq_put_record(uint8_t *out, size_t cap, const pod_rq_item_t *it);

/* START refusal, in this order: not provisioned or no RAM window (not_ready), calibration
 * running (busy), Wi-Fi sync running (not_ready), already recording (recording).
 * 0 = may start. The battery is never a reason (removed 2026-12-09). */
uint8_t pod_start_refusal(int provisioned, int have_window, int cal_active, int wifi_active,
                          int recording);

/* ---- shank BLE window (pure state machine, host-tested) ------------------------
 * The shank's BLE must never run while it logs (the 50 Hz ESP-NOW timing). NimBLE is
 * started once at boot; this machine only says whether advertising / a link is allowed.
 *   UNPROV  not provisioned: BLE on for good (no ESP-NOW). Leaves only by a reboot.
 *   SETUP   3 quick boots: BLE on for POD_SBLE_SETUP_MS, or until the phone disconnects
 *           after a PROVISION was stored, then CLOSING. No ESP-NOW meanwhile.
 *   SYNC    provisioned and idle: BLE on. Entered from OFF on a request with ENTER_SYNC,
 *           or when no request with RECORDING came for POD_SBLE_IDLE_MS (no thigh, or a
 *           STOPped thigh). Leaves (CLOSING) on a request with RECORDING and no ENTER_SYNC.
 *   CLOSING advertising stopped, the link being dropped; OFF once the radio is idle.
 *   OFF     BLE off; the only state in which the shank may log.
 * Quick boots: every boot adds 1 to a counter in NVS; the pod clears it after
 * POD_SBLE_BOOT_CLEAR_MS of uptime. The boot that makes it POD_SBLE_QUICK_BOOTS enters
 * SETUP and clears it. */
#define POD_SBLE_QUICK_BOOTS 3u
#define POD_SBLE_BOOT_CLEAR_MS 5000u
#define POD_SBLE_SETUP_MS 300000u
#define POD_SBLE_IDLE_MS 30000u
enum { POD_SBLE_OFF = 0, POD_SBLE_UNPROV = 1, POD_SBLE_SETUP = 2, POD_SBLE_SYNC = 3,
       POD_SBLE_CLOSING = 4 };

typedef struct {
    uint8_t state;
    uint32_t since_ms;    /* entry time of the state */
    uint32_t last_rec_ms; /* last request with RECORDING (or the last reset of the timer) */
} pod_sble_t;

typedef struct {
    uint32_t now_ms;
    uint8_t req_seen;        /* a valid thigh request was accepted since the last step */
    uint8_t req_flags;       /* OR of their POD_REQ_* flags */
    uint8_t req_rec_clean;   /* one of them had RECORDING without ENTER_SYNC */
    uint8_t prov_stored;     /* a PROVISION was stored this boot */
    uint8_t disconnected;    /* the phone disconnected since the last step */
    uint8_t radio_idle;      /* not advertising and no link */
} pod_sble_in_t;

/* Boot counter: returns 1 when this boot enters setup mode. *next is the value to store. */
int pod_sble_quick_boot(uint32_t stored, uint32_t *next);
void pod_sble_init(pod_sble_t *s, int provisioned, int setup_mode, uint32_t now_ms);
/* Advances the machine; returns the new state. */
uint8_t pod_sble_step(pod_sble_t *s, const pod_sble_in_t *in);
/* BLE (advertising, a link) allowed in this state. */
int pod_sble_ble_allowed(uint8_t state);
/* Logging allowed in this state (OFF only). */
int pod_sble_log_allowed(uint8_t state);

#ifdef __cplusplus
}
#endif

#endif /* POD_CORE_H */
