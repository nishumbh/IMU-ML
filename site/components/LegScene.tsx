"use client";

// Two pods on a leg that bends, with the angle read out the way the app shows it.
import { useRef, useState } from "react";
import { useFrame } from "@react-three/fiber";
import { OrbitControls } from "@react-three/drei";
import { Group } from "three";
import { CadPart } from "./cad";
import Stage, { useReducedMotion } from "./Stage";

function Limb({ length, top, bottom, color }: { length: number; top: number; bottom: number; color: string }) {
  return (
    <group>
      <mesh position={[0, -length / 2, 0]}>
        <cylinderGeometry args={[top, bottom, length, 64, 1, true]} />
        <meshStandardMaterial color={color} roughness={0.85} />
      </mesh>
      {[[0, top], [-length, bottom]].map(([y, r]) => (
        <mesh key={y} position={[0, y, 0]}>
          <sphereGeometry args={[r, 48, 32]} />
          <meshStandardMaterial color={color} roughness={0.85} />
        </mesh>
      ))}
    </group>
  );
}

function WornPod({ y, radius }: { y: number; radius: number }) {
  return (
    <group position={[0, y, 0]}>
      {/* the elastic strap */}
      <mesh>
        <cylinderGeometry args={[radius + 0.025, radius + 0.025, 0.62, 64, 1, true]} />
        <meshStandardMaterial color="#1f6140" roughness={0.9} side={2} />
      </mesh>
      {/* pod Z points out of the leg, pod X runs along the strap */}
      <group position={[radius + 0.02, 0, 0]} rotation={[0, Math.PI / 2, 0]} scale={0.019}>
        <CadPart url="/models/rev8.1/body.json" color="#d3ead3" />
        <CadPart url="/models/rev8.1/lid.json" color="#fbf3e2" />
      </group>
    </group>
  );
}

function Leg({ manual, auto, onAngle }: { manual: number; auto: boolean; onAngle: (deg: number) => void }) {
  const thigh = useRef<Group>(null);
  const shank = useRef<Group>(null);
  const last = useRef(-1);
  useFrame(({ clock }) => {
    const deg = auto ? 47 - 47 * Math.cos(clock.elapsedTime * 1.2) : manual;
    // like a squat: the hips go back, the knee comes forward
    const rad = deg * (Math.PI / 180);
    if (thigh.current) thigh.current.rotation.z = rad * 0.6;
    if (shank.current) shank.current.rotation.z = -rad * 0.4;
    const whole = Math.round(deg);
    if (whole !== last.current) {
      last.current = whole;
      onAngle(whole);
    }
  });
  return (
    <group position={[0.5, 0, 0]}>
      <group ref={thigh}>
        <group position={[0, 3.1, 0]}>
          <Limb length={3.1} top={0.72} bottom={0.46} color="#f2c9b6" />
          <WornPod y={-1.7} radius={0.6} />
        </group>
      </group>
      <group ref={shank}>
        <Limb length={3} top={0.44} bottom={0.24} color="#f2c9b6" />
        <WornPod y={-1.15} radius={0.37} />
        <mesh position={[0.28, -3.08, 0]} scale={[1.9, 0.7, 1]}>
          <sphereGeometry args={[0.27, 32, 24]} />
          <meshStandardMaterial color="#f2c9b6" roughness={0.85} />
        </mesh>
      </group>
    </group>
  );
}

export default function LegScene() {
  const [manual, setManual] = useState<number | null>(null);
  const [angle, setAngle] = useState(0);
  const reduced = useReducedMotion();
  const inRange = angle >= 70 && angle <= 90;
  return (
    <div className="viewer">
      <div className="leg-wrap">
        <Stage camera={[2.2, 0.8, 13]} label="A leg with one pod on the thigh and one on the shin, bending at the knee.">
          <Leg manual={manual ?? 35} auto={manual === null && !reduced} onAngle={setAngle} />
          <OrbitControls enableZoom={false} enablePan={false} minPolarAngle={1} maxPolarAngle={2} />
        </Stage>
        <div className="readout" aria-live="off">
          <strong>{angle}°</strong>
          <span>knee bend</span>
          <em className={inRange ? "chip good" : "chip"}>{inRange ? "✓ In range" : "Aim 70–90°"}</em>
        </div>
      </div>
      <label className="slider">
        <span>Straight</span>
        <input type="range" min={0} max={120} value={manual ?? angle}
          onChange={(e) => setManual(Number(e.target.value))} aria-label="Bend the knee" />
        <span>Bent</span>
      </label>
      <p className="hint">A drawing of the idea, not a live recording. Drag the slider to bend the knee yourself.</p>
    </div>
  );
}
