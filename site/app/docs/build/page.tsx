import type { Metadata } from "next";
import { Code, Table } from "@/components/ui";

export const metadata: Metadata = { title: "Print and assemble" };

export default function Build() {
  return (
    <>
      <h1>Print and assemble</h1>
      <p>
        <a className="btn" href="/downloads/braceyourself-rev8.1-print-files.zip" download>Print files (3MF)</a>{" "}
        <a className="btn ghost" href="/downloads/braceyourself-rev8.1-step-files.zip" download>CAD models (STEP)</a>
      </p>
      <p>3MF files are meshes ready for your slicer. STEP files are the exact solid models, for editing in CAD.</p>
      <h2>What to print</h2>
      <Table head={["Part", "Quantity", "Material"]} rows={[
        ["Pod body", "2", "PETG"], ["Pod lid", "2", "PETG"], ["Strap plate, thigh", "1", "TPU 95A"], ["Strap plate, shin", "1", "TPU 95A"],
      ]} />
      <p>The body and lid need no supports; the strap plates have break-away fins built in. Print one body and lid first to test the snap fit, because it depends on your printer and material.</p>
      <h2>Assemble</h2>
      <ol className="steps">
        <li><h3>Measure your parts</h3><p>Several dimensions in the CAD are assumed. Check your boards, switch and cell with calipers.</p></li>
        <li><h3>Sensor on the floor</h3><p>The GY-521 lies flat under where the controller will sit. Fix it with foam tape or a dot of hot glue.</p></li>
        <li><h3>Controller on the ledge</h3><p>In the corner ledge, USB-C facing its opening. No header pins on the controller: wires solder to its pads.</p></li>
        <li><h3>Switch and battery</h3><p>Drop the switch into the notch at the top of the opposite wall; lay the cell flat beside the stack.</p></li>
        <li><h3>Magnets and lid</h3><p>Three 6 mm magnets in the pod base and three in the plate (check polarity first), then snap the lid on and thread the 38 mm strap.</p></li>
      </ol>
      <div className="note">
        <p><strong>Sensor direction matters.</strong> The sensor&apos;s <strong>+Y axis must run across the leg</strong>, the same way the strap goes, in both pods.</p>
        <p>Check: open the live data view, hold the pod with the strap direction level, and tip it like a bending knee. <strong>gy</strong> should change the most. If gx does, the sensor is turned 90°.</p>
      </div>
      <h2>Change the enclosure</h2>
      <p>The case is parametric Python. Dimensions live in <code>tech/cad/common.py</code>, which also stops the build if parts no longer fit.</p>
      <Code>{`# from the repository root, with build123d installed
.venv/bin/python tech/cad/build_all.py        # rebuild tech/cad/out/
.venv/bin/python tech/cad/freeze_revision.py  # keep it as a revision`}</Code>
      <p>Set a new <code>REVISION</code> name in <code>common.py</code> before you start, so older designs stay intact.</p>
    </>
  );
}
