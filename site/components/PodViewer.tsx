"use client";

// The rev 8.1 pod with its parts. Component sizes and positions come from
// tech/cad/common.py and assembly.py (pod frame: millimetres, Z outward).
import { useRef, useState } from "react";
import { useFrame } from "@react-three/fiber";
import { OrbitControls, RoundedBox } from "@react-three/drei";
import { Group, MathUtils } from "three";
import { CadPart } from "./cad";
import Stage, { useReducedMotion } from "./Stage";

type Vec = [number, number, number];

function Box({ size, at, color, metal = 0, r = 0.4 }: { size: Vec; at: Vec; color: string; metal?: number; r?: number }) {
  return (
    <RoundedBox args={size} radius={Math.min(r, ...size.map((s) => s / 2.2))} smoothness={4} position={at}>
      <meshStandardMaterial color={color} metalness={metal} roughness={metal ? 0.35 : 0.65} />
    </RoundedBox>
  );
}

function Pod({ open }: { open: number }) {
  const parts = useRef<(Group | null)[]>([]);
  const shown = useRef(open);
  const lift = [34, 22, 6, 13, 28, -20]; // lid, ESP, IMU, battery, switch, strap plate
  useFrame((_, dt) => {
    shown.current = MathUtils.damp(shown.current, open, 6, dt);
    parts.current.forEach((g, i) => g && (g.position.z = lift[i] * shown.current));
  });
  const at = (i: number) => (g: Group | null) => { parts.current[i] = g; };
  return (
    <group rotation={[-Math.PI / 2, 0, 0]}>
      <group position={[0, 0, -10]}>
        <CadPart url="/models/rev8.1/body.json" color="#d3ead3" />
        <group ref={at(0)}><CadPart url="/models/rev8.1/lid.json" color="#fbf3e2" /></group>
        <group ref={at(1)}>
          <Box size={[23.5, 18, 1.2]} at={[-5.95, -12.15, 17.4]} color="#2f3138" />
          <Box size={[7.4, 9, 3.2]} at={[-14.5, -12.15, 19.6]} color="#c9ccd1" metal={0.8} r={1.4} />
          <Box size={[7, 7, 1]} at={[-3, -12.15, 18.5]} color="#17181c" />
          <Box size={[2.4, 2.4, 0.9]} at={[-13.9, -7.2, 18.4]} color="#fbebb5" />
        </group>
        <group ref={at(2)}>
          <Box size={[16, 21, 1.6]} at={[-5.95, -11.25, 6.5]} color="#1f497d" />
          <Box size={[4, 4, 1]} at={[-5, -11.25, 7.8]} color="#17181c" />
        </group>
        <group ref={at(3)}>
          <Box size={[35, 20, 5.5]} at={[0, 11.25, 6.2]} color="#b9bcc4" metal={0.55} r={2} />
          <Box size={[12, 20.2, 5.7]} at={[-11.4, 11.25, 6.2]} color="#f8d3c5" r={1.5} />
        </group>
        <group ref={at(4)}>
          <Box size={[6, 12, 6]} at={[15.8, -15.25, 18.6]} color="#c9ccd1" metal={0.7} />
          <Box size={[3, 3, 4]} at={[15.8, -16.5, 23]} color="#a63a1f" />
        </group>
        <group ref={at(5)}><CadPart url="/models/rev8.1/plate.json" color="#f3d9cc" edge="#a63a1f" /></group>
      </group>
    </group>
  );
}

const LEGEND = [
  ["#fbf3e2", "Snap-on lid"], ["#2f3138", "ESP32-C3-Zero"], ["#1f497d", "Motion sensor (MPU6050)"],
  ["#b9bcc4", "350 mAh battery"], ["#a63a1f", "Power switch"], ["#d3ead3", "Pod body"], ["#f3d9cc", "Curved strap plate"],
];

export default function PodViewer() {
  const [open, setOpen] = useState(0);
  const reduced = useReducedMotion();
  return (
    <div className="viewer">
      <Stage camera={[95, 100, 140]} label="3D model of a BraceYourself pod. Use the slider to open it up.">
        <Pod open={open} />
        <OrbitControls enableZoom={false} enablePan={false} autoRotate={!reduced} autoRotateSpeed={1.4} />
      </Stage>
      <label className="slider">
        <span>Closed</span>
        <input type="range" min={0} max={1} step={0.01} value={open}
          onChange={(e) => setOpen(Number(e.target.value))} aria-label="Open up the pod" />
        <span>Opened up</span>
      </label>
      <ul className="legend">
        {LEGEND.map(([color, name]) => <li key={name}><i style={{ background: color }} />{name}</li>)}
      </ul>
      <p className="hint">Drag to spin it. The shell is our real CAD model; the parts inside are simplified blocks.</p>
    </div>
  );
}
