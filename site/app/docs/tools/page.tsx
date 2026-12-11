import type { Metadata } from "next";
import { Code } from "@/components/ui";

export const metadata: Metadata = { title: "Tools and hacking" };

export default function Tools() {
  return (
    <>
      <h1>Tools and hacking</h1>
      <h2>Talk to a pod from your computer</h2>
      <p><code>tech/iot/tools/ble_share.py</code> does everything the app does. Radio commands need <code>pip install bleak</code>.</p>
      <Code>{`T=tech/iot/tools/ble_share.py
python $T scan
python $T info      --address ADDR
python $T provision --thigh ADDR --shank ADDR      # pair the two pods
python $T calibrate --address ADDR --seconds 5     # pod lying still
python $T exercise squat --address ADDR
python $T mark --address ADDR --kind standing
python $T pull --address ADDR --out live.csv       # recent live window
python $T sync --address ADDR --out logs/          # stored recordings -> .kpl + .csv
python $T shank-sync --address THIGH --stop        # open the shin pod's Bluetooth`}</Code>
      <h2>Build the app</h2>
      <p>Android Studio (Ladybug or newer), SDK 35, a real phone with Android 10+. Bluetooth does not work in the emulator.</p>
      <Code>{`cd android
./gradlew :protocol:test        # protocol tests
./gradlew :app:assembleDebug    # app/build/outputs/apk/debug/app-debug.apk
adb install -r app/build/outputs/apk/debug/app-debug.apk`}</Code>
      <h2>Ideas to try</h2>
      <ul>
        <li><strong>Add an exercise:</strong> the codes live in <code>src/config.h</code>, the protocol and the app; change all three together.</li>
        <li><strong>Write another client:</strong> check your decoder against the test vectors in <code>firmware/knee_pod_s3/test/host/</code>.</li>
        <li><strong>Use the pods elsewhere:</strong> they are two synchronised 6-axis loggers. Elbow, ankle, a door hinge.</li>
      </ul>
      <h2>Before you send a change</h2>
      <Code>{`sh firmware/knee_pod_s3/test/host/run.sh
(cd firmware/knee_pod_s3 && pio run -e thigh -e shank)
python -m unittest discover -s tech/iot/tests`}</Code>
    </>
  );
}
