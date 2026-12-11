import type { Metadata } from "next";
import { Code, Table } from "@/components/ui";

export const metadata: Metadata = { title: "Data and angle" };

export default function Data() {
  return (
    <>
      <h1>Data and the knee angle</h1>
      <h2>Units</h2>
      <Table head={["Signal", "Counts per unit"]} rows={[["Acceleration", "8192 per g"], ["Rotation rate", "65.536 per °/s"]]} />
      <p>Stored data and the live stream are <strong>raw</strong>. Calibration travels with it as metadata, and you apply it: <code>corrected = raw − offset</code>.</p>
      <h2>Segment files (.kpl)</h2>
      <p>Each pod stores only its own six channels. A file is an 80-byte header followed by frames.</p>
      <Table head={["Offset", "Header field"]} rows={[
        ["0", "Magic KPL1, version, role (1 thigh, 2 shin), header length"], ["8", "Session (8 bytes), segment number, channels, exercise"],
        ["20", "First seq, first t_ms, sample rate, accel and gyro shifts"], ["32", "Accel and gyro scale (float32)"],
        ["40", "Calibration version, offsets, gyro bias"], ["60", "Time anchor: unix time and the matching t_ms"], ["76", "CRC-32 of bytes 0–75"],
      ]} />
      <p>Each frame is <code>u16 length</code> + one compressed chunk with its own CRC. Logged values are rounded (accel shifted right 3, gyro 1). Read the sample rate from the header: older recordings are 50 Hz, current firmware records at 25 Hz.</p>
      <p>To merge the two pods, match on <strong>session + seq</strong>. The thigh&apos;s clock covers both.</p>
      <h2>Knee angle</h2>
      <ol>
        <li>Apply calibration and convert units.</li>
        <li>Use the standing-still window to find gravity for each pod and to define 0°.</li>
        <li>Track each segment&apos;s tilt about the known knee axis (sensor +Y).</li>
        <li>The knee angle is the difference between thigh and shin.</li>
      </ol>
      <p>The reference is <code>src/knee_rehab/knee_angle.py</code>; the app and the firmware&apos;s test code mirror it.</p>
      <Code>{`PYTHONPATH=src python -m knee_rehab.gaitex_validate \\
    --output-dir artifacts/gaitex_angle_validation`}</Code>
      <h2>How good is it?</h2>
      <p>On the public GAITEX dataset, with our pods <em>simulated</em> from motion-capture markers (not real pod recordings), the median error against an optical reference was about 5–6° RMSE for movements of 65–110°.</p>
      <h2>The form model</h2>
      <p>A phone model is exported to ONNX with test vectors in <code>artifacts/phone_model/</code>. It reached about 80% on four classes, leaving one subject out, on simulated pods from healthy adults imitating errors in a gait exercise. It is <strong>not</strong> evidence that it works for squats, knee extensions or patients. Record and label your own data, with consent and any ethics approval you need, before showing form feedback to anyone.</p>
    </>
  );
}
