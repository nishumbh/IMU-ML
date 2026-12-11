import React from "react";
import { Easing, Img, interpolate, staticFile, useCurrentFrame, useVideoConfig } from "remotion";
import { StlView } from "./StlView";
import { Appear, Box, C, Scene, useSceneLen } from "./ui";

const row: React.CSSProperties = { display: "flex", gap: 40, alignItems: "center" };
const col: React.CSSProperties = { display: "flex", flexDirection: "column", gap: 22 };
const clamp = { extrapolateLeft: "clamp", extrapolateRight: "clamp" } as const;
const ease = Easing.bezier(0.65, 0, 0.35, 1);
const rad = (d: number) => (d * Math.PI) / 180;

// Subtitles and scene timing live in script.ts. Appear `at` = fraction of scene length.

/** Seated leg doing extensions, with a pod on the thigh and on the shin. */
const Leg: React.FC<{ size?: number }> = ({ size = 1 }) => {
  const frame = useCurrentFrame();
  const { fps } = useVideoConfig();
  // knee bend 90° (seated) -> 10° (extended) and back, every 3 s
  const phase = (frame / fps / 3) % 1;
  const flex = 90 - 80 * Math.sin(phase * Math.PI) ** 2;
  const hip = { x: 120, y: 200 };
  const knee = { x: 400, y: 200 };
  const sx = Math.cos(rad(flex)), sy = Math.sin(rad(flex)); // shank direction
  const ankle = { x: knee.x + 280 * sx, y: knee.y + 280 * sy };
  const pod = { x: knee.x + 150 * sx, y: knee.y + 150 * sy };
  const pulse = (frame % 15) / 15;
  return (
    <svg width={760 * size} height={560 * size} viewBox="0 0 760 560">
      <rect x={40} y={225} width={330} height={24} rx={8} fill={C.panel} />
      <rect x={60} y={249} width={18} height={280} fill={C.panel} />
      <rect x={330} y={249} width={18} height={280} fill={C.panel} />
      <line x1={hip.x} y1={hip.y} x2={knee.x} y2={knee.y} stroke="#cbd5e1" strokeWidth={58} strokeLinecap="round" />
      <line x1={knee.x} y1={knee.y} x2={ankle.x} y2={ankle.y} stroke="#cbd5e1" strokeWidth={46} strokeLinecap="round" />
      <line x1={ankle.x} y1={ankle.y} x2={ankle.x + 70 * sy} y2={ankle.y - 70 * sx} stroke="#cbd5e1" strokeWidth={30} strokeLinecap="round" />
      <circle cx={knee.x} cy={knee.y} r={30} fill="#e2e8f0" />
      <rect x={235} y={148} width={90} height={34} rx={10} fill={C.accent} />
      <g transform={`translate(${pod.x} ${pod.y}) rotate(${flex})`}>
        <rect x={-40} y={-52} width={80} height={30} rx={10} fill={C.accent2} />
      </g>
      <circle cx={(280 + pod.x) / 2} cy={(165 + pod.y) / 2} r={20 + pulse * 60} fill="none" stroke={C.ok} strokeWidth={4} opacity={1 - pulse} />
      <text x={40} y={60} fill={C.dim} fontSize={34}>knee bend {Math.round(flex)}°</text>
    </svg>
  );
};

export const Hook = () => (
  <Scene
    num={1}
    title="Hook"
  >
    <div style={{ ...row, height: "100%" }}>
      <div style={{ flex: 1 }}>
        <Appear at={0.02}>
          <div style={{ fontSize: 110, fontWeight: 800, lineHeight: 1.05 }}>
            Rehab,
            <br />
            <span style={{ color: C.accent }}>unwatched.</span>
          </div>
        </Appear>
        <Appear at={0.55}>
          <div style={{ fontSize: 48, color: C.dim, marginTop: 40 }}>A wireless knee-rehab tracker</div>
        </Appear>
      </div>
      <Appear at={0.5} style={{ flex: 1 }}>
        <Leg />
      </Appear>
    </div>
  </Scene>
);

export const Idea = () => (
  <Scene
    num={2}
    title="The idea"
  >
    <div style={{ ...row, justifyContent: "center", height: "100%", gap: 26 }}>
      <Appear at={0.08}><Box color={C.accent2}>Shank pod</Box></Appear>
      <Appear at={0.12}><div style={{ fontSize: 34, color: C.ok, textAlign: "center" }}>⟷<br />wireless</div></Appear>
      <Appear at={0.1}><Box>Thigh pod</Box></Appear>
      <Appear at={0.35}><div style={{ fontSize: 50 }}>→</div></Appear>
      <Appear at={0.35}><Box color={C.ok}>microSD</Box></Appear>
      <Appear at={0.48}><div style={{ fontSize: 50 }}>→</div></Appear>
      <Appear at={0.48}><Box color={C.ok}>Laptop</Box></Appear>
      <Appear at={0.58}><div style={{ fontSize: 50 }}>→</div></Appear>
      <Appear at={0.58}><Box color={C.ok}>Website</Box></Appear>
    </div>
  </Scene>
);

/** Wiring diagram from docs/HARDWARE.md (C3-Zero pod). */
const Wiring = () => {
  const frame = useCurrentFrame();
  const d = useSceneLen();
  const draw = (a: number) => interpolate(frame, [a * d, (a + 0.08) * d], [1, 0], clamp);
  const chip = (x: number, y: number, w: number, h: number, label: string, sub: string, color: string, a: number) => (
    <g opacity={interpolate(frame, [a * d, (a + 0.04) * d], [0, 1], clamp)}>
      <rect x={x} y={y} width={w} height={h} rx={14} fill={C.panel} stroke={color} strokeWidth={4} />
      <text x={x + w / 2} y={y + h / 2 - 4} textAnchor="middle" fill={C.text} fontSize={30} fontWeight={700}>{label}</text>
      <text x={x + w / 2} y={y + h / 2 + 30} textAnchor="middle" fill={C.dim} fontSize={22}>{sub}</text>
    </g>
  );
  const wire = (path: string, color: string, a: number, label: [number, number, string]) => (
    <g>
      <path d={path} fill="none" stroke={color} strokeWidth={5} pathLength={1} strokeDasharray="1" strokeDashoffset={draw(a)} />
      <text x={label[0]} y={label[1]} fill={color} fontSize={22} opacity={1 - draw(a)}>{label[2]}</text>
    </g>
  );
  return (
    <svg width={880} height={560}>
      {chip(300, 200, 260, 150, "ESP32-C3-Zero", "microcontroller", C.accent, 0.02)}
      {chip(20, 20, 220, 120, "GY-521", "MPU6050 IMU", C.accent, 0.12)}
      {chip(20, 400, 220, 120, "1S LiPo", "swappable", C.ok, 0.22)}
      {chip(640, 20, 220, 120, "microSD", "thigh only", C.accent2, 0.36)}
      {chip(640, 400, 220, 120, "Button", "thigh only", C.accent2, 0.4)}
      {wire("M240 80 H270 V240 H300", C.accent, 0.14, [250, 175, "I²C"])}
      {wire("M240 460 H270 V310 H300", C.ok, 0.24, [180, 385, "switch → 5V"])}
      {wire("M560 240 H600 V80 H640", C.accent2, 0.38, [612, 175, "SPI"])}
      {wire("M560 310 H600 V460 H640", C.accent2, 0.42, [570, 390, "GPIO20"])}
    </svg>
  );
};

export const Hardware = () => (
  <Scene
    num={3}
    title="Hardware"
  >
    <div style={{ ...row, height: "100%" }}>
      <Wiring />
      <div style={{ ...col, flex: 1 }}>
        <Appear at={0.05}><Box style={{ textAlign: "left", fontSize: 34 }}>ESP32-C3 microcontroller</Box></Appear>
        <Appear at={0.15}><Box style={{ textAlign: "left", fontSize: 34 }}>MPU6050 accel + gyro</Box></Appear>
        <Appear at={0.25}><Box color={C.ok} style={{ textAlign: "left", fontSize: 34 }}>Swappable battery</Box></Appear>
        <Appear at={0.38}><Box color={C.accent2} style={{ textAlign: "left", fontSize: 34 }}>Thigh: microSD + button</Box></Appear>
        <Appear at={0.62}><Box color={C.ok} style={{ textAlign: "left", fontSize: 34 }}>ESP-NOW · 50 Hz</Box></Appear>
      </div>
    </div>
  </Scene>
);

const RevBar: React.FC<{ label: string; mm: number; at: number }> = ({ label, mm, at }) => {
  const frame = useCurrentFrame();
  const d = useSceneLen();
  return (
    <div style={{ display: "flex", alignItems: "center", gap: 20, fontSize: 34 }}>
      <div style={{ width: 110, color: C.dim }}>{label}</div>
      <div style={{ height: 50, borderRadius: 12, background: C.accent, width: interpolate(frame, [at * d, (at + 0.05) * d], [0, mm * 5], clamp) }} />
      <div style={{ fontWeight: 700 }}>{mm} mm</div>
    </div>
  );
};

/** Turntable of the real thigh-pod CAD; lid lifts and snaps back, battery door slides out, strap plate drops. */
const PodTurntable = () => {
  const frame = useCurrentFrame();
  const d = useSceneLen();
  const f = (a: number, b: number) => interpolate(frame, [a * d, b * d], [0, 1], { ...clamp, easing: ease });
  const lid = 28 * (f(0.3, 0.38) - f(0.5, 0.56));
  const door = 40 * (f(0.42, 0.5) - f(0.6, 0.66));
  const plate = -22 * (f(0.75, 0.82) - f(0.94, 1));
  return (
    <StlView
      width={900}
      height={560}
      scale={6.2}
      yaw={-35 + (frame / d) * 140}
      pitch={28}
      parts={[
        { file: "strap_plate_thigh", color: "#80ed99", offset: [0, 0, plate] },
        { file: "thigh_pod_body", color: "#4cc9f0" },
        { file: "battery_door", color: "#f72585", offset: [0, door, 0] },
        { file: "thigh_pod_lid", color: "#dbe4ee", offset: [0, 0, lid] },
      ]}
    />
  );
};

export const Enclosure = () => (
  <Scene
    num={4}
    title="The enclosure"
  >
    <div style={{ ...row, height: "100%", gap: 20 }}>
      <PodTurntable />
      <div style={{ ...col, flex: 1 }}>
        <RevBar label="Rev 1" mm={88} at={0.12} />
        <RevBar label="Rev 3" mm={62} at={0.2} />
        <Appear at={0.32}><Box style={{ textAlign: "left", fontSize: 34 }}>No screws: snap-on lid</Box></Appear>
        <Appear at={0.42}><Box color={C.accent2} style={{ textAlign: "left", fontSize: 34 }}>Side battery door</Box></Appear>
        <Appear at={0.74}><Box color={C.ok} style={{ textAlign: "left", fontSize: 34 }}>Strap plate + soft TPU saddle</Box></Appear>
      </div>
    </div>
  </Scene>
);

/** Two-segment leg with live knee angle and true vs estimated trace. */
const KneeAnim = () => {
  const frame = useCurrentFrame();
  const { fps } = useVideoConfig();
  const t = frame / fps;
  const trueAngle = 45 + 40 * Math.sin(t * 1.3);
  const est = (tt: number) => 45 + 40 * Math.sin(tt * 1.3) + 1.5 * Math.sin(tt * 7.1) * Math.cos(tt * 2.3);
  const thigh = 20;
  const hip = { x: 250, y: 60 };
  const L = 220;
  const knee = { x: hip.x + L * Math.sin(rad(thigh)), y: hip.y + L * Math.cos(rad(thigh)) };
  const shankDir = rad(thigh - trueAngle);
  const ankle = { x: knee.x + L * Math.sin(shankDir), y: knee.y + L * Math.cos(shankDir) };

  const W = 760, H = 380, win = 8;
  const pts = (fn: (x: number) => number) =>
    Array.from({ length: 120 }, (_, i) => {
      const tt = t - win + (i / 119) * win;
      return `${(i / 119) * W},${H - (Math.max(0, fn(tt)) / 100) * H}`;
    }).join(" ");

  return (
    <div style={{ ...row, height: "100%" }}>
      <svg width={640} height={560}>
        <line x1={hip.x} y1={hip.y} x2={knee.x} y2={knee.y} stroke={C.accent} strokeWidth={26} strokeLinecap="round" />
        <line x1={knee.x} y1={knee.y} x2={ankle.x} y2={ankle.y} stroke={C.accent2} strokeWidth={26} strokeLinecap="round" />
        <circle cx={knee.x} cy={knee.y} r={18} fill={C.text} />
        <text x={20} y={540} fill={C.text} fontSize={40} fontWeight={700}>
          knee = thigh − shank = {trueAngle.toFixed(0)}°
        </text>
      </svg>
      <div>
        <svg width={W} height={H} style={{ background: C.panel, borderRadius: 16 }}>
          <polyline points={pts((x) => 45 + 40 * Math.sin(x * 1.3))} fill="none" stroke={C.dim} strokeWidth={8} />
          <polyline points={pts(est)} fill="none" stroke={C.ok} strokeWidth={3} />
        </svg>
        <div style={{ fontSize: 28, marginTop: 16 }}>
          <span style={{ color: C.dim }}>■ true</span>&nbsp;&nbsp;
          <span style={{ color: C.ok }}>■ complementary filter</span>&nbsp;&nbsp;
          <b>≈ 1.5° error (simulated motion)</b>
        </div>
      </div>
    </div>
  );
};

export const Angle = () => (
  <Scene
    num={5}
    title="Measuring the knee angle"
  >
    <KneeAnim />
  </Scene>
);

export const ML = () => (
  <Scene
    num={6}
    title="Machine learning on the chip"
  >
    <div style={{ ...row, height: "100%", alignItems: "flex-start" }}>
      <div style={{ ...col, flex: 1 }}>
        <Appear at={0.04}><Box style={{ textAlign: "left" }}>KneE-PAD · 31 patients</Box></Appear>
        <Appear at={0.2}><Box style={{ textAlign: "left" }}>Tested on unseen people</Box></Appear>
        <Appear at={0.26}><Box style={{ textAlign: "left" }}>32-tree random forest · 58 KB</Box></Appear>
        <Appear at={0.36}><Box color={C.accent2} style={{ textAlign: "left" }}>~65% on leg extensions</Box></Appear>
        <Appear at={0.42}><Box color={C.accent2} style={{ textAlign: "left" }}>~¼ of wrong reps passed as correct</Box></Appear>
      </div>
      <Appear at={0.62} style={{ flex: 1 }}>
        <div style={{ background: "#000", borderRadius: 16, padding: 40, fontFamily: "monospace", fontSize: 40, color: C.ok, lineHeight: 1.6 }}>
          $ on-device test
          <br />
          matches: 60/60
          <br />
          latency: ~0.8–1.1 ms
          <br />
          <span style={{ color: C.text }}>→ the bottleneck is data</span>
        </div>
      </Appear>
    </div>
  </Scene>
);

/** Screenshot of the real web app's import page in a browser frame, with a passphrase being typed. */
const BrowserShot = () => {
  const frame = useCurrentFrame();
  const d = useSceneLen();
  const typed = Math.round(interpolate(frame, [0.3 * d, 0.45 * d], [0, 14], clamp));
  return (
    <div style={{ borderRadius: 16, overflow: "hidden", border: `3px solid ${C.panel}`, width: 960, position: "relative" }}>
      <div style={{ background: C.panel, height: 40, display: "flex", gap: 10, alignItems: "center", paddingLeft: 16 }}>
        {["#f87171", "#fbbf24", "#4ade80"].map((c) => (
          <div key={c} style={{ width: 14, height: 14, borderRadius: 7, background: c }} />
        ))}
        <div style={{ color: C.dim, fontSize: 20, marginLeft: 20 }}>Knee Brace Journey</div>
      </div>
      <Img
        src={staticFile("img/web_import.png")}
        style={{ width: 960, display: "block" }}
      />
      {/* passphrase field is at y≈418–460 of the 1440×900 screenshot */}
      <div style={{ position: "absolute", left: (290 / 1440) * 960, top: 40 + (428 / 900) * 600, fontSize: 22, color: "#111", letterSpacing: 3 }}>
        {"•".repeat(typed)}
      </div>
    </div>
  );
};

export const Privacy = () => (
  <Scene
    num={7}
    title="Privacy and the website"
  >
    <div style={{ ...row, height: "100%", gap: 30 }}>
      <div style={{ ...col, width: 560 }}>
        <Appear at={0.04}><Box style={{ textAlign: "left", fontSize: 34 }}>🔒 AES-256 on the microSD</Box></Appear>
        <Appear at={0.25}><Box style={{ textAlign: "left", fontSize: 34 }}>Decrypted in your browser</Box></Appear>
        <Appear at={0.5}><Box color={C.ok} style={{ textAlign: "left", fontSize: 34 }}>Nothing is uploaded</Box></Appear>
        <Appear at={0.6}><Box color={C.ok} style={{ textAlign: "left", fontSize: 30 }}>Sessions/week · streaks · minutes · range of motion</Box></Appear>
      </div>
      <Appear at={0.15}>
        <BrowserShot />
      </Appear>
    </div>
  </Scene>
);

export const Next = () => (
  <Scene
    num={8}
    title="What's next"
  >
    <div style={{ ...row, height: "100%" }}>
      <div style={{ ...col, flex: 1.3 }}>
        <Appear at={0.03}><Box style={{ textAlign: "left", fontSize: 34 }}>1 · Labelled sessions, own straps, ethics approval</Box></Appear>
        <Appear at={0.2}><Box style={{ textAlign: "left", fontSize: 34 }}>2 · Validate angle against a reference</Box></Appear>
        <Appear at={0.35}><Box style={{ textAlign: "left", fontSize: 34 }}>3 · Full pipeline on the board</Box></Appear>
        <Appear at={0.5}>
          <div style={{ fontSize: 46, fontWeight: 800, marginTop: 20 }}>
            Research prototype — <span style={{ color: C.accent2 }}>not a medical device</span>
          </div>
        </Appear>
      </div>
      <Appear at={0.6} style={{ flex: 1 }}>
        <Leg size={0.85} />
      </Appear>
    </div>
  </Scene>
);
