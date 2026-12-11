import Link from "next/link";
import { LegScene, PodViewer } from "@/components/Lazy";
import Tilt from "@/components/Tilt";

export default function Home() {
  return (
    <div className="wrap">
      <section className="hero">
        <div>
          <p className="eyebrow">Knee exercise, at home</p>
          <h1>Know your knee is on track.</h1>
          <p className="lead">
            Two small pods, one above the knee and one below. Your phone shows how far you are bending while you
            exercise, and keeps a record you can share with your physio.
          </p>
          <div className="actions">
            <Link className="btn" href="/guide">Get started</Link>
            <Link className="btn ghost" href="/docs">Build or hack them</Link>
          </div>
        </div>
        <PodViewer />
      </section>

      <section className="split">
        <LegScene />
        <div>
          <p className="eyebrow">How it works</p>
          <h2>Am I doing this right?</h2>
          <p>
            That was the main worry we heard from people doing knee exercises alone between physio visits. So the app
            answers it while you move.
          </p>
          <p>
            Each pod has a motion sensor. By comparing how the thigh and the shin tilt, the phone works out the angle of
            your knee and tells you in plain words when you are in range.
          </p>
        </div>
      </section>

      <section>
        <p className="eyebrow">Made to be easy to live with</p>
        <h2>Small things that matter</h2>
        <div className="grid">
          <Tilt className="mint"><h3>Two identical pods</h3><p>Each is about 42 × 49 × 25 mm, with a curved plate that sits on the leg.</p></Tilt>
          <Tilt className="sky"><h3>No cables between them</h3><p>The pods talk to each other wirelessly and to your phone over Bluetooth.</p></Tilt>
          <Tilt className="peach"><h3>Swappable battery</h3><p>Lift the lid, swap the cell, carry on. Nothing to unscrew.</p></Tilt>
          <Tilt className="butter"><h3>Your data stays with you</h3><p>It lives on your phone and leaves only when you choose to share it.</p></Tilt>
        </div>
      </section>

      <section>
        <p className="eyebrow">The app</p>
        <h2>Calm, clear, and on your side</h2>
        <div className="shots">
          {[["today", 585, "Today: what to do next"], ["exercise", 628, "Pick your exercise"],
            ["live", 908, "See your bend as you move"], ["finish", 698, "Say how it felt"]].map(([name, height, text]) => (
            <figure key={name}>
              <img src={`/screens/${name}.webp`} width={540} height={Number(height)} alt={String(text)} loading="lazy" />
              <figcaption>{text}</figcaption>
            </figure>
          ))}
        </div>
      </section>
    </div>
  );
}
