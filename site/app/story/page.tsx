import type { Metadata } from "next";
import { RevisionViewer } from "@/components/Lazy";

export const metadata: Metadata = { title: "Our story" };

const CHAPTERS = [
  ["Before pods", "One board and a lot of cable", "Our first logger was one board with two sensors wired to it, writing to an SD card. It collected data, but nobody wants a cable running past their knee while they squat.",
    "Lesson: two wireless pods, each looking after its own sensor."],
  ["Rev 3.1", "A pod you can actually wear", "No screws: the lid snapped on and the battery slid out through its own little door. We rounded every corner that touched skin or strap. And because a flat pod sat up to about 6 mm off the thigh at its ends, we added a curved saddle plate so it stops rocking.",
    "Lesson: comfort is a design requirement, not a finishing touch."],
  ["Rev 4 → 6", "Making room for real parts", "Real modules have header pins, real SD boards are bigger than listed, and a real battery has a plug that needs somewhere to go. We added a wiring bay and an inner deck and fitted the actual parts. Each fix was sensible; together they made the pod grow to 66 × 60 × 29 mm.",
    "Lesson: easier to build, harder to wear."],
  ["Rev 7", "Taking things away", "So we asked what the pod really needed. The SD card went (recordings now live in the chip's own memory and sync to the phone). The button went (the app does that). The battery door and inner deck went. Both pods now share one body and one lid.",
    "Lesson: moving work to the phone made the thing on your leg much smaller."],
  ["Rev 8", "Built the way hands build it", "We printed rev 7, assembled it, and looked at what we actually did. The little support posts weren't needed. The switch moved to the top of the wall, the battery moved in close, and the pod lost another 7 mm of width.",
    "Lesson: watch the build, then draw the CAD."],
  ["Rev 8.1", "Three millimetres", "The USB opening didn't line up with the port on the built board. We moved it 3 mm. Not glamorous, but it is the difference between a pod you can update with a cable and one you can't.",
    "Lesson: ship the small fixes."],
];

export default function Story() {
  return (
    <div className="wrap">
      <section>
        <p className="eyebrow">Our story</p>
        <h1>Smaller, simpler, kinder to wear</h1>
        <p className="lead">We print, build, strap on, get annoyed, and change it. Here is how the pod got from there to here. Spin the real CAD models and compare them.</p>
        <RevisionViewer />
      </section>
      <section className="stats">
        <div className="card mint"><strong>56%</strong>less volume than rev 6, our biggest pod (rev 8.1, without strap bars)</div>
        <div className="card sky"><strong>1</strong>body and lid design for both pods</div>
        <div className="card peach"><strong>0</strong>screws</div>
      </section>
      <section>
        <ol className="timeline">
          {CHAPTERS.map(([tag, title, text, lesson]) => (
            <li key={tag} className="card">
              <p className="eyebrow">{tag}</p>
              <h3>{title}</h3>
              <p>{text}</p>
              <p><span className="chip good">{lesson}</span></p>
            </li>
          ))}
        </ol>
      </section>
      <section>
        <h2>The inside changed too</h2>
        <div className="grid">
          <div className="card"><h3>The thinking moved to the phone</h3><p>We tried running the movement model on the pods themselves. Now they only record, and the phone does the analysis. Simpler pods, and the model can improve without touching them.</p></div>
          <div className="card"><h3>The app stopped talking like an engineer</h3><p>The first version showed addresses, sequence numbers and raw sensor counts. The redesign starts from your questions: are my pods ready, what do I do today, am I in range, am I getting better? The numbers are still there, behind a switch.</p></div>
          <div className="card"><h3>Cooler running</h3><p>The pods sit a hand or two apart with the phone close by, so full radio power only made heat. We turned it down and halved the sampling rate to 25 per second.</p></div>
        </div>
      </section>
      <section>
        <h2>What&apos;s still ahead</h2>
        <p>Checking the angle against a proper reference on people, recording our own labelled exercises before the app gives any feedback on form, measuring real battery and storage life, and making the pods friendlier to sweat. We would rather tell you than pretend.</p>
      </section>
    </div>
  );
}
