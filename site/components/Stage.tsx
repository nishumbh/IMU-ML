"use client";

// A Canvas that stops rendering when scrolled away. Without WebGL it draws the same
// scene with the CPU renderer in softRenderer.ts.
import { Component, ReactNode, Suspense, useEffect, useRef, useState } from "react";
import { Canvas } from "@react-three/fiber";
import { SoftRenderer } from "./softRenderer";

let webgl: boolean | undefined;
function hasWebGL() {
  if (webgl === undefined) {
    try {
      const context = document.createElement("canvas").getContext("webgl2");
      webgl = !!context;
      context?.getExtension("WEBGL_lose_context")?.loseContext();
    } catch {
      webgl = false;
    }
  }
  return webgl;
}

class Fallback extends Component<{ children: ReactNode; onError: () => void }, { failed: boolean }> {
  state = { failed: false };
  static getDerivedStateFromError() {
    return { failed: true };
  }
  componentDidCatch() {
    this.props.onError();
  }
  render() {
    return this.state.failed
      ? <p className="stage-note">The 3D model could not load. Reload the page to try again.</p>
      : this.props.children;
  }
}

export function useReducedMotion() {
  const [reduced, setReduced] = useState(false);
  useEffect(() => {
    const query = window.matchMedia("(prefers-reduced-motion: reduce)");
    const update = () => setReduced(query.matches);
    update();
    query.addEventListener("change", update);
    return () => query.removeEventListener("change", update);
  }, []);
  return reduced;
}

export default function Stage({ children, camera, label }: {
  children: ReactNode; camera: [number, number, number]; label: string;
}) {
  const ref = useRef<HTMLDivElement>(null);
  const [visible, setVisible] = useState(true);
  const [soft, setSoft] = useState(() => !hasWebGL());
  const [attempt, setAttempt] = useState(0);
  // if WebGL fails after all, try once more with the CPU renderer
  const failed = () => {
    if (!soft) {
      setSoft(true);
      setAttempt(1);
    }
  };
  useEffect(() => {
    const observer = new IntersectionObserver(([entry]) => setVisible(entry.isIntersecting));
    if (ref.current) observer.observe(ref.current);
    return () => observer.disconnect();
  }, []);
  return (
    <div ref={ref} className="stage" role="img" aria-label={label}>
      <Fallback key={attempt} onError={failed}>
        <Canvas flat frameloop={visible ? "always" : "never"} dpr={[1, 2]}
          gl={soft ? (props) => new SoftRenderer(props.canvas as HTMLCanvasElement) : undefined}
          camera={{ position: camera, fov: 32 }}>
          <hemisphereLight args={["#fffdf8", "#cdbfa3", 2.1]} />
          <directionalLight position={[60, 120, 90]} intensity={1.3} />
          <directionalLight position={[-90, 30, -60]} intensity={0.5} color="#cfe1f6" />
          <Suspense fallback={null}>{children}</Suspense>
        </Canvas>
      </Fallback>
    </div>
  );
}
