import type { Metadata } from "next";
import { Code, Table } from "@/components/ui";

export const metadata: Metadata = { title: "Hardware and wiring" };

export default function Hardware() {
  return (
    <>
      <h1>Hardware and wiring</h1>
      <p>Both pods carry the same parts. <a href="/downloads/braceyourself-parts.csv" download>Download the parts list (CSV)</a>; prices in it are rough estimates.</p>
      <Table head={["Per pod", "Part"]} rows={[
        ["Controller", "Waveshare ESP32-C3-Zero (4 MB flash, no PSRAM, RGB LED on GPIO10)"],
        ["Sensor", "GY-521 breakout (MPU6050, 6-axis)"],
        ["Battery", "Protected 1S LiPo, PKCELL LP552035 (350 mAh, JST-PH), plus a spare"],
        ["Switch", "SS12D00 slide switch on the battery line"],
        ["Optional", "SS14 diode; 2 × 100 kΩ for battery sensing"],
      ]} />
      <h2>Pins</h2>
      <p>The source of truth is <code>include/pins.h</code>. Check every pad against the silkscreen before soldering.</p>
      <Table head={["Signal", "C3-Zero", "Goes to"]} rows={[
        ["I²C SDA", "GPIO1", "GY-521 SDA"], ["I²C SCL", "GPIO3", "GY-521 SCL"],
        ["3V3", "3V3 pad", "GY-521 VCC"], ["Ground", "GND", "GY-521 GND and battery −"],
        ["IMU address", "(AD0 on the GY-521)", "Thigh: GND (0x68). Shin: 3V3 (0x69)"],
        ["Battery sense", "GPIO0", "Middle of the 100 k / 100 k divider"],
        ["Power in", "5V pad", "Battery + through the switch"],
      ]} />
      <Code>{`LiPo + --JST--+-- switch -- [SS14, optional] -- 5V pad
              |
              +-- 100k --+-- 100k -- GND      (optional battery sense)
                         |
                       GPIO0

3V3 -> VCC    GND -> GND    GPIO1 -> SDA    GPIO3 -> SCL
AD0 -> GND (thigh)  or  3V3 (shin)`}</Code>
      <p>Don&apos;t add I²C pull-ups: most GY-521 boards already have them. Leave INT, XDA and XCL unconnected. Without the divider the firmware reports &quot;no battery sensor&quot; and skips the low-battery warning.</p>
      <div className="note safety">
        <p><strong>USB and battery together.</strong> With no SS14 diode, <strong>always remove the battery before plugging in USB</strong>.</p>
        <p>With the diode, you lose about 0.3 V. The board&apos;s 5V pad is rated from 3.7 V, so on paper the cell must stay above about 4.0 V. This trade-off is still open.</p>
      </div>
      <h2>Before first power-on</h2>
      <ul>
        <li>Multimeter: no short between 3V3 and GND, or between 5V and GND.</li>
        <li>Confirm the battery plug&apos;s polarity matches your socket.</li>
        <li>USB only: 3V3 reads 3.3 V.</li>
        <li>Serial monitor shows the sensor was found. If not, check the address and wiring first; a marginal board may need a slower I²C clock (100 kHz).</li>
      </ul>
    </>
  );
}
