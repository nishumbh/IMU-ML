# Video draft: a wireless knee-rehab tracker

Target length: 4–5 minutes. Each scene has narration (what you say) and visuals (what to show).
Numbers are from the project's own results; keep them as they are, including the limits.

---

## 1. Hook (0:00–0:20)

**Narration:** After knee surgery, most rehab happens at home, with nobody watching. Patients
can't tell if a squat or a leg extension is done right, and physios only see a snapshot at each
visit. We set out to build a small wearable that records every session and shows the patient
their progress.

**Visuals:** Someone doing a seated leg extension at home. Cut to the two pods on the leg.

## 2. The idea (0:20–0:50)

**Narration:** The system has three parts. Two small pods strap above and below the knee, one
on the thigh and one on the shin. They measure movement, store it on a memory card, and a
website turns it into a recovery journey. No cable crosses the knee: the pods talk wirelessly.

**Visuals:** Simple diagram: thigh pod ↔ (wireless) ↔ shank pod → microSD → laptop → website.

## 3. Hardware (0:50–1:30)

**Narration:** Each pod has an ESP32-C3 microcontroller, an MPU6050 motion sensor that measures
acceleration and rotation, and a swappable rechargeable battery. The thigh pod also has a
microSD card and a button to pick the exercise. The shin pod sends its readings to the thigh
pod 50 times a second over ESP-NOW, a low-power Wi-Fi link.

**Visuals:** Parts laid out on a table. The wiring diagram from `docs/HARDWARE.md`.
Close-up of soldering to the board's edge pads.

## 4. The enclosure (1:30–2:15)

**Narration:** The case was designed in code, so every size is a parameter. It went through
three revisions: from 88 mm with an onboard charger, to 62 mm once we switched to swappable
batteries and a smaller board. There are no screws: the lid snaps on, and the battery slides
out of the side through its own snap-in door, so you can swap it without opening the pod.
For comfort, every edge is rounded, and a soft TPU saddle sits between the pod and the leg:
flat on top, curved underneath, so it doesn't rock or dig in.

**Visuals:** Turntable of the CAD model (`tech/cad/out/`). Revision sizes side by side.
Hands snapping the lid on, sliding the battery out. The saddle on the leg.

## 5. Measuring the knee angle (2:15–2:50)

**Narration:** The knee angle is the difference between the thigh angle and the shin angle.
Each sensor's tilt comes from gravity, which is steady but noisy, blended with the gyroscope,
which is smooth but drifts. This is a complementary filter. We tested it on simulated motion
with known angles, and it recovers the angle to within about 1.5 degrees.

**Visuals:** Animation of two segments bending. Plot of true vs estimated angle.

## 6. Machine learning on the chip (2:50–3:40)

**Narration:** We also trained models to judge exercise form: correct, or one of two common
mistakes, using KneE-PAD, a public dataset from 31 patients. We tested on people the model
had never seen. The best model small enough for the chip is a 32-tree random forest, just
58 KB. It scores about 65% on leg extensions, and it passes about a quarter of wrong
movements as correct. That's not good enough for patients, and we want to be honest about it.
On the real board, the model matched the computer's predictions on 60 out of 60 test cases,
in about one millisecond each, so running it on the chip is not the problem. Better data is.

**Visuals:** Results table. Terminal output of the on-device test: `60/60`, `~0.8–1.1 ms`.

## 7. Privacy and the website (3:40–4:20)

**Narration:** Health data is sensitive, so every session is encrypted on the memory card
with AES-256. The website runs entirely in the browser: you load the files, type your
passphrase, and it decrypts and analyses them on your own computer. Nothing is uploaded.
It shows sessions per week, streaks, active minutes, and the knee's range of motion over time.

**Visuals:** Screen recording: import files, enter passphrase, dashboard charts, session detail.

## 8. What's next (4:20–4:50)

**Narration:** Next, we want to record labelled sessions with our own straps, with ethics
approval, and check the angle against a reference measurement. We also want to run the full
pipeline on the board. This is a research prototype, not a medical device, but it shows that
a cheap, private, comfortable rehab tracker is within reach.

**Visuals:** Roadmap slide (from `docs/SPRINT_PLAN.md`). End on the pods on a leg.

---

## Shot list

- [ ] Leg extension and squat at home (B-roll)
- [ ] Parts flat lay; soldering close-up
- [ ] CAD turntable render; revisions side by side
- [ ] Snapping the lid; swapping the battery
- [ ] Pods and saddles worn on a leg
- [ ] Angle-filter plot; ML results table
- [ ] On-device test terminal output
- [ ] Website screen recording

## Claims to keep accurate

- Angle accuracy (about 1.5°) is on simulated motion only, not on real legs.
- Form accuracy (65%) is on KneE-PAD leg extensions, not on our own sensors.
- Say "research prototype", never "medical device".
