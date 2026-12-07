# Video script with subtitle timings

Generated from `src/script.ts` by `npm run script`. Edit that file, not this one.

Total length: 3:37.9 (217.9 s, 30 fps). Times are from the start of the video.

## 1. Hook (0:00.0–0:19.4, 19.4 s)

| # | In | Out | Dur | Line |
|---|---|---|---|---|
| 1 | 0:00.6 | 0:05.0 | 4.4 s | After knee surgery, most rehab happens at home, with nobody watching. |
| 2 | 0:05.4 | 0:08.8 | 3.4 s | Patients can't tell if a squat or a leg extension is done right, |
| 3 | 0:09.0 | 0:12.1 | 3.1 s | and physios only see a snapshot at each visit. |
| 4 | 0:12.5 | 0:16.3 | 3.7 s | We set out to build a small wearable that records every session |
| 5 | 0:16.7 | 0:18.6 | 1.9 s | and shows the patient their progress. |

## 2. The idea (0:19.4–0:38.7, 19.3 s)

| # | In | Out | Dur | Line |
|---|---|---|---|---|
| 6 | 0:20.0 | 0:21.7 | 1.8 s | The system has three parts. |
| 7 | 0:22.1 | 0:25.2 | 3.1 s | Two small pods strap above and below the knee, |
| 8 | 0:25.4 | 0:27.3 | 1.9 s | one on the thigh and one on the shin. |
| 9 | 0:27.7 | 0:30.6 | 2.8 s | They measure movement, store it on a memory card, |
| 10 | 0:30.8 | 0:33.8 | 3.0 s | and a website turns it into a recovery journey. |
| 11 | 0:34.2 | 0:37.8 | 3.7 s | No cable crosses the knee: the pods talk wirelessly. |

## 3. Hardware (0:38.7–1:06.3, 27.6 s)

| # | In | Out | Dur | Line |
|---|---|---|---|---|
| 12 | 0:39.3 | 0:43.6 | 4.4 s | Each pod has an ESP32-C3 microcontroller, |
| 13 | 0:43.8 | 0:49.5 | 5.7 s | an MPU6050 motion sensor that measures acceleration and rotation, |
| 14 | 0:49.7 | 0:51.9 | 2.2 s | and a swappable rechargeable battery. |
| 15 | 0:52.3 | 0:57.0 | 4.7 s | The thigh pod also has a microSD card and a button to pick the exercise. |
| 16 | 0:57.4 | 1:01.6 | 4.2 s | The shin pod sends its readings to the thigh pod 50 times a second |
| 17 | 1:02.0 | 1:05.4 | 3.4 s | over ESP-NOW, a low-power Wi-Fi link. |

## 4. The enclosure (1:06.3–1:42.7, 36.5 s)

| # | In | Out | Dur | Line |
|---|---|---|---|---|
| 18 | 1:06.9 | 1:10.6 | 3.8 s | The case was designed in code, so every size is a parameter. |
| 19 | 1:11.0 | 1:13.3 | 2.3 s | It went through three revisions: |
| 20 | 1:13.5 | 1:16.2 | 2.7 s | from 88 mm with an onboard charger, |
| 21 | 1:16.4 | 1:21.3 | 4.8 s | to 62 mm once we switched to swappable batteries and a smaller board. |
| 22 | 1:21.7 | 1:24.5 | 2.8 s | There are no screws: the lid snaps on, |
| 23 | 1:24.7 | 1:28.4 | 3.7 s | and the battery slides out of the side through its own snap-in door, |
| 24 | 1:28.5 | 1:31.1 | 2.5 s | so you can swap it without opening the pod. |
| 25 | 1:31.5 | 1:33.7 | 2.2 s | For comfort, every edge is rounded, |
| 26 | 1:33.9 | 1:37.4 | 3.6 s | and a soft TPU saddle sits between the pod and the leg: |
| 27 | 1:37.6 | 1:41.9 | 4.3 s | flat on top, curved underneath, so it doesn't rock or dig in. |

## 5. Measuring the knee angle (1:42.7–2:05.9, 23.2 s)

| # | In | Out | Dur | Line |
|---|---|---|---|---|
| 28 | 1:43.3 | 1:47.1 | 3.8 s | The knee angle is the difference between the thigh angle and the shin angle. |
| 29 | 1:47.5 | 1:51.5 | 4.0 s | Each sensor's tilt comes from gravity, which is steady but noisy, |
| 30 | 1:51.7 | 1:55.3 | 3.6 s | blended with the gyroscope, which is smooth but drifts. |
| 31 | 1:55.7 | 1:57.6 | 1.9 s | This is a complementary filter. |
| 32 | 1:58.0 | 2:01.2 | 3.2 s | We tested it on simulated motion with known angles, |
| 33 | 2:01.4 | 2:05.1 | 3.7 s | and it recovers the angle to within about 1.5 degrees. |

## 6. Machine learning on the chip (2:05.9–2:52.6, 46.7 s)

| # | In | Out | Dur | Line |
|---|---|---|---|---|
| 34 | 2:06.5 | 2:09.9 | 3.4 s | We also trained models to judge exercise form: |
| 35 | 2:10.1 | 2:13.2 | 3.1 s | correct, or one of two common mistakes, |
| 36 | 2:13.3 | 2:17.4 | 4.1 s | using KneE-PAD, a public dataset from 31 patients. |
| 37 | 2:17.8 | 2:20.8 | 3.0 s | We tested on people the model had never seen. |
| 38 | 2:21.2 | 2:24.0 | 2.8 s | The best model small enough for the chip |
| 39 | 2:24.4 | 2:28.4 | 4.0 s | is a 32-tree random forest, just 58 KB. |
| 40 | 2:28.8 | 2:32.0 | 3.2 s | It scores about 65% on leg extensions, |
| 41 | 2:32.2 | 2:35.4 | 3.3 s | and it passes about a quarter of wrong movements as correct. |
| 42 | 2:35.8 | 2:39.4 | 3.6 s | That's not good enough for patients, and we want to be honest about it. |
| 43 | 2:39.8 | 2:43.0 | 3.2 s | On the real board, the model matched the computer's predictions |
| 44 | 2:43.4 | 2:47.7 | 4.3 s | on 60 out of 60 test cases, in about one millisecond each, |
| 45 | 2:47.8 | 2:50.3 | 2.5 s | so running it on the chip is not the problem. |
| 46 | 2:50.7 | 2:51.8 | 1.1 s | Better data is. |

## 7. Privacy and the website (2:52.6–3:15.9, 23.3 s)

| # | In | Out | Dur | Line |
|---|---|---|---|---|
| 47 | 2:53.2 | 2:54.4 | 1.2 s | Health data is sensitive, |
| 48 | 2:54.6 | 2:58.7 | 4.1 s | so every session is encrypted on the memory card with AES-256. |
| 49 | 2:59.0 | 3:01.4 | 2.4 s | The website runs entirely in the browser: |
| 50 | 3:01.6 | 3:04.1 | 2.4 s | you load the files, type your passphrase, |
| 51 | 3:04.2 | 3:07.3 | 3.1 s | and it decrypts and analyses them on your own computer. |
| 52 | 3:07.7 | 3:08.7 | 1.0 s | Nothing is uploaded. |
| 53 | 3:09.1 | 3:12.7 | 3.6 s | It shows sessions per week, streaks, active minutes, |
| 54 | 3:12.9 | 3:15.0 | 2.2 s | and the knee's range of motion over time. |

## 8. What's next (3:15.9–3:37.9, 22.0 s)

| # | In | Out | Dur | Line |
|---|---|---|---|---|
| 55 | 3:16.5 | 3:19.8 | 3.4 s | Next, we want to record labelled sessions with our own straps, |
| 56 | 3:20.0 | 3:24.5 | 4.5 s | with ethics approval, and check the angle against a reference measurement. |
| 57 | 3:24.9 | 3:27.7 | 2.8 s | We also want to run the full pipeline on the board. |
| 58 | 3:28.1 | 3:31.7 | 3.6 s | This is a research prototype, not a medical device, |
| 59 | 3:31.8 | 3:35.6 | 3.8 s | but it shows that a cheap, private, comfortable rehab tracker |
| 60 | 3:36.0 | 3:37.1 | 1.1 s | is within reach. |
