import type { Metadata } from "next";
import Link from "next/link";
import { Table } from "@/components/ui";

export const metadata: Metadata = { title: "User guide" };

const dot = (color: string, text: string) => <><span className="dot" style={{ background: color }} />{text}</>;

export default function Guide() {
  return (
    <div className="wrap">
      <section>
        <p className="eyebrow">User guide</p>
        <h1>From box to first exercise</h1>
        <p className="lead">About ten minutes the first time. After that: switch on, strap on, go.</p>
        <p><a href="#setup">Set up</a> · <a href="#wear">Wear</a> · <a href="#exercise">Exercise</a> · <a href="#save">Save and share</a> · <a href="#care">Battery and care</a> · <a href="#lights">Lights</a> · <a href="#help">Help</a></p>
        <div className="note safety">
          <p><strong>Before you start.</strong> This is a research prototype, not a medical device. Follow the limits your
            physio or surgeon gave you, whatever the screen says. Never put a pod on broken skin or near a wound or
            incision, and stop if anything hurts or irritates.</p>
        </div>
      </section>

      <section id="setup">
        <h2>1. Set up (once)</h2>
        <p>You need the two pods marked <strong>T</strong> (thigh) and <strong>S</strong> (shin), charged batteries fitted,
          your kit card with the pod codes, and an Android phone (Android 10 or newer) with the BraceYourself app.</p>
        <ol className="steps">
          <li><h3>Turn on your pods</h3><p>Open the app, allow Bluetooth, and slide both switches on. A new pod glows blue. Tap <strong>Find my pods</strong>.</p></li>
          <li><h3>Enter the codes</h3><p>Your phone asks for a 6-digit code for each pod. It is on your kit card. Built the pods yourself? See <Link href="/docs/firmware#passkey">where to find the code</Link>.</p></li>
          <li><h3>Introduce the pods</h3><p>Tap <strong>Introduce my pods</strong> so they can talk to each other while you move.</p></li>
          <li><h3>Restart both</h3><p>Switch both off, then on again, and tap <strong>I&apos;ve restarted them</strong>. Then tap <strong>Set the clock</strong> so sessions get the right date.</p></li>
          <li><h3>Quick still check</h3><p>For each pod in turn: lay it flat on a table, lid up, and don&apos;t touch the table for 5 seconds. If it says the pod moved, just try again.</p></li>
        </ol>
      </section>

      <section id="wear">
        <h2>2. Wear them</h2>
        <div className="grid">
          <div className="card mint"><h3>T goes above</h3><p>On the front of your thigh, about a hand above the kneecap.</p></div>
          <div className="card sky"><h3>S goes below</h3><p>On the front of your shin, just under the bony bump below the knee.</p></div>
          <div className="card peach"><h3>Snug, not tight</h3><p>The strap runs round the leg through both sides of the pod. Put both pods on the same way round.</p></div>
        </div>
      </section>

      <section id="exercise">
        <h2>3. Do your exercise</h2>
        <ol className="steps">
          <li><h3>Pick one</h3><p>Open <strong>Exercise</strong> and choose Knee bends, Straightening or Walking: whichever your physio gave you.</p></li>
          <li><h3>Stand tall and still</h3><p>This sets your straight-leg starting point. Do it every time you put the pods on.</p></li>
          <li><h3>Move slowly</h3><p>The dial shows your knee angle, and the green band is the range to aim for. There is no rush.</p></li>
          <li><h3>Finish</h3><p>Tap <strong>Finish</strong> and tell the app how your knee felt.</p></li>
        </ol>
        <p>Treat the number as an estimate. In tests on simulated sensor data it was typically within about 5–6° of a lab
          reference. It has not yet been checked against a lab measurement on people wearing these pods.</p>
      </section>

      <section id="save">
        <h2>4. Save and share</h2>
        <p>The pods keep recordings until your phone has them. If <strong>Today</strong> says recordings are waiting, tap
          <strong> Save</strong>. <strong>Progress</strong> shows your sessions over time, and <strong>Share with my physio</strong> sends
          them with whatever app you choose. Nothing leaves your phone unless you share it.</p>
        <p>Save every few sessions: a pod has room for roughly an hour of recording (an estimate), and when it is full
          the oldest recording is overwritten, even if it has not been saved.</p>
      </section>

      <section id="care">
        <h2>5. Battery and care</h2>
        <ul>
          <li>Switch the pods off when you finish.</li>
          <li>To change a battery, lift the lid off, unplug the cell, plug in a charged one and click the lid back.</li>
          <li>Charge batteries <strong>only in the external charger</strong>, never in the pod, at 350 mA or less, on a surface that cannot burn, while you are around.</li>
          <li>Never use a swollen, damaged or unprotected battery.</li>
          <li>Keep the pods dry. They are not waterproof or sweat-sealed.</li>
        </ul>
        <p>If the angle drifts while you stand still, or after a drop or an update, go to <strong>Me → Recalibrate pods</strong>.</p>
      </section>

      <section id="lights">
        <h2>What the lights mean</h2>
        <h3>Thigh pod (T)</h3>
        <Table head={["Light", "Meaning"]} rows={[
          [dot("#2459d6", "Blue"), "Starting up, or not set up yet"],
          [dot("#2459d6", "Blue / purple / yellow, bright"), "Recording knee bends / straightening / walking"],
          [dot("#5b6b99", "Same colour, very dim"), "Stopped"],
          [dot("#e08a1e", "Amber"), "Battery low (only on pods with a battery sensor)"],
          [dot("#c62f2f", "Red"), "Something is wrong inside: sensor or radio"],
        ]} />
        <h3>Shin pod (S)</h3>
        <Table head={["Light", "Meaning"]} rows={[
          [dot("#2459d6", "Blue, steady"), "Not set up yet"],
          [dot("#35b8c9", "Cyan, blinking fast"), "Setup mode"],
          [dot("#ffffff", "White, blinking slowly"), "Setup saved: switch off and on"],
          [dot("#35b8c9", "Cyan, dim / bright"), "Waiting for the phone / connected"],
          [dot("#2c9e55", "Green / dim green"), "Recording / on but not recording"],
          [dot("#e08a1e", "Amber"), "Battery low"],
          [dot("#c62f2f", "Red"), "Something is wrong inside"],
        ]} />
      </section>

      <section id="help">
        <h2>When something is not right</h2>
        <details><summary>The app can&apos;t find my pods</summary><p>Check Bluetooth is on, both switches are on and the batteries are charged, and keep the phone close. The shin pod turns its Bluetooth off while it records: that is normal, and the thigh pod speaks for it.</p></details>
        <details><summary>Pairing fails after I used &quot;forget&quot; or changed phones</summary><p>Remove the pod from your phone&apos;s Bluetooth settings too (Connected devices → the pod → Forget), then connect again.</p></details>
        <details><summary>It lost the shin pod during an exercise</summary><p>Keep going. Check afterwards that both pods are strapped on the front of the leg and that the shin battery is charged.</p></details>
        <details><summary>The angle looks wrong</summary><p>Stand straight and still to set the starting point again. Check T is above and S is below, both the same way round. Then recalibrate.</p></details>
        <details><summary>I want to start fresh</summary><p><strong>Me → Pods &amp; updates → Erase all data on the pods</strong>. Recordings already on your phone are kept; unsaved ones are lost.</p></details>
      </section>
    </div>
  );
}
