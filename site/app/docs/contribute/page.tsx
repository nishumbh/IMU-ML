import type { Metadata } from "next";
import { Code, Table } from "@/components/ui";
import { REPO_URL } from "@/lib/site";

export const metadata: Metadata = { title: "Contributing" };

export default function Contribute() {
  return (
    <>
      <h1>Contributing</h1>
      <p className="lead">Bug reports, fixes, build notes and ideas are welcome. You don&apos;t need to write code to help.</p>
      <p>
        <a className="btn" href={`${REPO_URL}/issues`}>Report a problem</a>{" "}
        <a className="btn ghost" href={REPO_URL}>View the source</a>
      </p>

      <h2>Ways to help</h2>
      <ul>
        <li>Build a pair and tell us where the instructions or the fit let you down.</li>
        <li>Compare the knee angle with a proper reference.</li>
        <li>Measure real battery life and storage time.</li>
        <li>Improve the enclosure, especially comfort and keeping sweat out.</li>
      </ul>

      <h2>A good bug report</h2>
      <p>What you did, what you expected and what happened, plus the firmware version, which pod (thigh or shin), the CAD revision and your phone.</p>
      <div className="note safety">
        <p>Issues are public. <strong>Never post</strong> pairing codes, keys, Wi-Fi details, Bluetooth or MAC addresses, serial logs that contain them, or anyone&apos;s movement recordings.</p>
      </div>

      <h2>Send a change</h2>
      <ol className="steps">
        <li><h3>Fork and branch</h3><p>Start a branch from <code>main</code>, one change per pull request.</p></li>
        <li><h3>Make it and check it</h3><p>Run the checks below for what you touched.</p></li>
        <li><h3>Open a pull request</h3><p>Say what changed, why, and what you tested. Say if you did not try it on real pods.</p></li>
      </ol>
      <Code>{`git clone ${REPO_URL}.git
cd IMU-ML
git switch -c my-change`}</Code>
      <Table head={["You changed", "Run"]} rows={[
        ["Firmware", <code key="a">sh firmware/knee_pod_s3/test/host/run.sh</code>],
        ["", <code key="b">cd firmware/knee_pod_s3 && pio run -e thigh -e shank</code>],
        ["Tools or Python", <code key="c">pip install -e &apos;.[dev]&apos; && pytest tests tech/iot/tests</code>],
        ["Android app", <code key="d">cd android && ./gradlew :protocol:test :app:assembleDebug</code>],
        ["Website", <code key="e">cd site && npm ci && npm run build</code>],
        ["Enclosure CAD", <code key="f">python tech/cad/build_all.py</code>],
      ]} />

      <h2>Ground rules</h2>
      <ul>
        <li>A protocol or file format change updates the firmware, <code>ble_share.py</code>, the app and <code>docs/APP_PROTOCOL.md</code> together.</li>
        <li>A new enclosure design gets a new revision name and is frozen. Never overwrite an old one.</li>
        <li>This is not a medical device. No medical claims, and no recording other people without consent and any ethics approval you need.</li>
      </ul>

      <h2>License</h2>
      <p>The project is released under the <a href={`${REPO_URL}/blob/main/LICENSE`}>MIT license</a>, and contributions are accepted under the same terms. You can use, change and share it, including commercially, if you keep the copyright and license notice. It comes with no warranty. The font, libraries and datasets keep their own terms.</p>
    </>
  );
}
