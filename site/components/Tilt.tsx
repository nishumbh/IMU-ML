"use client";

import { PointerEvent, ReactNode } from "react";

// A card that leans towards the pointer.
export default function Tilt({ className = "", children }: { className?: string; children: ReactNode }) {
  const move = (e: PointerEvent<HTMLDivElement>) => {
    if (e.pointerType !== "mouse" || window.matchMedia("(prefers-reduced-motion: reduce)").matches) return;
    const box = e.currentTarget.getBoundingClientRect();
    const x = (e.clientX - box.left) / box.width - 0.5;
    const y = (e.clientY - box.top) / box.height - 0.5;
    e.currentTarget.style.transform = `perspective(700px) rotateX(${-y * 8}deg) rotateY(${x * 10}deg) translateY(-3px)`;
  };
  return (
    <div className={`card tilt ${className}`} onPointerMove={move} onPointerLeave={(e) => { e.currentTarget.style.transform = ""; }}>
      {children}
    </div>
  );
}
