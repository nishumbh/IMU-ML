import type { Metadata } from "next";
import { Table } from "@/components/ui";

export const metadata: Metadata = { title: "Bluetooth protocol" };

const ops = (rows: string[][]) => <Table head={["Opcode", "Name", "Arguments", "Pods"]} rows={rows.map(([a, ...rest]) => [<code key={a}>{a}</code>, ...rest])} />;

export default function Protocol() {
  return (
    <>
      <h1>Bluetooth protocol</h1>
      <p>Both pods serve one GATT service. All numbers are little endian. For exact byte layouts read <code>pod_core.h</code>; <code>ble_share.py</code> is a working reference client.</p>
      <h2>Connect</h2>
      <ul>
        <li>The firmware still advertises its older internal names: <code>KneePod-T####</code> and <code>KneePod-S####</code>.</li>
        <li>LE Secure Connections with passkey. Your device must be able to type a code; &quot;just works&quot; pairing is refused.</li>
        <li>One central at a time. Ask for an MTU of 247 (at least 83 for whole status notifications).</li>
      </ul>
      <Table head={["Item", "UUID", "Access"]} rows={[
        ["Service", "7b1d0000-…", "advertised"], ["Control", "7b1d0001-…", "write with response"],
        ["Status", "7b1d0002-…", "read, notify (80 bytes, 1 Hz)"], ["Data", "7b1d0003-…", "notify (record stream)"],
      ].map(([a, id, c]) => [a, <code key={a}>{id.replace("…", "6e7e-4c2b-9a51-6b6e65000000")}</code>, c])} />
      <h2>Commands</h2>
      <p>Write the opcode byte followed by its arguments to Control. Every write gets exactly one final answer on Data, in order.</p>
      <h3>Recording</h3>
      {ops([["0x01", "START", "none", "T"], ["0x02", "STOP", "none", "T"], ["0x03", "EXERCISE", "u8: 0 none, 1 squat, 2 extension, 3 gait", "T"], ["0x04", "STREAM", "u32 start seq", "T"], ["0x23", "MARK", "u8: 1 standing zero, 2 marker", "T"]])}
      <h3>Stored recordings</h3>
      {ops([["0x10", "LIST", "none", "both"], ["0x11", "READ", "u32 session, u16 segment, u32 offset", "both"], ["0x12", "ACK", "u32 session, u16 segment", "both"], ["0x13", "DELETE", "same; only after ACK", "both"], ["0x14", "TIME", "u32 unix seconds, u16 ms", "both"], ["0x24", "SHANK_SYNC", "none (STOP first)", "T"]])}
      <h3>Setup</h3>
      {ops([["0x20", "GETINFO", "none", "both"], ["0x21", "PROVISION", "47-byte pairing blob", "both"], ["0x22", "CAL_STILL", "u8 seconds (2–10)", "both"], ["0x28", "GETCAL", "none", "both"], ["0x29", "CLEAR_BONDS", "none", "both"], ["0x25", "WIFI_SET", "SSID, password, 32-byte sync key", "T"], ["0x26", "WIFI_CLEAR", "none", "T"], ["0x27", "WIFI_SYNC", "none", "T"]])}
      <h3>Firmware update</h3>
      {ops([["0x2A", "OTA_BEGIN", "u16 version, u32 size, SHA-256", "both"], ["0x2B", "OTA_WRITE", "u32 offset, up to 232 bytes", "both"], ["0x2C", "OTA_END", "none", "both"], ["0x2D", "OTA_ABORT", "none", "both"], ["0x2E", "OTA_STREAM", "like WRITE, never answered", "both"]])}
      <h2>Data records</h2>
      <p>The Data characteristic is a byte stream of <code>type u8, length u8, payload</code>. Notifications can cut anywhere, so reassemble before parsing.</p>
      <Table head={["Type", "Record", "Type", "Record"]} rows={[
        ["0x01", "ROW: one sample from both pods", "0x09", "ERROR"], ["0x02", "END of stream", "0x0A", "LISTEND"],
        ["0x03", "GAP", "0x0B", "OK"], ["0x04", "EVENT: exercise change", "0x0C", "INFO"],
        ["0x05", "RANGE", "0x0D", "CAL"], ["0x06", "SEG: one stored segment", "0x0E", "MARK"],
        ["0x07", "SEGDATA", "0x0F", "WIFI"], ["0x08", "SEGEND with CRC-32", "", ""],
      ]} />
      <p><code>ROW</code> is <code>seq u32, t_ms u32, flags u8, 12 × i16</code> (thigh ax ay az gx gy gz, then shin). Flags: 0x01 shin link lost, 0x08 log drop, 0x10 standing zero, 0x20 marker.</p>
      <h2>Download recordings safely</h2>
      <ol>
        <li>LIST, then READ each segment, resuming from your last offset if the link drops.</li>
        <li>Check the size and CRC-32 from SEGEND and decode every chunk.</li>
        <li>Save the file, and only then ACK. Unacked data is kept for as long as there is room.</li>
      </ol>
      <h2>Wi-Fi sync (thigh)</h2>
      <p>After WIFI_SYNC the pod pauses recording, joins your network and serves HTTP on port 8080 (mDNS <code>_kneepod._tcp</code>): <code>/v1/info</code>, <code>/v1/segments</code>, <code>/v1/done</code>. Requests carry an HMAC-SHA256 and replies are AES-256-GCM sealed with keys derived from the sync key sent over Bluetooth. The password and key are stored on the pod unencrypted unless you enable flash encryption.</p>
    </>
  );
}
