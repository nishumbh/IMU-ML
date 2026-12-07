import React from "react";
import {
  AbsoluteFill,
  Easing,
  interpolate,
  useCurrentFrame,
  useVideoConfig,
} from "remotion";
import { cueTimes, SCRIPT } from "./script";

export const C = {
  bg: "#0d1b2a",
  panel: "#1b2a3d",
  accent: "#4cc9f0",
  accent2: "#f72585",
  ok: "#80ed99",
  text: "#f1f5f9",
  dim: "#94a3b8",
};
export const FONT = "Inter, 'Helvetica Neue', Arial, sans-serif";

const ease = Easing.bezier(0.16, 1, 0.3, 1);
const clamp = { extrapolateLeft: "clamp", extrapolateRight: "clamp" } as const;

/** Fades + slides children in at `at` (fraction 0–1 of the scene's length), so cues scale when a scene is retimed. */
export const Appear: React.FC<{
  at?: number;
  children: React.ReactNode;
  style?: React.CSSProperties;
}> = ({ at = 0, children, style }) => {
  const frame = useCurrentFrame();
  const { fps } = useVideoConfig();
  const durationInFrames = useSceneLen();
  const start = at * durationInFrames;
  return (
    <div
      style={{
        opacity: interpolate(frame, [start, start + 0.6 * fps], [0, 1], { ...clamp, easing: ease }),
        translate: interpolate(frame, [start, start + 0.6 * fps], ["0px 30px", "0px 0px"], { ...clamp, easing: ease }),
        ...style,
      }}
    >
      {children}
    </div>
  );
};

/** Scene shell: section label, title, body, and the scene's subtitles from script.ts. */
export const Scene: React.FC<{
  num: number;
  title: string;
  children?: React.ReactNode;
}> = ({ num, title, children }) => {
  const frame = useCurrentFrame();
  const { fps } = useVideoConfig();
  const durationInFrames = useSceneLen();
  return (
    <AbsoluteFill
      style={{
        backgroundColor: C.bg,
        fontFamily: FONT,
        color: C.text,
        padding: "100px 140px 0",
        opacity: interpolate(
          frame,
          [0, 0.4 * fps, durationInFrames - 0.4 * fps, durationInFrames],
          [0, 1, 1, 0],
          clamp,
        ),
      }}
    >
      <div style={{ fontSize: 30, color: C.accent, letterSpacing: 4, fontWeight: 600 }}>
        {String(num).padStart(2, "0")} — {title.toUpperCase()}
      </div>
      <div style={{ flex: 1, position: "relative", marginTop: 30 }}>{children}</div>
      <Subtitle num={num} />
    </AbsoluteFill>
  );
};

/** Shows the current cue for this scene, with a short fade between cues. */
const Subtitle: React.FC<{ num: number }> = ({ num }) => {
  const frame = useCurrentFrame();
  const { fps } = useVideoConfig();
  const t = frame / fps;
  // hold each line through the pause before the next one, so the subtitle doesn't flicker off
  const cues = cueTimes(SCRIPT[num - 1]).map((c, i, all) => ({ ...c, to: i + 1 < all.length ? all[i + 1].from : c.to + 0.4 }));
  const cue = cues.find((c) => t >= c.from && t < c.to);
  const fade = 0.15;
  return (
    <div
      style={{
        height: 190,
        display: "flex",
        alignItems: "center",
        justifyContent: "center",
        borderTop: `2px solid ${C.panel}`,
        paddingBottom: 40,
      }}
    >
      {cue && (
        <div
          style={{
            maxWidth: 1400,
            textAlign: "center",
            fontSize: 42,
            lineHeight: 1.3,
            color: C.text,
            textWrap: "balance",
            opacity: interpolate(t, [cue.from, cue.from + fade, cue.to - fade, cue.to], [0, 1, 1, 0], clamp),
          }}
        >
          {cue.text}
        </div>
      )}
    </div>
  );
};

/** Stand-in for footage still to be filmed. */
export const Placeholder: React.FC<{ label: string; style?: React.CSSProperties }> = ({
  label,
  style,
}) => (
  <div
    style={{
      border: `3px dashed ${C.dim}`,
      borderRadius: 24,
      display: "flex",
      alignItems: "center",
      justifyContent: "center",
      color: C.dim,
      fontSize: 36,
      textAlign: "center",
      padding: 30,
      ...style,
    }}
  >
    🎬 {label}
  </div>
);

export const Box: React.FC<{ children: React.ReactNode; color?: string; style?: React.CSSProperties }> = ({
  children,
  color = C.accent,
  style,
}) => (
  <div
    style={{
      background: C.panel,
      border: `3px solid ${color}`,
      borderRadius: 20,
      padding: "24px 32px",
      fontSize: 40,
      fontWeight: 600,
      textAlign: "center",
      ...style,
    }}
  >
    {children}
  </div>
);

/** Length of the current scene in frames (useVideoConfig inside a Sequence reports the whole video). */
export const SceneLen = React.createContext(1);
export const useSceneLen = () => React.useContext(SceneLen);
