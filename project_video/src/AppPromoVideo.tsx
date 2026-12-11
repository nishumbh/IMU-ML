import React from "react";
import {
  AbsoluteFill,
  OffthreadVideo,
  interpolate,
  staticFile,
  useCurrentFrame,
} from "remotion";
import { C } from "./ui";

const clamp = {
  extrapolateLeft: "clamp",
  extrapolateRight: "clamp",
} as const;

// Recording is played at playbackRate 0.7, so container times are x1.428.
const SEGMENTS = [
  {
    from: 0,
    to: 5.5,
    title: "One step at a time",
    body: "Today's exercise, your best bend, and your week at a glance.",
  },
  {
    from: 5.5,
    to: 11.5,
    title: "Pick what your physio gave you",
    body: "Knee bends · Straightening · Walking",
  },
  {
    from: 11.5,
    to: 19.5,
    title: "Live knee angle",
    body: "Dial, reps and best bend — thigh & shin pods stream 50x a second.",
  },
  {
    from: 19.5,
    to: 23.5,
    title: "A gentle summary",
    body: "Reps, best bend, and how your knee felt — shareable with your physio.",
  },
  {
    from: 23.5,
    to: 27,
    title: "Progress over weeks",
    body: "Every session, your best bend, over time.",
  },
  { from: 27, to: 30, title: "", body: "" },
];

const Caption: React.FC<{ t: number }> = ({ t }) => {
  const seg =
    SEGMENTS.find((s) => t >= s.from && t < s.to) ?? SEGMENTS[SEGMENTS.length - 1];
  if (!seg.title) return null;
  const opacity = interpolate(
    t,
    [seg.from, seg.from + 0.4, seg.to - 0.4, seg.to],
    [0, 1, 1, 0],
    clamp,
  );
  return (
    <div style={{ opacity, width: 760 }}>
      <div
        style={{
          fontSize: 54,
          fontWeight: 700,
          lineHeight: 1.12,
          color: C.text,
          marginBottom: 18,
        }}
      >
        {seg.title}
      </div>
      <div style={{ fontSize: 34, lineHeight: 1.35, color: C.dim }}>{seg.body}</div>
    </div>
  );
};

export const AppPromoVideo: React.FC = () => {
  const frame = useCurrentFrame();
  const t = frame / 30;
  const titleOpacity = interpolate(t, [0, 0.6, 2.6, 3.4], [0, 1, 1, 0], clamp);
  const endOpacity = interpolate(t, [27, 27.6], [0, 1], clamp);
  return (
    <AbsoluteFill
      style={{ backgroundColor: C.bg, fontFamily: "Inter, Arial, sans-serif" }}
    >
      <div
        style={{
          position: "absolute",
          left: 140,
          top: 150,
          opacity: titleOpacity,
        }}
      >
        <div style={{ fontSize: 92, fontWeight: 800, color: C.text }}>KneePod</div>
        <div style={{ fontSize: 44, color: C.accent, marginTop: 10 }}>
          Rehab you can actually see
        </div>
      </div>
      <div
        style={{
          position: "absolute",
          left: 140,
          bottom: 170,
          width: 760,
        }}
      >
        <Caption t={t} />
      </div>
      {t >= 27 && (
        <div
          style={{
            position: "absolute",
            left: 140,
            top: 380,
            width: 760,
            opacity: endOpacity,
          }}
        >
          <div style={{ fontSize: 48, fontWeight: 700, color: C.text, lineHeight: 1.2 }}>
            Post-op recovery · sports rehab
          </div>
          <div style={{ fontSize: 40, color: C.accent, marginTop: 16 }}>
            progress between appointments
          </div>
          <div style={{ fontSize: 24, color: C.dim, marginTop: 44 }}>
            Research prototype — not a medical device
          </div>
        </div>
      )}
      <div
        style={{
          position: "absolute",
          right: 170,
          top: 40,
          width: 452,
          height: 1000,
          borderRadius: 44,
          background: "#000",
          padding: 10,
          boxShadow: "0 24px 80px rgba(0,0,0,0.55)",
          boxSizing: "border-box",
        }}
      >
        <div
          style={{
            borderRadius: 36,
            overflow: "hidden",
            position: "relative",
            width: "100%",
            height: "100%",
          }}
        >
          <OffthreadVideo
            src={staticFile("app/phone_recording.mp4")}
            playbackRate={0.7}
            muted
            style={{ width: "100%", height: "100%", objectFit: "cover" }}
          />
          <div
            style={{
              position: "absolute",
              top: 14,
              left: "50%",
              transform: "translateX(-50%)",
              width: 110,
              height: 22,
              borderRadius: 12,
              background: "#000",
              opacity: 0.85,
            }}
          />
        </div>
      </div>
    </AbsoluteFill>
  );
};
