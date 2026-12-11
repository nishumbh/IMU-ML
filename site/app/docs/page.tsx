import type { Metadata } from "next";
import Link from "next/link";
import { Code, Table } from "@/components/ui";
import { REPO_URL } from "@/lib/site";

export const metadata: Metadata = { title: "Tech docs" };

export default function Overview() {
  return (
    <>
      <p className="eyebrow">Tech docs</p>
      <h1>Open the lid</h1>
      <p className="lead">Everything you need to build, flash, talk to and change the pods. Written for firmware version 1.2 and enclosure rev 8.1.</p>
      <Code>{` thigh pod (T)                                    shin pod (S)
 ESP32-C3 + MPU6050  <---- ESP-NOW, 25 Hz ---->   same hardware
   | logs its own 6 channels                        | logs its own 6 channels
   +---------- Bluetooth LE (T: also Wi-Fi) --------+
                             |
                        Android app
          merge, calibrate, knee angle, form model`}</Code>
      <Table head={["Piece", "In the source tree"]} rows={[
        ["Pod firmware (C++, PlatformIO)", <code key="a">firmware/knee_pod_s3/</code>],
        ["Android app (Kotlin, Compose)", <code key="a">android/</code>],
        ["Enclosure CAD (build123d, Python)", <code key="a">tech/cad/</code>],
        ["Command-line Bluetooth client", <code key="a">tech/iot/tools/ble_share.py</code>],
        ["Knee angle and models (Python)", <code key="a">src/knee_rehab/</code>],
      ]} />
      <p>{REPO_URL
        ? <>Source code: <a href={REPO_URL}>{REPO_URL}</a></>
        : "The source tree is not linked here yet. Ask the team for access."}</p>
      <div className="note">
        <p>The folder name <code>knee_pod_s3</code> is historical: the boards are ESP32-<strong>C3</strong>-Zero.</p>
        <p><strong>Status:</strong> research prototype. Many limits and timings quoted here come from the code and build output and have not been measured on hardware. Verify before you rely on them.</p>
      </div>
      <h2>Start here</h2>
      <p>New build: <Link href="/docs/hardware">hardware</Link> → <Link href="/docs/build">print and assemble</Link> → <Link href="/docs/firmware">flash</Link> → <Link href="/guide#setup">set up with the app</Link>. Writing your own client: <Link href="/docs/protocol">Bluetooth protocol</Link> and <Link href="/docs/data">data format</Link>.</p>
    </>
  );
}
