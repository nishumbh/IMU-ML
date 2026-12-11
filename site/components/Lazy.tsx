"use client";

// three.js only runs in the browser.
import dynamic from "next/dynamic";

const loading = () => <div className="stage stage-note">Loading the 3D model…</div>;

export const PodViewer = dynamic(() => import("./PodViewer"), { ssr: false, loading });
export const LegScene = dynamic(() => import("./LegScene"), { ssr: false, loading });
export const RevisionViewer = dynamic(() => import("./RevisionViewer"), { ssr: false, loading });
