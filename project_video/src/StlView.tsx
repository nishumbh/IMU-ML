import React, { useEffect, useRef, useState } from "react";
import { continueRender, delayRender, staticFile } from "remotion";

export type Part = { file: string; color: string; offset?: [number, number, number] };
type Mesh = Float32Array; // 9 floats per triangle

const cache = new Map<string, Promise<Mesh>>();
const load = (file: string) => {
  if (!cache.has(file)) {
    cache.set(
      file,
      fetch(staticFile(`cad/${file}.stl`))
        .then((r) => r.arrayBuffer())
        .then((buf) => {
          const dv = new DataView(buf);
          const n = dv.getUint32(80, true);
          const out = new Float32Array(n * 9);
          for (let i = 0; i < n; i++)
            for (let k = 0; k < 9; k++) out[i * 9 + k] = dv.getFloat32(84 + i * 50 + 12 + k * 4, true);
          return out;
        }),
    );
  }
  return cache.get(file)!;
};

const hex = (c: string) => [1, 3, 5].map((i) => parseInt(c.slice(i, i + 2), 16));

/** Flat-shaded software render of STL parts. yaw/pitch in degrees. */
export const StlView: React.FC<{
  parts: Part[];
  yaw: number;
  pitch?: number;
  width: number;
  height: number;
  scale?: number;
}> = ({ parts, yaw, pitch = 30, width, height, scale = 6 }) => {
  const ref = useRef<HTMLCanvasElement>(null);
  const [meshes, setMeshes] = useState<Mesh[] | null>(null);
  const [handle] = useState(() => delayRender("Loading STL"));

  useEffect(() => {
    Promise.all(parts.map((p) => load(p.file))).then((m) => {
      setMeshes(m);
      continueRender(handle);
    });
    // eslint-disable-next-line react-hooks/exhaustive-deps
  }, []);

  useEffect(() => {
    const ctx = ref.current?.getContext("2d");
    if (!ctx || !meshes) return;
    ctx.clearRect(0, 0, width, height);
    const cy = Math.cos((yaw * Math.PI) / 180), sy = Math.sin((yaw * Math.PI) / 180);
    const cp = Math.cos((pitch * Math.PI) / 180), sp = Math.sin((pitch * Math.PI) / 180);
    const light = [0.4, -0.5, 0.77];
    const tris: { z: number; pts: number[]; fill: string }[] = [];
    meshes.forEach((m, pi) => {
      const [ox, oy, oz] = parts[pi].offset ?? [0, 0, 0];
      const rgb = hex(parts[pi].color);
      for (let i = 0; i < m.length; i += 9) {
        const v: number[][] = [];
        for (let k = 0; k < 3; k++) {
          const x = m[i + k * 3] + ox, y = m[i + k * 3 + 1] + oy, z = m[i + k * 3 + 2] + oz;
          // rotate around Z (yaw), then tilt around X (pitch); CAD Z is up
          const x1 = x * cy - y * sy, y1 = x * sy + y * cy;
          const y2 = y1 * cp - z * sp, z2 = y1 * sp + z * cp;
          v.push([x1, y2, z2]);
        }
        // screen coords: x right, z up -> y down; y2 is depth (larger = farther)
        const ax = v[1][0] - v[0][0], ay = v[1][2] - v[0][2], az = v[1][1] - v[0][1];
        const bx = v[2][0] - v[0][0], by = v[2][2] - v[0][2], bz = v[2][1] - v[0][1];
        let nx = ay * bz - az * by, ny = az * bx - ax * bz, nz = ax * by - ay * bx;
        const len = Math.hypot(nx, ny, nz) || 1;
        nx /= len; ny /= len; nz /= len;
        if (nz > 0) continue; // back-face (facing away from camera)
        const shade = 0.5 + 0.5 * Math.abs(nx * light[0] + ny * light[1] - nz * light[2]);
        tris.push({
          z: (v[0][1] + v[1][1] + v[2][1]) / 3,
          pts: v.flatMap((p) => [width / 2 + p[0] * scale, height / 2 - p[2] * scale]),
          fill: `rgb(${rgb.map((c) => Math.round(c * shade)).join(",")})`,
        });
      }
    });
    tris.sort((a, b) => b.z - a.z);
    for (const t of tris) {
      ctx.beginPath();
      ctx.moveTo(t.pts[0], t.pts[1]);
      ctx.lineTo(t.pts[2], t.pts[3]);
      ctx.lineTo(t.pts[4], t.pts[5]);
      ctx.closePath();
      ctx.fillStyle = t.fill;
      ctx.strokeStyle = t.fill;
      ctx.lineWidth = 0.6;
      ctx.fill();
      ctx.stroke();
    }
  });

  return <canvas ref={ref} width={width} height={height} />;
};
