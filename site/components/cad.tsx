"use client";

// CAD models exported by tools/export_models.py from the STEP files: exact surface
// normals for shading, and the real CAD edges as outlines (no triangle wireframe).
import { useMemo } from "react";
import { useLoader } from "@react-three/fiber";
import { BufferGeometry, FileLoader, Float32BufferAttribute } from "three";

type Data = { p: number[]; n: number[]; i: number[]; e: number[] };

export function useCad(url: string) {
  const raw = useLoader(FileLoader, url) as string;
  return useMemo(() => {
    const d: Data = JSON.parse(raw);
    const solid = new BufferGeometry();
    solid.setAttribute("position", new Float32BufferAttribute(d.p, 3));
    solid.setAttribute("normal", new Float32BufferAttribute(d.n, 3));
    solid.setIndex(d.i);
    const edges = new BufferGeometry();
    edges.setAttribute("position", new Float32BufferAttribute(d.e, 3));
    return { solid, edges };
  }, [raw]);
}

export function CadPart({ url, color, edge = "#1f6140", ghost = false }: {
  url: string; color: string; edge?: string; ghost?: boolean;
}) {
  const { solid, edges } = useCad(url);
  return (
    <group>
      {!ghost && (
        <mesh geometry={solid}>
          <meshStandardMaterial color={color} roughness={0.62} metalness={0.02}
            polygonOffset polygonOffsetFactor={1} polygonOffsetUnits={1} />
        </mesh>
      )}
      <lineSegments geometry={edges}>
        <lineBasicMaterial color={edge} transparent opacity={ghost ? 0.32 : 0.55} depthWrite={!ghost} />
      </lineSegments>
    </group>
  );
}
