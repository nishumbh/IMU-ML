/* Pure C core. See include/pod_core.h. No dynamic allocation, no globals. */
#include "pod_core.h"

#include <math.h>
#include <string.h>

/* ---- helpers --------------------------------------------------------------- */
static void put_u32le(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
    p[2] = (uint8_t)((v >> 16) & 0xFFu);
    p[3] = (uint8_t)((v >> 24) & 0xFFu);
}

static uint32_t get_u32le(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

static void put_f32le(uint8_t *p, float f) {
    uint32_t bits;
    memcpy(&bits, &f, sizeof bits);
    put_u32le(p, bits);
}

static float get_f32le(const uint8_t *p) {
    uint32_t bits = get_u32le(p);
    float f;
    memcpy(&f, &bits, sizeof f);
    return f;
}

static void put_u16le(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)(v >> 8);
}

static uint16_t get_u16le(const uint8_t *p) { return (uint16_t)(p[0] | ((uint16_t)p[1] << 8)); }

/* ---- session identity ------------------------------------------------------ */
void pod_session_make(uint8_t out[8], uint32_t counter, const uint8_t rand4[4]) {
    put_u32le(out, counter);
    if (rand4) {
        memcpy(out + 4, rand4, 4);
    } else {
        memset(out + 4, 0, 4);
    }
}

uint32_t pod_session_counter(const uint8_t session[8]) { return get_u32le(session); }

static int16_t clamp_counts(double v) {
    double r = floor(v + 0.5);
    if (r > 32767.0) return 32767;
    if (r < -32768.0) return -32768;
    return (int16_t)r;
}

/* ---- raw conversion ------------------------------------------------------- */
float pod_accel_to_ms2(int16_t counts) {
    return (float)((double)counts / POD_ACCEL_LSB_PER_G * POD_G_MS2);
}

float pod_gyro_to_rads(int16_t counts) {
    return (float)((double)counts / POD_GYRO_LSB_PER_DPS * POD_PI_D / 180.0);
}

int16_t pod_accel_to_counts(float ms2) {
    return clamp_counts((double)ms2 * POD_ACCEL_LSB_PER_G / POD_G_MS2);
}

int16_t pod_gyro_to_counts(float rads) {
    return clamp_counts((double)rads * 180.0 / POD_PI_D * POD_GYRO_LSB_PER_DPS);
}

void pod_mpu_parse_block(const uint8_t block[14], int16_t out[6]) {
    /* Register map: AX,AY,AZ (0x3B..0x40), TEMP (0x41..0x42), GX,GY,GZ (0x43..0x48). */
    out[0] = (int16_t)(((uint16_t)block[0] << 8) | block[1]);
    out[1] = (int16_t)(((uint16_t)block[2] << 8) | block[3]);
    out[2] = (int16_t)(((uint16_t)block[4] << 8) | block[5]);
    out[3] = (int16_t)(((uint16_t)block[8] << 8) | block[9]);
    out[4] = (int16_t)(((uint16_t)block[10] << 8) | block[11]);
    out[5] = (int16_t)(((uint16_t)block[12] << 8) | block[13]);
}

/* ---- packets ---------------------------------------------------------------- */
static int write_header(uint8_t *out, size_t cap, uint8_t kind, const uint8_t session[8],
                        uint32_t seq, uint32_t ticks) {
    if (session == NULL) return -1;
    if (cap < POD_HEADER_SIZE) return -1;
    out[0] = POD_WIRE_VERSION;
    out[1] = kind;
    memcpy(&out[2], session, POD_SESSION_LEN);
    put_u32le(&out[10], seq);
    put_u32le(&out[14], ticks);
    return POD_HEADER_SIZE;
}

int pod_encode_request(uint8_t *out, size_t cap, const uint8_t session[8], uint32_t seq,
                       uint32_t ticks, uint8_t flags) {
    if (out == NULL || cap < POD_REQUEST_SIZE || (flags & ~POD_REQ_FLAGS_KNOWN) != 0) return -1;
    if (write_header(out, cap, POD_KIND_REQUEST, session, seq, ticks) < 0) return -1;
    out[POD_HEADER_SIZE] = flags;
    return POD_REQUEST_SIZE;
}

int pod_valid_sample(const float values[6]) {
    static const double accel_limit = 4.0 * 9.80665 * 1.001;
    static const double gyro_limit = 500.0 * 3.14159265358979323846 / 180.0 * 1.001;
    if (values == NULL) return 0;
    for (int i = 0; i < 6; ++i) {
        double v = (double)values[i];
        double limit = (i < 3) ? accel_limit : gyro_limit;
        if (!(fabs(v) <= limit)) return 0; /* also rejects NaN */
    }
    return 1;
}

int pod_encode_response(uint8_t *out, size_t cap, const uint8_t session[8], uint32_t seq,
                        uint32_t ticks, const float values[6]) {
    if (cap < POD_RESPONSE_SIZE || !pod_valid_sample(values)) return -1;
    if (write_header(out, cap, POD_KIND_RESPONSE, session, seq, ticks) < 0) return -1;
    for (int i = 0; i < 6; ++i) put_f32le(&out[POD_HEADER_SIZE + 4 * i], values[i]);
    return POD_RESPONSE_SIZE;
}

int pod_decode(const uint8_t *data, size_t len, pod_packet_t *out) {
    if (data == NULL || out == NULL || len < POD_HEADER_SIZE) return -1;
    if (data[0] != POD_WIRE_VERSION) return -1;
    uint8_t kind = data[1];
    if (kind == POD_KIND_REQUEST) {
        if (len != POD_REQUEST_SIZE) return -1;
    } else if (kind == POD_KIND_RESPONSE) {
        if (len != POD_RESPONSE_SIZE) return -1;
    } else {
        return -1;
    }
    out->kind = kind;
    memcpy(out->session, &data[2], POD_SESSION_LEN);
    out->seq = get_u32le(&data[10]);
    out->ticks = get_u32le(&data[14]);
    out->flags = 0;
    if (kind == POD_KIND_REQUEST) {
        uint8_t f = data[POD_HEADER_SIZE];
        if ((f & ~POD_REQ_FLAGS_KNOWN) != 0) return -1;
        out->flags = f;
    }
    if (kind == POD_KIND_RESPONSE) {
        float v[6];
        for (int i = 0; i < 6; ++i) v[i] = get_f32le(&data[POD_HEADER_SIZE + 4 * i]);
        if (!pod_valid_sample(v)) return -1;
        memcpy(out->values, v, sizeof v);
    } else {
        memset(out->values, 0, sizeof out->values);
    }
    return 0;
}

/* ---- master pairing ---------------------------------------------------------- */
static int pending_expired(const pod_pairer_t *p, int64_t now_us) {
    return p->has_pending && (now_us - p->pending_us >= POD_PAIR_DEADLINE_US);
}

void pod_pairer_init(pod_pairer_t *p, const uint8_t session[8]) {
    memset(p, 0, sizeof *p);
    memcpy(p->session, session, POD_SESSION_LEN);
}

int pod_pairer_tick(pod_pairer_t *p, int64_t now_us, uint32_t seq, uint32_t ticks_ms,
                    const int16_t thigh[6], uint8_t extra_flags, uint8_t req_flags,
                    uint8_t *request_out, size_t request_cap, size_t *request_len,
                    pod_row_t *loss_row) {
    if (p->has_last && seq <= p->last_seq) return -1;
    if (p->has_pending && !pending_expired(p, now_us)) return -2;
    int len = pod_encode_request(request_out, request_cap, p->session, seq, ticks_ms,
                                 req_flags);
    if (len < 0) return -1;
    if (request_len) *request_len = (size_t)len;

    int emitted = 0;
    if (p->has_pending) { /* expired: emit it as a loss row, never pair it later */
        memset(loss_row, 0, sizeof *loss_row);
        loss_row->seq = p->pending_seq;
        loss_row->t_ms = p->pending_ticks;
        loss_row->flags = (uint8_t)(p->pending_flags | POD_FLAG_LINK_LOSS);
        memcpy(loss_row->raw, p->pending_thigh, sizeof p->pending_thigh);
        p->counts.timeouts++;
        p->has_pending = 0;
        emitted = 1;
    }

    p->has_pending = 1;
    p->pending_seq = seq;
    p->pending_us = now_us;
    p->pending_ticks = ticks_ms;
    p->pending_flags = extra_flags;
    memcpy(p->pending_thigh, thigh, sizeof p->pending_thigh);
    p->has_last = 1;
    p->last_seq = seq;
    return emitted;
}

int pod_pairer_accept(pod_pairer_t *p, int sender_ok, const uint8_t *data, size_t len,
                      int64_t now_us, pod_row_t *row) {
    if (!sender_ok) {
        p->counts.wrong_sender++;
        return 0;
    }
    pod_packet_t pkt;
    if (pod_decode(data, len, &pkt) != 0) {
        p->counts.invalid++;
        return 0;
    }
    if (memcmp(pkt.session, p->session, POD_SESSION_LEN) != 0) {
        p->counts.stale_session++;
        return 0;
    }
    if (pkt.kind != POD_KIND_RESPONSE || !p->has_pending || pkt.seq != p->pending_seq) {
        p->counts.unmatched++;
        return 0;
    }
    if (pending_expired(p, now_us)) { /* late: the tick will emit the loss row */
        p->counts.unmatched++;
        return 0;
    }
    int16_t shank[6];
    for (int i = 0; i < 6; ++i) {
        shank[i] = (i < 3) ? pod_accel_to_counts(pkt.values[i])
                           : pod_gyro_to_counts(pkt.values[i]);
    }
    memset(row, 0, sizeof *row);
    row->seq = p->pending_seq;
    row->t_ms = p->pending_ticks;
    row->flags = p->pending_flags;
    memcpy(&row->raw[0], p->pending_thigh, sizeof p->pending_thigh);
    memcpy(&row->raw[6], shank, sizeof shank);
    p->has_pending = 0;
    p->counts.paired++;
    return 1;
}

void pod_pairer_note_send_error(pod_pairer_t *p) { p->counts.send_errors++; }

/* ---- slave gate -------------------------------------------------------------- */
void pod_gate_init(pod_gate_t *g) { memset(g, 0, sizeof *g); }

void pod_gate_restore(pod_gate_t *g, const uint8_t session[8]) {
    memcpy(g->session, session, POD_SESSION_LEN);
    g->has_session = 1;
    g->has_last = 0;
    g->floor = pod_session_counter(session);
}

int pod_gate_accept(pod_gate_t *g, int sender_ok, const uint8_t *data, size_t len,
                    uint32_t *seq_out, uint32_t *ticks_out, uint8_t *flags_out) {
    if (!sender_ok) {
        g->wrong_sender++;
        return 0;
    }
    pod_packet_t pkt;
    if (pod_decode(data, len, &pkt) != 0 || pkt.kind != POD_KIND_REQUEST) {
        g->invalid++;
        return 0;
    }
    int fresh = !g->has_session || memcmp(g->session, pkt.session, POD_SESSION_LEN) != 0;
    if (fresh) {
        /* New session (first request, or the thigh started a new one): adopt it only if
         * its counter is above every counter accepted before, and restart the sequence
         * tracking from this request. An older or equal counter is a replay. */
        uint32_t counter = pod_session_counter(pkt.session);
        if (counter <= g->floor) {
            g->old_session++;
            return 0;
        }
        g->floor = counter;
        memcpy(g->session, pkt.session, POD_SESSION_LEN);
        g->has_session = 1;
        g->new_session++;
    } else if (g->has_last && pkt.seq <= g->last_seq) {
        g->replay++;
        return 0;
    }
    g->has_last = 1;
    g->last_seq = pkt.seq;
    g->accepted++;
    if (seq_out) *seq_out = pkt.seq;
    if (ticks_out) *ticks_out = pkt.ticks;
    if (flags_out) *flags_out = pkt.flags;
    return fresh ? 2 : 1;
}

/* ---- ring -------------------------------------------------------------------- */
void pod_ring_init(pod_ring_t *r, pod_row_t *storage, uint32_t cap) {
    r->buf = storage;
    r->cap = cap;
    r->head = r->tail = r->count = r->overflow = 0;
}

int pod_ring_push(pod_ring_t *r, const pod_row_t *row) {
    if (r->cap == 0 || r->count == r->cap) {
        r->overflow++;
        return 0;
    }
    r->buf[r->head] = *row;
    r->head = (r->head + 1) % r->cap;
    r->count++;
    return 1;
}

int pod_ring_pop(pod_ring_t *r, pod_row_t *row) {
    if (r->count == 0) return 0;
    *row = r->buf[r->tail];
    r->tail = (r->tail + 1) % r->cap;
    r->count--;
    return 1;
}

/* ---- knee angle (complementary filter) ------------------------------------ */

#include <math.h>

float pod_accel_tilt_deg(float ax, float az) {
    return (float)(atan2((double)-ax, (double)az) * (180.0 / POD_PI_D));
}

void pod_tilt_init(pod_tilt_t *f, float alpha, float max_gap_s) {
    f->alpha = alpha;
    f->max_gap_s = max_gap_s;
    f->angle_deg = 0.0f;
    f->prev_t_s = 0.0f;
    f->has_prev = 0;
}

float pod_tilt_update(pod_tilt_t *f, float ax, float az, float gy_rad_s, float t_s) {
    float accel_deg = pod_accel_tilt_deg(ax, az);
    float dt = t_s - f->prev_t_s;
    if (!f->has_prev || !(dt > 0.0f) || dt > f->max_gap_s) {
        /* First sample, a non-increasing time or a gap: restart from the accelerometer. */
        f->angle_deg = accel_deg;
    } else {
        float gyro_deg_s = gy_rad_s * (float)(180.0 / POD_PI_D);
        f->angle_deg = f->alpha * (f->angle_deg + gyro_deg_s * dt) + (1.0f - f->alpha) * accel_deg;
    }
    f->prev_t_s = t_s;
    f->has_prev = 1;
    return f->angle_deg;
}

void pod_knee_zero_init(pod_knee_zero_t *z) {
    z->sum = 0.0;
    z->n = 0;
    z->zero_deg = 0.0f;
    z->zeroed = 0;
}

void pod_knee_zero_add(pod_knee_zero_t *z, float raw_flex_deg) {
    if (z->zeroed) return;
    z->sum += (double)raw_flex_deg;
    z->n++;
}

void pod_knee_zero_done(pod_knee_zero_t *z) {
    if (z->n > 0) z->zero_deg = (float)(z->sum / (double)z->n);
    z->zeroed = 1;
}

float pod_knee_flexion(const pod_knee_zero_t *z, float raw_flex_deg) {
    return raw_flex_deg - z->zero_deg;
}

/* ---- history indexed by seq ------------------------------------------------ */
void pod_hist_init(pod_hist_t *h, pod_row_t *storage, uint32_t cap) {
    h->buf = storage;
    h->cap = cap;
    pod_hist_clear(h, 0);
}

void pod_hist_clear(pod_hist_t *h, uint32_t first_seq) {
    h->first = first_seq;
    h->next = first_seq;
    for (uint32_t i = 0; h->buf && i < h->cap; ++i) {
        h->buf[i].seq = POD_HIST_EMPTY;
    }
}

int pod_hist_put(pod_hist_t *h, const pod_row_t *row) {
    if (h->cap == 0 || row->seq == POD_HIST_EMPTY) return 0;
    if (row->seq < h->first) return 0;
    if (h->next > row->seq && h->next - row->seq > h->cap) return 0; /* older than window */
    h->buf[row->seq % h->cap] = *row;
    if (row->seq >= h->next) h->next = row->seq + 1;
    return 1;
}

int pod_hist_get(const pod_hist_t *h, uint32_t seq, pod_row_t *out) {
    if (h->cap == 0 || seq < pod_hist_oldest(h) || seq >= h->next) return 0;
    const pod_row_t *slot = &h->buf[seq % h->cap];
    if (slot->seq != seq) return 0;
    if (out) *out = *slot;
    return 1;
}

uint32_t pod_hist_oldest(const pod_hist_t *h) {
    uint32_t oldest = h->first;
    if (h->next > h->cap && h->next - h->cap > oldest) oldest = h->next - h->cap;
    return oldest;
}

uint32_t pod_hist_next(const pod_hist_t *h) { return h->next; }

/* ---- rounding for the log writer ------------------------------------------- */
static unsigned clamp_shift(unsigned k) { return k > POD_CHUNK_MAX_SHIFT ? POD_CHUNK_MAX_SHIFT : k; }
static int32_t shift_lo(unsigned k) { return -(int32_t)(32768u >> k); }
static int32_t shift_hi(unsigned k) { return (int32_t)(32767u >> k); }

int16_t pod_round_shift(int16_t v, unsigned k) {
    k = clamp_shift(k);
    if (k == 0) return v;
    /* floor((v + 2^(k-1)) / 2^k) on non-negative unsigned arithmetic: adding 2^16 keeps
     * the numerator positive and is a multiple of 2^k, so it shifts out exactly. */
    int32_t num = (int32_t)v + (int32_t)(1u << (k - 1));
    int32_t q = (int32_t)(((uint32_t)(num + 65536)) >> k) - (int32_t)(65536u >> k);
    if (q > shift_hi(k)) q = shift_hi(k);
    if (q < shift_lo(k)) q = shift_lo(k);
    return (int16_t)q;
}

int16_t pod_unround(int16_t v, unsigned k) {
    k = clamp_shift(k);
    int32_t r = (int32_t)v * (int32_t)(1u << k); /* multiply: no shift of a negative value */
    if (r > 32767) r = 32767;
    if (r < -32768) r = -32768;
    return (int16_t)r;
}

unsigned pod_chunk_shift(const pod_chunk_fmt_t *fmt, unsigned c) {
    return (c % 6u) < 3u ? fmt->accel_shift : fmt->gyro_shift;
}

static int chunk_fmt_ok(const pod_chunk_fmt_t *f) {
    return f->n_ch >= 1u && f->n_ch <= POD_CHUNK_MAX_CH && f->accel_shift <= POD_CHUNK_MAX_SHIFT &&
           f->gyro_shift <= POD_CHUNK_MAX_SHIFT;
}

/* ---- IMU row chunks --------------------------------------------------------- */
uint32_t pod_crc32_update(uint32_t crc, const uint8_t *data, size_t len) {
    crc ^= 0xFFFFFFFFu;
    for (size_t i = 0; i < len; ++i) {
        crc ^= data[i];
        for (int k = 0; k < 8; ++k) crc = (crc & 1u) ? (crc >> 1) ^ 0xEDB88320u : (crc >> 1);
    }
    return crc ^ 0xFFFFFFFFu;
}

uint32_t pod_crc32(const uint8_t *data, size_t len) { return pod_crc32_update(0, data, len); }

/* Writer with a capacity check: the first overflow sets err, later bytes are dropped. */
typedef struct {
    uint8_t *p;
    size_t cap;
    size_t pos;
    int err;
    uint32_t acc;   /* pending bits, MSB first */
    unsigned nacc;  /* number of pending bits, 0..7 between calls */
} chunk_w_t;

static void w_byte(chunk_w_t *w, uint8_t b) {
    if (w->pos < w->cap) {
        w->p[w->pos] = b;
    } else {
        w->err = 1;
    }
    w->pos++;
}

static void w_varint(chunk_w_t *w, uint32_t v) {
    do {
        uint8_t b = (uint8_t)(v & 0x7Fu);
        v >>= 7;
        w_byte(w, v ? (uint8_t)(b | 0x80u) : b);
    } while (v);
}

/* Appends the low `count` bits of v (count <= 24), most significant first. */
static void w_bits(chunk_w_t *w, uint32_t v, unsigned count) {
    for (unsigned i = count; i > 0; --i) {
        w->acc = (w->acc << 1) | ((v >> (i - 1)) & 1u);
        if (++w->nacc == 8) {
            w_byte(w, (uint8_t)w->acc);
            w->acc = 0;
            w->nacc = 0;
        }
    }
}

static void w_bits_flush(chunk_w_t *w) {
    if (w->nacc) w_bits(w, 0, 8 - w->nacc); /* zero padding */
}

/* Zigzag on unsigned arithmetic only (no signed shifts). */
static uint32_t zigzag32(int32_t v) {
    return (v >= 0) ? (uint32_t)v << 1 : (((uint32_t)(-(v + 1))) << 1) | 1u;
}

static int32_t unzigzag32(uint32_t z) {
    uint32_t mag = z >> 1;
    return (z & 1u) ? -(int32_t)mag - 1 : (int32_t)mag;
}

static uint32_t rice_bits(uint32_t u, unsigned k) {
    uint32_t q = u >> k;
    return (q < POD_CHUNK_RICE_ESC_ZEROS) ? q + 1u + k
                                          : POD_CHUNK_RICE_ESC_ZEROS + POD_CHUNK_RICE_ESC_BITS;
}

static void w_rice(chunk_w_t *w, uint32_t u, unsigned k) {
    uint32_t q = u >> k;
    if (q < POD_CHUNK_RICE_ESC_ZEROS) {
        w_bits(w, 1u, q + 1u); /* q zeros then a one */
        if (k) w_bits(w, u & ((1u << k) - 1u), k);
    } else {
        w_bits(w, 0u, POD_CHUNK_RICE_ESC_ZEROS);
        w_bits(w, u, POD_CHUNK_RICE_ESC_BITS);
    }
}

typedef struct {
    const uint8_t *p;
    size_t end; /* exclusive end of the readable region (the CRC is not payload) */
    size_t pos;
} chunk_r_t;

static int r_byte(chunk_r_t *r, uint8_t *b) {
    if (r->pos >= r->end) return POD_CHUNK_ERR_TRUNC;
    *b = r->p[r->pos++];
    return 0;
}

/* Minimal LEB128, at most 5 bytes. A 5th byte may carry only bits 28..31. */
static int r_varint(chunk_r_t *r, uint32_t *v) {
    uint32_t acc = 0;
    for (int i = 0; i < 5; ++i) {
        uint8_t b;
        int rc = r_byte(r, &b);
        if (rc != 0) return rc;
        if (i == 4 && (b & 0xF0u)) return POD_CHUNK_ERR_VARINT;
        if (i > 0 && b == 0) return POD_CHUNK_ERR_VARINT; /* non-minimal encoding */
        acc |= (uint32_t)(b & 0x7Fu) << (7 * i);
        if (!(b & 0x80u)) {
            *v = acc;
            return 0;
        }
    }
    return POD_CHUNK_ERR_VARINT;
}

/* Bit reader over p[start, end). */
typedef struct {
    const uint8_t *p;
    size_t start;
    size_t nbits;  /* (end - start) * 8 */
    size_t bit;    /* next bit index from start */
} chunk_b_t;

static int r_bits(chunk_b_t *b, unsigned count, uint32_t *v) {
    if (count > b->nbits - b->bit) return POD_CHUNK_ERR_TRUNC;
    uint32_t acc = 0;
    for (unsigned i = 0; i < count; ++i) {
        size_t at = b->bit++;
        acc = (acc << 1) | ((uint32_t)(b->p[b->start + at / 8u] >> (7u - at % 8u)) & 1u);
    }
    *v = acc;
    return 0;
}

static int r_rice(chunk_b_t *b, unsigned k, uint32_t *u) {
    uint32_t q = 0, bit = 0;
    for (;;) {
        int rc = r_bits(b, 1, &bit);
        if (rc != 0) return rc;
        if (bit) break;
        if (++q == POD_CHUNK_RICE_ESC_ZEROS) { /* escape: raw value, bounded work */
            rc = r_bits(b, POD_CHUNK_RICE_ESC_BITS, u);
            if (rc != 0) return rc;
            if ((*u >> k) < POD_CHUNK_RICE_ESC_ZEROS) return POD_CHUNK_ERR_CODE;
            return 0;
        }
    }
    uint32_t low = 0;
    if (k) {
        int rc = r_bits(b, k, &low);
        if (rc != 0) return rc;
    }
    *u = (q << k) | low;
    return 0;
}

int pod_chunk_encode(const pod_row_t *rows, size_t n, const pod_chunk_fmt_t *fmt,
                     uint8_t *out, size_t out_cap) {
    if (rows == NULL || out == NULL || fmt == NULL || n == 0 || n > POD_CHUNK_MAX_ROWS ||
        !chunk_fmt_ok(fmt)) {
        return POD_CHUNK_ERR_ARG;
    }
    const unsigned n_ch = fmt->n_ch;
    for (unsigned c = 0; c < n_ch; ++c) {
        unsigned sh = pod_chunk_shift(fmt, c);
        for (size_t i = 0; i < n; ++i) {
            int32_t x = rows[i].raw[c];
            if (x < shift_lo(sh) || x > shift_hi(sh)) return POD_CHUNK_ERR_RANGE;
        }
    }
    uint8_t flags = 0;
    for (size_t i = 0; i < n; ++i) flags |= rows[i].flags;

    chunk_w_t w = {out, out_cap, 0, 0, 0, 0};
    uint8_t head[POD_CHUNK_HEADER_SIZE];
    head[0] = POD_CHUNK_MAGIC;
    put_u32le(head + 1, rows[0].seq);
    put_u32le(head + 5, rows[0].t_ms);
    head[9] = (uint8_t)n;
    head[10] = (uint8_t)n_ch;
    head[11] = flags;
    head[12] = fmt->accel_shift;
    head[13] = fmt->gyro_shift;
    for (size_t i = 0; i < POD_CHUNK_HEADER_SIZE; ++i) w_byte(&w, head[i]);
    if (flags) {
        for (size_t i = 0; i < n; ++i) w_byte(&w, rows[i].flags);
    }
    for (size_t i = 1; i < n; ++i) {
        w_varint(&w, rows[i].seq - rows[i - 1].seq);
        w_varint(&w, rows[i].t_ms - rows[i - 1].t_ms);
    }

    uint32_t z[POD_CHUNK_MAX_ROWS];
    for (unsigned c = 0; c < n_ch; ++c) {
        for (size_t i = 0; i < n; ++i) {
            int32_t e = rows[i].raw[c];
            if (i >= 1) e -= (i >= 2) ? 2 * (int32_t)rows[i - 1].raw[c] - rows[i - 2].raw[c]
                                      : (int32_t)rows[i - 1].raw[c];
            z[i] = zigzag32(e);
        }
        unsigned best_k = 0;
        uint32_t best = 0xFFFFFFFFu;
        for (unsigned k = 0; k <= 15u; ++k) {
            uint32_t bits = 0;
            for (size_t i = 0; i < n; ++i) bits += rice_bits(z[i], k);
            if (bits < best) { /* strict: the lowest k wins a tie */
                best = bits;
                best_k = k;
            }
        }
        w_bits(&w, best_k, 4);
        for (size_t i = 0; i < n; ++i) w_rice(&w, z[i], best_k);
    }
    w_bits_flush(&w);
    if (w.err || w.pos + POD_CHUNK_CRC_SIZE > out_cap) return POD_CHUNK_ERR_SPACE;
    uint32_t crc = pod_crc32(out, w.pos);
    put_u32le(out + w.pos, crc);
    return (int)(w.pos + POD_CHUNK_CRC_SIZE);
}

int pod_chunk_decode(const uint8_t *in, size_t len, pod_row_t *out_rows, size_t max_rows,
                     pod_chunk_fmt_t *fmt_out) {
    if (in == NULL || out_rows == NULL) return POD_CHUNK_ERR_ARG;
    if (len < POD_CHUNK_HEADER_SIZE + POD_CHUNK_CRC_SIZE) return POD_CHUNK_ERR_TRUNC;
    size_t body_end = len - POD_CHUNK_CRC_SIZE;
    if (pod_crc32(in, body_end) != get_u32le(in + body_end)) return POD_CHUNK_ERR_CRC;

    pod_chunk_fmt_t fmt;
    fmt.n_ch = in[10];
    fmt.accel_shift = in[12];
    fmt.gyro_shift = in[13];
    if (in[0] != POD_CHUNK_MAGIC || !chunk_fmt_ok(&fmt)) return POD_CHUNK_ERR_FORMAT;
    uint32_t n = in[9];
    uint8_t flags = in[11];
    if (n == 0 || n > POD_CHUNK_MAX_ROWS || n > max_rows) return POD_CHUNK_ERR_COUNT;

    chunk_r_t r = {in, body_end, POD_CHUNK_HEADER_SIZE};
    uint8_t row_flags[POD_CHUNK_MAX_ROWS];
    uint8_t or_flags = 0;
    for (uint32_t i = 0; i < n; ++i) row_flags[i] = 0;
    if (flags) {
        for (uint32_t i = 0; i < n; ++i) {
            int rc = r_byte(&r, &row_flags[i]);
            if (rc != 0) return rc;
            or_flags |= row_flags[i];
        }
    }
    if (or_flags != flags) return POD_CHUNK_ERR_FLAGS;

    uint32_t seq = get_u32le(in + 1);
    uint32_t t_ms = get_u32le(in + 5);
    for (uint32_t i = 0; i < n; ++i) {
        if (i > 0) {
            uint32_t dseq, dt;
            int rc = r_varint(&r, &dseq);
            if (rc != 0) return rc;
            rc = r_varint(&r, &dt);
            if (rc != 0) return rc;
            seq += dseq;
            t_ms += dt;
        }
        memset(&out_rows[i], 0, sizeof out_rows[i]);
        out_rows[i].seq = seq;
        out_rows[i].t_ms = t_ms;
        out_rows[i].flags = row_flags[i];
    }

    chunk_b_t b = {in, r.pos, (body_end - r.pos) * 8u, 0};
    for (unsigned c = 0; c < fmt.n_ch; ++c) {
        unsigned sh = pod_chunk_shift(&fmt, c);
        uint32_t k;
        int rc = r_bits(&b, 4, &k);
        if (rc != 0) return rc;
        int32_t x1 = 0, x2 = 0; /* x[i-1], x[i-2] */
        for (uint32_t i = 0; i < n; ++i) {
            uint32_t u;
            rc = r_rice(&b, (unsigned)k, &u);
            if (rc != 0) return rc;
            int32_t e = unzigzag32(u);
            int32_t x = (i == 0) ? e : (i == 1) ? e + x1 : e + 2 * x1 - x2;
            if (x < shift_lo(sh) || x > shift_hi(sh)) return POD_CHUNK_ERR_RANGE;
            out_rows[i].raw[c] = (int16_t)x;
            x2 = x1;
            x1 = x;
        }
    }
    /* The payload must end in the last byte before the CRC, padded with zero bits. */
    size_t used_bytes = (b.bit + 7u) / 8u;
    if (used_bytes * 8u != b.nbits) return POD_CHUNK_ERR_TRAILING;
    uint32_t pad = 0;
    if (r_bits(&b, (unsigned)(b.nbits - b.bit), &pad) != 0 || pad != 0) {
        return POD_CHUNK_ERR_TRAILING;
    }
    if (fmt_out) *fmt_out = fmt;
    return (int)n;
}

/* ---- BLE records ------------------------------------------------------------ */
static int put_record(uint8_t *out, size_t cap, uint8_t type, const uint8_t *payload,
                      uint8_t len) {
    if (!out || cap < (size_t)len + 2u) return -1;
    out[0] = type;
    out[1] = len;
    if (len) memcpy(out + 2, payload, len);
    return (int)len + 2;
}

int pod_ble_put_row(uint8_t *out, size_t cap, const pod_row_t *row) {
    uint8_t body[POD_BLE_ROW_PAYLOAD];
    put_u32le(body, row->seq);
    put_u32le(body + 4, row->t_ms);
    body[8] = row->flags;
    for (uint32_t i = 0; i < POD_CHANNELS; ++i) put_u16le(body + 9 + 2 * i, (uint16_t)row->raw[i]);
    return put_record(out, cap, POD_BLE_REC_ROW, body, POD_BLE_ROW_PAYLOAD);
}

int pod_ble_put_gap(uint8_t *out, size_t cap, uint32_t first, uint32_t count, uint8_t reason) {
    uint8_t body[9];
    put_u32le(body, first);
    put_u32le(body + 4, count);
    body[8] = reason;
    return put_record(out, cap, POD_BLE_REC_GAP, body, sizeof body);
}

int pod_ble_put_event(uint8_t *out, size_t cap, uint32_t seq, uint8_t exercise) {
    uint8_t body[5];
    put_u32le(body, seq);
    body[4] = exercise;
    return put_record(out, cap, POD_BLE_REC_EVENT, body, sizeof body);
}

int pod_ble_put_end(uint8_t *out, size_t cap, uint32_t next) {
    uint8_t body[4];
    put_u32le(body, next);
    return put_record(out, cap, POD_BLE_REC_END, body, sizeof body);
}

int pod_ble_put_range(uint8_t *out, size_t cap, uint32_t oldest, uint32_t next) {
    uint8_t body[8];
    put_u32le(body, oldest);
    put_u32le(body + 4, next);
    return put_record(out, cap, POD_BLE_REC_RANGE, body, sizeof body);
}

int pod_ble_put_seg(uint8_t *out, size_t cap, uint32_t session, uint16_t segment, uint32_t size,
                    uint32_t first_seq, uint32_t last_seq, uint8_t acked) {
    uint8_t body[POD_BLE_SEG_PAYLOAD];
    put_u32le(body, session);
    put_u16le(body + 4, segment);
    put_u32le(body + 6, size);
    put_u32le(body + 10, first_seq);
    put_u32le(body + 14, last_seq);
    body[18] = acked ? 1u : 0u;
    return put_record(out, cap, POD_BLE_REC_SEG, body, sizeof body);
}

int pod_ble_put_segdata(uint8_t *out, size_t cap, uint32_t offset, const uint8_t *data, size_t n) {
    if (!data || n == 0 || n > POD_BLE_SEGDATA_MAX) return -1;
    uint8_t body[4 + POD_BLE_SEGDATA_MAX];
    put_u32le(body, offset);
    memcpy(body + 4, data, n);
    return put_record(out, cap, POD_BLE_REC_SEGDATA, body, (uint8_t)(4 + n));
}

int pod_ble_put_segend(uint8_t *out, size_t cap, uint32_t session, uint16_t segment,
                       uint32_t size, uint32_t crc) {
    uint8_t body[POD_BLE_SEGEND_PAYLOAD];
    put_u32le(body, session);
    put_u16le(body + 4, segment);
    put_u32le(body + 6, size);
    put_u32le(body + 10, crc);
    return put_record(out, cap, POD_BLE_REC_SEGEND, body, sizeof body);
}

int pod_ble_put_error(uint8_t *out, size_t cap, uint8_t opcode, uint8_t code, uint32_t session,
                      uint16_t segment) {
    uint8_t body[POD_BLE_ERROR_PAYLOAD];
    body[0] = opcode;
    body[1] = code;
    put_u32le(body + 2, session);
    put_u16le(body + 6, segment);
    return put_record(out, cap, POD_BLE_REC_ERROR, body, sizeof body);
}

int pod_ble_put_listend(uint8_t *out, size_t cap, uint16_t count) {
    uint8_t body[POD_BLE_LISTEND_PAYLOAD];
    put_u16le(body, count);
    return put_record(out, cap, POD_BLE_REC_LISTEND, body, sizeof body);
}

int pod_ble_put_ok(uint8_t *out, size_t cap, uint8_t opcode, uint32_t session, uint16_t segment) {
    uint8_t body[POD_BLE_OK_PAYLOAD];
    body[0] = opcode;
    put_u32le(body + 1, session);
    put_u16le(body + 5, segment);
    return put_record(out, cap, POD_BLE_REC_OK, body, sizeof body);
}

/* ---- flash log segments ------------------------------------------------------ */
void pod_seg_header_defaults(pod_seg_header_t *h) {
    memset(h, 0, sizeof *h);
    h->version = POD_SEG_VERSION;
    h->n_ch = POD_LOG_CHANNELS;
    h->exercise = POD_SEG_EXERCISE_UNKNOWN;
    h->sample_hz = (uint16_t)(1000u / POD_SAMPLE_PERIOD_MS);
    h->accel_shift = POD_LOG_ACCEL_SHIFT;
    h->gyro_shift = POD_LOG_GYRO_SHIFT;
    h->accel_lsb_per_g = POD_ACCEL_LSB_PER_G;
    h->gyro_lsb_per_dps = POD_GYRO_LSB_PER_DPS;
}

int pod_seg_header_put(uint8_t *out, size_t cap, const pod_seg_header_t *h) {
    if (!out || !h || cap < POD_SEG_HEADER_SIZE) return -1;
    memset(out, 0, POD_SEG_HEADER_SIZE);
    memcpy(out, POD_SEG_MAGIC, 4);
    out[4] = h->version;
    out[5] = h->role;
    put_u16le(out + 6, POD_SEG_HEADER_SIZE);
    memcpy(out + 8, h->session, POD_SESSION_LEN);
    put_u16le(out + 16, h->segment);
    out[18] = h->n_ch;
    out[19] = h->exercise;
    put_u32le(out + 20, h->first_seq);
    put_u32le(out + 24, h->first_t_ms);
    put_u16le(out + 28, h->sample_hz);
    out[30] = h->accel_shift;
    out[31] = h->gyro_shift;
    put_f32le(out + 32, h->accel_lsb_per_g);
    put_f32le(out + 36, h->gyro_lsb_per_dps);
    put_u16le(out + 40, h->calib_version);
    for (int i = 0; i < 6; ++i) put_u16le(out + 42 + 2 * i, (uint16_t)h->calib_offset[i]);
    for (int i = 0; i < 3; ++i) put_u16le(out + 54 + 2 * i, (uint16_t)h->gyro_bias[i]);
    put_u32le(out + 60, h->time_unix_s);
    put_u16le(out + 64, h->time_unix_ms);
    put_u32le(out + 66, h->time_t_ms);
    /* 70..75 reserved, zero */
    put_u32le(out + 76, pod_crc32(out, 76));
    return POD_SEG_HEADER_SIZE;
}

int pod_seg_header_get(const uint8_t *in, size_t len, pod_seg_header_t *h) {
    if (!in || !h || len < POD_SEG_HEADER_SIZE) return -1;
    if (memcmp(in, POD_SEG_MAGIC, 4) != 0) return -2;
    if (in[4] != POD_SEG_VERSION || get_u16le(in + 6) != POD_SEG_HEADER_SIZE) return -3;
    if (pod_crc32(in, 76) != get_u32le(in + 76)) return -4;
    memset(h, 0, sizeof *h);
    h->version = in[4];
    h->role = in[5];
    memcpy(h->session, in + 8, POD_SESSION_LEN);
    h->segment = get_u16le(in + 16);
    h->n_ch = in[18];
    h->exercise = in[19];
    h->first_seq = get_u32le(in + 20);
    h->first_t_ms = get_u32le(in + 24);
    h->sample_hz = get_u16le(in + 28);
    h->accel_shift = in[30];
    h->gyro_shift = in[31];
    h->accel_lsb_per_g = get_f32le(in + 32);
    h->gyro_lsb_per_dps = get_f32le(in + 36);
    h->calib_version = get_u16le(in + 40);
    for (int i = 0; i < 6; ++i) h->calib_offset[i] = (int16_t)get_u16le(in + 42 + 2 * i);
    for (int i = 0; i < 3; ++i) h->gyro_bias[i] = (int16_t)get_u16le(in + 54 + 2 * i);
    h->time_unix_s = get_u32le(in + 60);
    h->time_unix_ms = get_u16le(in + 64);
    h->time_t_ms = get_u32le(in + 66);
    if (h->n_ch < 1u || h->n_ch > POD_CHUNK_MAX_CH || h->accel_shift > POD_CHUNK_MAX_SHIFT ||
        h->gyro_shift > POD_CHUNK_MAX_SHIFT) {
        return -5;
    }
    return 0;
}

static const char HEX_DIGITS[] = "0123456789abcdef";

int pod_seg_frame_check(const uint8_t *in, size_t avail, const pod_chunk_fmt_t *fmt,
                        pod_row_t *rows, int *n_rows) {
    if (in == NULL || rows == NULL) return 0;
    if (avail < POD_SEG_FRAME_PREFIX) return -1;
    size_t k = get_u16le(in);
    if (k < POD_CHUNK_HEADER_SIZE + POD_CHUNK_CRC_SIZE || k > POD_CHUNK_MAX_BYTES) return 0;
    /* Cheap header checks first: most offsets inside a bad region fail here. */
    const uint8_t *c = in + POD_SEG_FRAME_PREFIX;
    size_t have = avail - POD_SEG_FRAME_PREFIX;
    if (have >= 1 && c[0] != POD_CHUNK_MAGIC) return 0;
    if (have >= POD_CHUNK_HEADER_SIZE) {
        pod_chunk_fmt_t f = {c[10], c[12], c[13]};
        if (c[9] == 0 || c[9] > POD_CHUNK_MAX_ROWS || !chunk_fmt_ok(&f)) return 0;
        if (fmt && (f.n_ch != fmt->n_ch || f.accel_shift != fmt->accel_shift ||
                    f.gyro_shift != fmt->gyro_shift)) {
            return 0;
        }
    }
    if (have < k) return -1;
    int n = pod_chunk_decode(c, k, rows, POD_CHUNK_MAX_ROWS, NULL);
    if (n <= 0) return 0;
    if (n_rows) *n_rows = n;
    return (int)(POD_SEG_FRAME_PREFIX + k);
}

size_t pod_seg_resync(const uint8_t *in, size_t len, size_t from, int final,
                      const pod_chunk_fmt_t *fmt, pod_row_t *rows) {
    for (size_t q = from; q < len; ++q) {
        int r = pod_seg_frame_check(in + q, len - q, fmt, rows, NULL);
        if (r > 0 || (r < 0 && !final)) return q;
    }
    return len;
}

int pod_seg_name(char *out, size_t cap, uint32_t counter, uint16_t segment, int acked) {
    /* "/s/" + 8 hex + "_" + 4 hex + ".kp?" = 20 chars + NUL */
    if (!out || cap < 21u) return -1;
    char *p = out;
    *p++ = '/';
    *p++ = 's';
    *p++ = '/';
    for (int i = 7; i >= 0; --i) *p++ = HEX_DIGITS[(counter >> (4 * i)) & 0xFu];
    *p++ = '_';
    for (int i = 3; i >= 0; --i) *p++ = HEX_DIGITS[(segment >> (4 * i)) & 0xFu];
    *p++ = '.';
    *p++ = 'k';
    *p++ = 'p';
    *p++ = acked ? 'a' : 'l';
    *p = 0;
    return 20;
}

static int hex_val(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

int pod_seg_parse_name(const char *name, uint32_t *counter, uint16_t *segment, int *acked) {
    if (!name || strlen(name) != 17u) return -1; /* 8 + 1 + 4 + 4 */
    uint32_t c = 0, s = 0;
    for (int i = 0; i < 8; ++i) {
        int v = hex_val(name[i]);
        if (v < 0) return -1;
        c = (c << 4) | (uint32_t)v;
    }
    if (name[8] != '_') return -1;
    for (int i = 9; i < 13; ++i) {
        int v = hex_val(name[i]);
        if (v < 0) return -1;
        s = (s << 4) | (uint32_t)v;
    }
    int a;
    if (strcmp(name + 13, ".kpl") == 0) {
        a = 0;
    } else if (strcmp(name + 13, ".kpa") == 0) {
        a = 1;
    } else {
        return -1;
    }
    if (counter) *counter = c;
    if (segment) *segment = (uint16_t)s;
    if (acked) *acked = a;
    return 0;
}

static int seg_older(const pod_seg_info_t *a, const pod_seg_info_t *b) {
    return a->counter < b->counter || (a->counter == b->counter && a->segment < b->segment);
}

int pod_seg_pick_victim(const pod_seg_info_t *segs, size_t n, int *unsynced) {
    int best_acked = -1, best_any = -1;
    if (unsynced) *unsynced = 0;
    if (!segs) return -1;
    for (size_t i = 0; i < n; ++i) {
        if (segs[i].locked) continue;
        if (best_any < 0 || seg_older(&segs[i], &segs[best_any])) best_any = (int)i;
        if (segs[i].acked && (best_acked < 0 || seg_older(&segs[i], &segs[best_acked]))) {
            best_acked = (int)i;
        }
    }
    if (best_acked >= 0) return best_acked;
    if (best_any >= 0 && unsynced) *unsynced = 1;
    return best_any;
}

int pod_status_put(uint8_t *out, size_t cap, const pod_status_t *s) {
    if (!out || cap < POD_STATUS_LEN || !s) return -1;
    memset(out, 0, POD_STATUS_LEN);
    out[0] = POD_STATUS_VERSION;
    out[1] = s->state;
    out[2] = s->exercise;
    out[3] = s->flags;
    out[4] = s->fw_major;
    out[5] = s->fw_minor;
    put_u16le(out + 6, s->battery_mv);
    put_u32le(out + 8, s->samples);
    put_u32le(out + 12, s->link_loss);
    put_u32le(out + 16, s->oldest);
    put_u32le(out + 20, s->next);
    put_u32le(out + 24, s->stored_bytes);
    put_u32le(out + 28, s->free_bytes);
    put_u32le(out + 32, s->session_counter);
    put_u32le(out + 36, s->overwritten);
    put_u32le(out + 40, s->log_drops);
    put_u16le(out + 44, s->unsynced_segments);
    out[46] = s->log_flags;
    out[47] = s->wifi;
    put_u32le(out + 48, s->tick_late_max_us);
    put_u32le(out + 52, s->tick_late_total_ms);
    put_u32le(out + 56, s->tick_late_count);
    put_u32le(out + 60, s->pair_timeouts);
    put_u32le(out + 64, s->pair_late);
    put_u32le(out + 68, s->log_write_max_us);
    put_u32le(out + 72, s->log_sync_max_us);
    put_u32le(out + 76, s->log_fs_max_us);
    return POD_STATUS_LEN;
}

/* ---- setup: pairing blob ------------------------------------------------------ */
int pod_prov_pack(uint8_t *out, size_t cap, const pod_prov_t *p) {
    if (!out || !p || cap < POD_PROV_BLOB_LEN) return -1;
    out[0] = p->version;
    out[1] = p->role;
    out[2] = p->channel;
    memcpy(out + 3, p->pmk, 16);
    memcpy(out + 19, p->lmk, 16);
    memcpy(out + 35, p->thigh_mac, 6);
    memcpy(out + 41, p->shank_mac, 6);
    return POD_PROV_BLOB_LEN;
}

static int all_zero(const uint8_t *p, size_t n) {
    uint8_t acc = 0;
    for (size_t i = 0; i < n; ++i) acc |= p[i];
    return acc == 0;
}

static int mac_usable(const uint8_t *m) { return !all_zero(m, 6) && (m[0] & 0x01u) == 0; }

int pod_prov_parse(const uint8_t *in, size_t len, uint8_t expected_role,
                   const uint8_t own_mac[6], pod_prov_t *out) {
    if (!in || !out || len != POD_PROV_BLOB_LEN) return POD_PROV_ERR_LEN;
    if (in[0] != POD_PROV_VERSION) return POD_PROV_ERR_VERSION;
    if (in[1] != expected_role ||
        (expected_role != POD_SEG_ROLE_THIGH && expected_role != POD_SEG_ROLE_SHANK)) {
        return POD_PROV_ERR_ROLE;
    }
    if (in[2] < 1u || in[2] > 13u) return POD_PROV_ERR_CHANNEL;
    if (all_zero(in + 3, 16) || all_zero(in + 19, 16)) return POD_PROV_ERR_KEY;
    const uint8_t *thigh = in + 35, *shank = in + 41;
    if (!mac_usable(thigh) || !mac_usable(shank) || memcmp(thigh, shank, 6) == 0) {
        return POD_PROV_ERR_MAC;
    }
    if (own_mac && memcmp(expected_role == POD_SEG_ROLE_THIGH ? thigh : shank, own_mac, 6) != 0) {
        return POD_PROV_ERR_OWN_MAC;
    }
    out->version = in[0];
    out->role = in[1];
    out->channel = in[2];
    memcpy(out->pmk, in + 3, 16);
    memcpy(out->lmk, in + 19, 16);
    memcpy(out->thigh_mac, thigh, 6);
    memcpy(out->shank_mac, shank, 6);
    return 0;
}

const uint8_t *pod_prov_peer_mac(const pod_prov_t *p) {
    return p->role == POD_SEG_ROLE_THIGH ? p->shank_mac : p->thigh_mac;
}

void pod_prov_wipe(pod_prov_t *p) {
    volatile uint8_t *b = (volatile uint8_t *)p;
    for (size_t i = 0; i < sizeof *p; ++i) b[i] = 0;
}

/* ---- setup: calibration ------------------------------------------------------- */
void pod_cal_acc_init(pod_cal_acc_t *a) { memset(a, 0, sizeof *a); }

void pod_cal_acc_add(pod_cal_acc_t *a, const int16_t raw[6]) {
    if (a->n == 0xFFFFFFFFu) return;
    a->n++;
    for (int i = 0; i < 6; ++i) {
        a->sum[i] += raw[i];
        a->sumsq[i] += (int64_t)raw[i] * raw[i];
    }
}

static int16_t round_i16(double v) {
    double r = floor(v + 0.5);
    if (r > 32767.0) return 32767;
    if (r < -32768.0) return -32768;
    return (int16_t)r;
}

uint8_t pod_cal_compute(const pod_cal_acc_t *a, uint32_t min_samples, pod_cal_result_t *out) {
    memset(out, 0, sizeof *out);
    uint32_t n = a->n;
    out->n = (uint16_t)(n > 0xFFFFu ? 0xFFFFu : n);
    if (n == 0 || n < min_samples) {
        out->status = POD_CAL_FEW_SAMPLES;
        return out->status;
    }
    double mean[6];
    for (int i = 0; i < 6; ++i) {
        mean[i] = (double)a->sum[i] / n;
        /* variance from exact integer sums: n*sumsq - sum^2 >= 0, no cancellation */
        double num = (double)a->sumsq[i] * n - (double)a->sum[i] * (double)a->sum[i];
        double var = num > 0.0 ? num / ((double)n * (double)n) : 0.0;
        float sd = (float)sqrt(var);
        if (i < 3) out->accel_std[i] = sd;
        else out->gyro_std[i - 3] = sd;
    }
    double norm = sqrt(mean[0] * mean[0] + mean[1] * mean[1] + mean[2] * mean[2]);
    out->accel_norm = (float)norm;
    for (int i = 0; i < 3; ++i) {
        out->gyro_bias[i] = round_i16(mean[3 + i]);
        double target = norm > 0.0 ? mean[i] * (double)POD_ACCEL_LSB_PER_G / norm : 0.0;
        out->accel_offset[i] = round_i16(mean[i] - target);
    }
    uint8_t st = POD_CAL_OK;
    for (int i = 0; i < 3 && st == POD_CAL_OK; ++i) {
        if (out->gyro_std[i] > POD_CAL_GYRO_STD_MAX) st = POD_CAL_GYRO_MOVING;
    }
    for (int i = 0; i < 3 && st == POD_CAL_OK; ++i) {
        if (out->accel_std[i] > POD_CAL_ACCEL_STD_MAX) st = POD_CAL_ACCEL_MOVING;
    }
    if (st == POD_CAL_OK && (norm < POD_CAL_G_MIN || norm > POD_CAL_G_MAX)) st = POD_CAL_GRAVITY;
    out->status = st;
    return st;
}

int pod_cal_rec_put(uint8_t *out, size_t cap, const pod_cal_rec_t *r) {
    if (!out || !r || cap < POD_CAL_REC_LEN) return -1;
    out[0] = POD_CAL_REC_FORMAT;
    put_u16le(out + 1, r->version);
    for (int i = 0; i < 3; ++i) put_u16le(out + 3 + 2 * i, (uint16_t)r->gyro_bias[i]);
    for (int i = 0; i < 3; ++i) put_u16le(out + 9 + 2 * i, (uint16_t)r->accel_offset[i]);
    put_u32le(out + 15, r->unix_s);
    return POD_CAL_REC_LEN;
}

int pod_cal_rec_get(const uint8_t *in, size_t len, pod_cal_rec_t *r) {
    if (!in || !r || len < POD_CAL_REC_LEN || in[0] != POD_CAL_REC_FORMAT) return -1;
    r->version = get_u16le(in + 1);
    for (int i = 0; i < 3; ++i) r->gyro_bias[i] = (int16_t)get_u16le(in + 3 + 2 * i);
    for (int i = 0; i < 3; ++i) r->accel_offset[i] = (int16_t)get_u16le(in + 9 + 2 * i);
    r->unix_s = get_u32le(in + 15);
    return 0;
}

void pod_cal_to_header(const pod_cal_rec_t *r, pod_seg_header_t *h) {
    h->calib_version = r->version;
    for (int i = 0; i < 3; ++i) {
        h->calib_offset[i] = r->accel_offset[i];
        h->calib_offset[3 + i] = 0;
        h->gyro_bias[i] = r->gyro_bias[i];
    }
}

/* ---- setup: markers ----------------------------------------------------------- */
uint8_t pod_mark_flag(uint8_t kind) {
    if (kind == POD_MARK_STANDING_ZERO) return POD_FLAG_MARK_ZERO;
    if (kind == POD_MARK_MARKER) return POD_FLAG_MARK_MARKER;
    return 0;
}

uint8_t pod_mark_take(pod_mark_t *m, uint32_t row_seq) {
    if (!m->flags || row_seq < m->seq) return 0;
    uint8_t f = m->flags;
    m->flags = 0;
    return f;
}

/* ---- sampler lateness --------------------------------------------------------- */
void pod_late_init(pod_late_t *l, int64_t base_us, uint32_t period_us) {
    memset(l, 0, sizeof *l);
    l->base_us = base_us;
    l->period_us = period_us;
}

uint32_t pod_late_update(pod_late_t *l, uint32_t n, int64_t now_us) {
    int64_t due = l->base_us + ((int64_t)n + 1) * (int64_t)l->period_us;
    int64_t late = now_us - due;
    if (late <= 0) return 0;
    uint32_t u = late > 0xFFFFFFFFll ? 0xFFFFFFFFu : (uint32_t)late;
    if (u > l->max_us) l->max_us = u;
    l->total_us += u;
    if (u > POD_LATE_COUNT_US) l->count++;
    return u;
}

/* ---- setup records ------------------------------------------------------------ */
int pod_ble_put_info(uint8_t *out, size_t cap, const pod_info_t *info) {
    uint8_t body[POD_BLE_INFO_PAYLOAD];
    if (!info) return -1;
    body[0] = POD_INFO_VERSION;
    body[1] = info->role;
    memcpy(body + 2, info->mac, 6);
    body[8] = info->fw_major;
    body[9] = info->fw_minor;
    body[10] = info->flags;
    put_u16le(body + 11, info->calib_version);
    put_u32le(body + 13, info->session_counter);
    return put_record(out, cap, POD_BLE_REC_INFO, body, sizeof body);
}

int pod_ble_put_cal(uint8_t *out, size_t cap, const pod_cal_result_t *r, uint16_t calib_version,
                    uint32_t unix_s) {
    uint8_t body[POD_BLE_CAL_PAYLOAD];
    if (!r) return -1;
    body[0] = r->status;
    put_u16le(body + 1, calib_version);
    put_u16le(body + 3, r->n);
    for (int i = 0; i < 3; ++i) put_u16le(body + 5 + 2 * i, (uint16_t)r->gyro_bias[i]);
    for (int i = 0; i < 3; ++i) put_u16le(body + 11 + 2 * i, (uint16_t)r->accel_offset[i]);
    put_f32le(body + 17, r->accel_norm);
    for (int i = 0; i < 3; ++i) put_f32le(body + 21 + 4 * i, r->gyro_std[i]);
    for (int i = 0; i < 3; ++i) put_f32le(body + 33 + 4 * i, r->accel_std[i]);
    put_u32le(body + 45, unix_s);
    return put_record(out, cap, POD_BLE_REC_CAL, body, sizeof body);
}

int pod_ble_put_mark(uint8_t *out, size_t cap, uint32_t session, uint32_t seq, uint8_t kind) {
    uint8_t body[POD_BLE_MARK_PAYLOAD];
    put_u32le(body, session);
    put_u32le(body + 4, seq);
    body[8] = kind;
    return put_record(out, cap, POD_BLE_REC_MARK, body, sizeof body);
}

/* ---- shank BLE window ----------------------------------------------------------- */
int pod_sble_quick_boot(uint32_t stored, uint32_t *next) {
    uint32_t n = stored >= POD_SBLE_QUICK_BOOTS ? POD_SBLE_QUICK_BOOTS : stored + 1u;
    if (n >= POD_SBLE_QUICK_BOOTS) {
        *next = 0;
        return 1;
    }
    *next = n;
    return 0;
}

static void sble_enter(pod_sble_t *s, uint8_t state, uint32_t now) {
    s->state = state;
    s->since_ms = now;
}

void pod_sble_init(pod_sble_t *s, int provisioned, int setup_mode, uint32_t now_ms) {
    s->last_rec_ms = now_ms;
    if (!provisioned) sble_enter(s, POD_SBLE_UNPROV, now_ms);
    else if (setup_mode) sble_enter(s, POD_SBLE_SETUP, now_ms);
    else sble_enter(s, POD_SBLE_OFF, now_ms);
}

uint8_t pod_sble_step(pod_sble_t *s, const pod_sble_in_t *in) {
    uint32_t now = in->now_ms;
    int sync_req = in->req_seen && (in->req_flags & POD_REQ_ENTER_SYNC);
    if (in->req_rec_clean) s->last_rec_ms = now;
    switch (s->state) {
    case POD_SBLE_UNPROV:
        break;
    case POD_SBLE_SETUP:
        if ((uint32_t)(now - s->since_ms) >= POD_SBLE_SETUP_MS ||
            (in->prov_stored && in->disconnected)) {
            s->last_rec_ms = now; /* the idle timer starts when setup mode ends */
            sble_enter(s, POD_SBLE_CLOSING, now);
        }
        break;
    case POD_SBLE_SYNC:
        if (in->req_rec_clean && !sync_req) sble_enter(s, POD_SBLE_CLOSING, now);
        break;
    case POD_SBLE_CLOSING:
        if (sync_req) sble_enter(s, POD_SBLE_SYNC, now);
        else if (in->radio_idle) sble_enter(s, POD_SBLE_OFF, now);
        break;
    case POD_SBLE_OFF:
    default:
        if (sync_req || (uint32_t)(now - s->last_rec_ms) >= POD_SBLE_IDLE_MS) {
            sble_enter(s, POD_SBLE_SYNC, now);
        }
        break;
    }
    return s->state;
}

int pod_sble_ble_allowed(uint8_t state) {
    return state == POD_SBLE_UNPROV || state == POD_SBLE_SETUP || state == POD_SBLE_SYNC;
}

int pod_sble_log_allowed(uint8_t state) { return state == POD_SBLE_OFF; }

/* ---- GETCAL ------------------------------------------------------------------- */
int pod_ble_put_cal_stored(uint8_t *out, size_t cap, const pod_cal_rec_t *r) {
    if (!r || r->version == 0) return -1;
    pod_cal_result_t res;
    memset(&res, 0, sizeof res);
    res.status = POD_CAL_STORED;
    for (int i = 0; i < 3; ++i) {
        res.gyro_bias[i] = r->gyro_bias[i];
        res.accel_offset[i] = r->accel_offset[i];
    }
    return pod_ble_put_cal(out, cap, &res, r->version, r->unix_s);
}

/* ---- reply ordering ------------------------------------------------------------ */
void pod_rq_init(pod_rq_t *q) { memset(q, 0, sizeof *q); }

int pod_rq_push(pod_rq_t *q, const pod_rq_item_t *it) {
    if (q->count >= POD_RQ_CAP) {
        q->lost++;
        return 0;
    }
    q->item[(q->head + q->count) % POD_RQ_CAP] = *it;
    q->count++;
    return 1;
}

uint32_t pod_rq_space(const pod_rq_t *q) { return POD_RQ_CAP - q->count; }

int pod_rq_pop_before(pod_rq_t *q, uint32_t before, int all, pod_rq_item_t *out) {
    if (q->count == 0) return 0;
    const pod_rq_item_t *it = &q->item[q->head];
    if (!all && (int32_t)(it->ticket - before) >= 0) return 0;
    *out = *it;
    q->head = (q->head + 1) % POD_RQ_CAP;
    q->count--;
    return 1;
}

int pod_rq_put_record(uint8_t *out, size_t cap, const pod_rq_item_t *it) {
    if (!it) return -1;
    if (it->code == 0) return pod_ble_put_ok(out, cap, it->op, it->session, it->segment);
    return pod_ble_put_error(out, cap, it->op, it->code, it->session, it->segment);
}

uint8_t pod_start_refusal(int provisioned, int have_window, int cal_active, int wifi_active,
                          int recording) {
    if (!provisioned || !have_window) return POD_BLE_ERR_NOT_READY;
    if (cal_active) return POD_BLE_ERR_BUSY;
    if (wifi_active) return POD_BLE_ERR_NOT_READY;
    if (recording) return POD_BLE_ERR_RECORDING;
    return 0;
}
