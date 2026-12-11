import type { Metadata } from "next";
import { Code, Table } from "@/components/ui";

export const metadata: Metadata = { title: "Firmware" };

export default function Firmware() {
  return (
    <>
      <h1>Firmware</h1>
      <p>One PlatformIO project (Arduino framework, NimBLE) with two environments. Install <a href="https://platformio.org/">PlatformIO</a>, then:</p>
      <Code>{`cd firmware/knee_pod_s3
pio run -e thigh -t upload     # the T pod
pio run -e shank -t upload     # the S pod
pio device monitor             # 115200 baud
sh test/host/run.sh            # unit tests, no hardware needed`}</Code>
      <p>Take the battery out before plugging in USB unless you fitted the diode.</p>
      <h2 id="passkey">Pairing code</h2>
      <p>Each pod makes its own random 6-digit code. Read it over USB and write it on a label.</p>
      <Code>{`# needs pyserial; run from the repository root
python firmware/knee_pod_s3/tools/provision.py show-passkey --port /dev/ttyACM0`}</Code>
      <p>Keep serial logs private: they can contain the code.</p>
      <h2>Where things are</h2>
      <Table head={["File", "What it does"]} rows={[
        ["src/main_thigh.cpp, src/main_shank.cpp", "The two roles. The thigh owns the clock."],
        ["src/config.h", "Sample rate, radio power, battery thresholds, version"],
        ["include/pins.h", "Pin map"],
        ["lib/pod_core/", "Wire formats, codec, calibration, state machines. Pure C, tested on your computer."],
        ["src/log_store.cpp", "Recording to flash (LittleFS)"],
        ["src/ble_link.cpp, src/pod_service.cpp", "Bluetooth service and commands"],
        ["src/wifi_sync.cpp", "Thigh-only upload over home Wi-Fi"],
      ].map(([file, what]) => [<code key={file}>{file}</code>, what])} />
      <h2>Settings you might change</h2>
      <Table head={["Constant", "Default", "Note"]} rows={[
        [<code key="a">POD_SAMPLE_PERIOD_MS</code>, "40 (25 Hz)", <>In <code>pod_core.h</code>. <code>KP_TICK_MS</code> and <code>KP_TICK_US</code> must match, and anything that assumes the rate must be re-checked.</>],
        [<code key="a">KP_ESPNOW_TX_QDBM</code>, "32 (8 dBm)", "Pod-to-pod radio power. Raise it first if you see link loss."],
        [<code key="a">KP_BLE_TX_DBM</code>, "0", "Bluetooth power"],
        [<code key="a">KP_LED_SHIFT</code>, "1", "LED dimming (halves brightness per step)"],
        [<code key="a">KP_BATTERY_WARN_V</code>, "3.5", "Amber light below this voltage"],
        [<code key="a">KP_FW_MAJOR / MINOR</code>, "1 / 2", "Bump when you ship a change"],
      ]} />
      <h2>Behaviour worth knowing</h2>
      <ul>
        <li>A paired thigh pod <strong>starts recording at power-on</strong>. One power-on is one session.</li>
        <li>The shin pod keeps Bluetooth <strong>off while recording</strong>. It opens when the thigh asks, or after 30 s without a recording thigh.</li>
        <li>Three quick power cycles (on, off within 5 s, three times) put the shin pod in setup mode for 5 minutes.</li>
        <li>No model runs on the pods.</li>
      </ul>
      <h2>Updates over Bluetooth</h2>
      <p>Build, then pick <code>.pio/build/thigh/firmware.bin</code> (or <code>shank</code>) in the app under <strong>Me → Pods &amp; updates</strong>. There are two firmware slots: the new image is checked with SHA-256, and a pod that fails to start properly rolls back.</p>
      <div className="note safety"><p>Images are <strong>not signed</strong>. Only a paired phone can flash, but anyone who builds a file can flash their own pod with it. Only install files you trust.</p></div>
      <h2>Flash layout</h2>
      <Table head={["Partition", "Offset", "Size"]} rows={[
        ["nvs (settings, keys)", "0x9000", "24 KiB"], ["otadata", "0x10000", "8 KiB"], ["ota_0", "0x20000", "1.5 MiB"],
        ["ota_1", "0x1A0000", "1.5 MiB"], ["log", "0x320000", "896 KiB"],
      ]} />
      <p>The build fails if the image gets within 64 KiB of the slot size. The thigh image has the least room.</p>
    </>
  );
}
