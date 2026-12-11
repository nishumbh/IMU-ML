"use client";

import { useState } from "react";
import { OrbitControls } from "@react-three/drei";
import { CadPart } from "./cad";
import Stage, { useReducedMotion } from "./Stage";
import { REVISIONS } from "@/lib/revisions";

function Outline({ id, color, lift }: { id: string; color: string; lift: number }) {
  return (
    <group>
      <CadPart url={`/models/${id}/body.json`} color="#000" edge={color} ghost />
      <group position={[0, 0, lift]}><CadPart url={`/models/${id}/lid.json`} color="#000" edge={color} ghost /></group>
    </group>
  );
}

export default function RevisionViewer() {
  const [index, setIndex] = useState(REVISIONS.length - 1);
  const [ghost, setGhost] = useState(true);
  const [open, setOpen] = useState(false);
  const [firstOn, setFirstOn] = useState(true);
  const reduced = useReducedMotion();
  const rev = REVISIONS[index];
  const before = REVISIONS[index - 1];
  const first = REVISIONS[0];
  const latest = index === REVISIONS.length - 1; // the newest is also compared with where we began
  const showFirst = latest && firstOn;
  const lift = open ? 20 : 0;
  return (
    <div className="viewer card">
      <div className="tabs" role="group" aria-label="Choose a revision">
        {REVISIONS.map((r, i) => (
          <button key={r.id} className={i === index ? "tab on" : "tab"} aria-pressed={i === index}
            onClick={() => setIndex(i)}>{r.name}</button>
        ))}
      </div>
      <Stage camera={[100, 105, 135]} label={`3D model of the pod, ${rev.name}: ${rev.size} millimetres.`}>
        <group rotation={[-Math.PI / 2, 0, 0]}>
          <group position={[0, 0, -12]}>
            <CadPart url={`/models/${rev.id}/body.json`} color="#d3ead3" />
            <group position={[0, 0, lift]}><CadPart url={`/models/${rev.id}/lid.json`} color="#fbf3e2" /></group>
            {ghost && before && <Outline id={before.id} color="#a63a1f" lift={lift} />}
            {showFirst && <Outline id={first.id} color="#1f497d" lift={lift} />}
          </group>
        </group>
        <OrbitControls enableZoom={false} enablePan={false} autoRotate={!reduced} autoRotateSpeed={1.2} />
      </Stage>
      <div className="viewer-bar">
        <p><strong>{rev.name}</strong> · {rev.size} mm</p>
        <label><input type="checkbox" checked={open} onChange={(e) => setOpen(e.target.checked)} /> Lift the lid</label>
        <label className={before ? "" : "off"}>
          <input type="checkbox" checked={ghost && !!before} disabled={!before} onChange={(e) => setGhost(e.target.checked)} />
          {" "}<span className="key" style={{ background: "#a63a1f" }} />Outline of the one before {before ? `(${before.name})` : ""}
        </label>
        {latest && (
          <label>
            <input type="checkbox" checked={firstOn} onChange={(e) => setFirstOn(e.target.checked)} />
            {" "}<span className="key" style={{ background: "#1f497d" }} />Outline of the first pod ({first.name})
          </label>
        )}
      </div>
    </div>
  );
}
