// Writes SCRIPT.md (timed narration script) and subtitles.srt from src/script.ts.
import { writeFileSync } from "node:fs";
import { cueTimes, SCRIPT, TOTAL_SECONDS } from "../src/script.ts";

const mmss = (s: number) => `${Math.floor(s / 60)}:${(s % 60).toFixed(1).padStart(4, "0")}`;
const srtTime = (s: number) => {
  const ms = Math.round(s * 1000);
  const p = (n: number, w = 2) => String(n).padStart(w, "0");
  return `${p(Math.floor(ms / 3600000))}:${p(Math.floor(ms / 60000) % 60)}:${p(Math.floor(ms / 1000) % 60)},${p(ms % 1000, 3)}`;
};

let md = `# Video script with subtitle timings\n\nGenerated from \`src/script.ts\` by \`npm run script\`. Edit that file, not this one.\n\n`;
md += `Total length: ${mmss(TOTAL_SECONDS)} (${TOTAL_SECONDS.toFixed(1)} s, 30 fps). Times are from the start of the video.\n`;
let srt = "";
let n = 1;
for (const s of SCRIPT) {
  md += `\n## ${s.num}. ${s.title} (${mmss(s.start)}–${mmss(s.start + s.len)}, ${s.len.toFixed(1)} s)\n\n| # | In | Out | Dur | Line |\n|---|---|---|---|---|\n`;
  for (const c of cueTimes(s)) {
    const a = s.start + c.from, b = s.start + c.to;
    md += `| ${n} | ${mmss(a)} | ${mmss(b)} | ${(b - a).toFixed(1)} s | ${c.text} |\n`;
    srt += `${n}\n${srtTime(a)} --> ${srtTime(b)}\n${c.text}\n\n`;
    n++;
  }
}
writeFileSync("SCRIPT.md", md);
writeFileSync("subtitles.srt", srt);
console.log(`Wrote SCRIPT.md and subtitles.srt (${n - 1} cues, ${mmss(TOTAL_SECONDS)})`);
