// Single source of truth for scene timing and subtitles.
// Narration is verbatim from docs/VIDEO_DRAFT.md, split by hand into short cues.
// Timing comes from the cut voice-over (src/timing.ts, made by scripts/cut_voiceover.py).
// Without it, each cue gets screen time in proportion to its length (start/len below).
// Run `npm run script` to regenerate SCRIPT.md and subtitles.srt from this file.

import { VOICEOVER_TIMING } from "./timing.ts";

export type SceneScript = { num: number; title: string; start: number; len: number; cues: string[] };

const SCRIPT_TEXT: SceneScript[] = [
  {
    num: 1, title: "Hook", start: 0, len: 16,
    cues: [
      "After knee surgery, most rehab happens at home, with nobody watching.",
      "Patients can't tell if a squat or a leg extension is done right,",
      "and physios only see a snapshot at each visit.",
      "We set out to build a small wearable that records every session",
      "and shows the patient their progress.",
    ],
  },
  {
    num: 2, title: "The idea", start: 16, len: 15,
    cues: [
      "The system has three parts.",
      "Two small pods strap above and below the knee,",
      "one on the thigh and one on the shin.",
      "They measure movement, store it on a memory card,",
      "and a website turns it into a recovery journey.",
      "No cable crosses the knee: the pods talk wirelessly.",
    ],
  },
  {
    num: 3, title: "Hardware", start: 31, len: 19,
    cues: [
      "Each pod has an ESP32-C3 microcontroller,",
      "an MPU6050 motion sensor that measures acceleration and rotation,",
      "and a swappable rechargeable battery.",
      "The thigh pod also has a microSD card and a button to pick the exercise.",
      "The shin pod sends its readings to the thigh pod 50 times a second",
      "over ESP-NOW, a low-power Wi-Fi link.",
    ],
  },
  {
    num: 4, title: "The enclosure", start: 50, len: 31,
    cues: [
      "The case was designed in code, so every size is a parameter.",
      "It went through three revisions:",
      "from 88 mm with an onboard charger,",
      "to 62 mm once we switched to swappable batteries and a smaller board.",
      "There are no screws: the lid snaps on,",
      "and the battery slides out of the side through its own snap-in door,",
      "so you can swap it without opening the pod.",
      "For comfort, every edge is rounded,",
      "and a soft TPU saddle sits between the pod and the leg:",
      "flat on top, curved underneath, so it doesn't rock or dig in.",
    ],
  },
  {
    num: 5, title: "Measuring the knee angle", start: 81, len: 20,
    cues: [
      "The knee angle is the difference between the thigh angle and the shin angle.",
      "Each sensor's tilt comes from gravity, which is steady but noisy,",
      "blended with the gyroscope, which is smooth but drifts.",
      "This is a complementary filter.",
      "We tested it on simulated motion with known angles,",
      "and it recovers the angle to within about 1.5 degrees.",
    ],
  },
  {
    num: 6, title: "Machine learning on the chip", start: 101, len: 36,
    cues: [
      "We also trained models to judge exercise form:",
      "correct, or one of two common mistakes,",
      "using KneE-PAD, a public dataset from 31 patients.",
      "We tested on people the model had never seen.",
      "The best model small enough for the chip",
      "is a 32-tree random forest, just 58 KB.",
      "It scores about 65% on leg extensions,",
      "and it passes about a quarter of wrong movements as correct.",
      "That's not good enough for patients, and we want to be honest about it.",
      "On the real board, the model matched the computer's predictions",
      "on 60 out of 60 test cases, in about one millisecond each,",
      "so running it on the chip is not the problem.",
      "Better data is.",
    ],
  },
  {
    num: 7, title: "Privacy and the website", start: 137, len: 21,
    cues: [
      "Health data is sensitive,",
      "so every session is encrypted on the memory card with AES-256.",
      "The website runs entirely in the browser:",
      "you load the files, type your passphrase,",
      "and it decrypts and analyses them on your own computer.",
      "Nothing is uploaded.",
      "It shows sessions per week, streaks, active minutes,",
      "and the knee's range of motion over time.",
    ],
  },
  {
    num: 8, title: "What's next", start: 158, len: 20,
    cues: [
      "Next, we want to record labelled sessions with our own straps,",
      "with ethics approval, and check the angle against a reference measurement.",
      "We also want to run the full pipeline on the board.",
      "This is a research prototype, not a medical device,",
      "but it shows that a cheap, private, comfortable rehab tracker",
      "is within reach.",
    ],
  },
];

/** Scenes with start/len taken from the voice-over. */
export const SCRIPT: SceneScript[] = SCRIPT_TEXT.map((s, i) => {
  const v = VOICEOVER_TIMING[i];
  if (v.cues.length !== s.cues.length || v.cues.some((c, j) => c.text !== s.cues[j])) {
    throw new Error(`Scene ${s.num}: cues differ from src/timing.ts. Re-run scripts/cut_voiceover.py.`);
  }
  return { ...s, start: v.start, len: v.len };
});

export const TOTAL_SECONDS = SCRIPT[SCRIPT.length - 1].start + SCRIPT[SCRIPT.length - 1].len;

const LEAD = 0.3; // seconds of silence at the start and end of each scene (covers the fade)
const MIN_CUE = 1.2; // shortest time a cue may stay up

/** Cue start/end times in seconds, relative to the scene start: when each line is spoken. */
export const cueTimes = (s: SceneScript): { text: string; from: number; to: number }[] =>
  VOICEOVER_TIMING[s.num - 1].cues.map((c) => ({ text: c.text, from: c.from, to: c.to }));

/** Fallback timing by text length, for use without a voice-over. */
export const cueTimesByLength = (s: SceneScript): { text: string; from: number; to: number }[] => {
  const usable = s.len - 2 * LEAD;
  const weights = s.cues.map((c) => Math.max(c.length, MIN_CUE * 18));
  const total = weights.reduce((a, b) => a + b, 0);
  let t = LEAD;
  return s.cues.map((text, i) => {
    const d = (weights[i] / total) * usable;
    const cue = { text, from: t, to: t + d };
    t += d;
    return cue;
  });
};
