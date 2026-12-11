# Brace Yourself app: patient-friendly redesign plan

Status: plan, not started. Scope: the Android app in `android/` (Kotlin, Jetpack Compose,
Material 3). Light theme only for now. The pod firmware and the BLE protocol do not change.

## 1. Why

Today the app is a working engineering tool: five tabs (Pods, Live, Sync, Sessions,
Setup) full of MAC addresses, sequence numbers, "rows", "segments", raw IMU counts and
"provisioned yes/no". That suits us. It does not suit the person it is for: a patient
recovering from a knee injury (for example after ACL repair), aged 18 to 50, doing
prescribed exercises alone at home between physio visits. Their main worry, from our
interviews, is "am I doing this right, and will I hurt it again?"

The redesign keeps every feature but puts the patient's questions first:

1. Are my pods ready?
2. What do I do today?
3. Am I in the right range right now?
4. Am I getting better?
5. How do I show my physio?

Everything technical moves behind a "Device" screen and a "details for your physio or
technician" switch.

## 2. Brand (from the Milestone 3 moodboard, slide 4)

**Name:** Brace Yourself (one word "BraceYourself" in the logo and on the poster; two
words in running text and as the Android app label).

**Mood words every screen must pass:** Calm · Capable · Cared-for.

**We avoid:** the clinical blue-and-white hospital look, sporty "athlete-only" imagery,
and medical claims or fear-based copy. The app never promises recovery or a cure: it is
an aid, not a medical device.

### Colours

| Name | Hex | Use in the app | Material 3 role |
| --- | --- | --- | --- |
| Cream | `#FBF8F1` | Page background | `background`, `surface` |
| Sand (deck lt2) | `#F3EEE2` | Raised areas, input fields, chart plot area | `surfaceVariant`, `surfaceContainer` |
| Line (deck) | `#D9D1C0` / `#ECE5D6` | Card borders, dividers, chart grid | `outline` / `outlineVariant` |
| Forest | `#1F6140` | Primary buttons, selected tab, the live angle line, links | `primary` (on it: Cream) |
| Mint | `#D3EAD3` | "In range" band on charts, success chips, primary containers | `primaryContainer` (on it: Forest) |
| Sky | `#CFE1F6` | Info chips, the "straight leg" side of charts, secondary containers | `secondaryContainer` (on it: `#1F497D`) |
| Peach | `#F8D3C5` | Warm highlights, streak and celebration cards, illustrations | `tertiaryContainer` (on it: Rust) |
| Butter (deck) | `#FBEBB5` | Gentle notices ("charge your pods soon") | custom `notice` |
| Rust | `#A63A1F` | Warnings and errors, used sparingly (never a big red screen) | `error` (on it: Cream) |
| Ink (deck dk1) | `#3A3A42` | Body text, headings | `onBackground`, `onSurface` |
| Stone (deck accent5) | `#6E6A64` | Secondary text, captions, axis labels | `onSurfaceVariant` |

Rules:
- Big areas are Cream or a pastel. Forest is for one main action per screen and for data.
- Rust only for things the patient must act on. Out-of-range cues use Peach plus an icon
  and words, not red.
- Never use colour alone: every state also has an icon and a word.
- Check contrast before shipping. Forest on Cream and Ink on Cream are well above WCAG AA
  for body text. Stone on Cream is fine for 16 sp captions. Rust on Cream passes AA for
  normal text but check it on Peach. Text never goes directly on Mint/Sky/Peach in Stone.

### Type

**Nunito** ("rounded and friendly, not clinical"). Bundle it in the app (Google Fonts,
SIL Open Font License): `android/app/src/main/res/font/nunito.ttf` (variable weight) or
the static files `nunito_regular.ttf`, `nunito_semibold.ttf`, `nunito_bold.ttf`,
`nunito_extrabold.ttf`. Bundled, not downloadable fonts, so it works offline.

| Style | Size / weight | Use |
| --- | --- | --- |
| Display | 56 sp ExtraBold | The live knee angle number |
| Headline | 28 sp Bold | Screen greeting ("A little stronger, Alex.") |
| Title | 20 sp Bold | Card titles |
| Body | 17 sp Regular | All running text (never below 16 sp) |
| Label | 14 sp SemiBold, letter-spaced caps | Small section eyebrows ("TODAY", "YOUR PODS") |
| Number | Nunito with tabular figures | Stats and chart axes, so numbers do not jump |

### Shape and spacing

- Cards: 24 dp corners, 1 dp `outline` border, no heavy shadows (flat, calm).
- Buttons: full pill shape, at least 56 dp tall, one primary (Forest) per screen.
- Page padding 20 dp; 16 dp between cards; generous white space.
- Icons: rounded Material Symbols, 24 dp, Stone or Forest.

### Background (not techy)

A soft, homely backdrop instead of a flat grey app:
- Cream base, with two or three very large, blurred pastel shapes (Peach top-right,
  Mint bottom-left, a hint of Sky) drawn once in Compose (`PastelBackground()`), at low
  opacity so text stays readable. They sit still (no animation), so nothing distracts.
- A faint line drawing of the cover's knee-angle mark (two straight segments meeting at
  the knee with a small θ arc) as a watermark on Home and on the welcome screens. This is
  "exactly what the kit measures" (slide 5), drawn in the brand pastels.
- Optional later: flat illustrations of a person at home on a sofa or chair, in the style
  of the concept video frames (slide 3) and the deck's prototype screenshot. No photos
  of gyms, no anatomy diagrams, no circuit-board imagery.

## 3. Where the logo goes

You will set the logo up later. Put the files here and the app picks them up; until
then it shows a text wordmark.

| What | File to add | Notes |
| --- | --- | --- |
| In-app logo (Home header, welcome screen, About) | `android/app/src/main/res/drawable/brand_logo.xml` (vector, preferred) or `android/app/src/main/res/drawable-nodpi/brand_logo.png` (about 600 px wide, transparent) | Horizontal lockup: mark + "BraceYourself". Shown about 32 dp tall in the header and 64 dp on the welcome screen. |
| Logo mark only (small places: top-left of each screen) | `android/app/src/main/res/drawable/brand_mark.xml` or `.png` (square, 512 px) | Just the symbol, no text. |
| Launcher icon (phone home screen) | `android/app/src/main/res/drawable/ic_launcher_foreground.xml` (108 x 108 dp canvas, keep the mark inside the centre 66 dp circle) and `android/app/src/main/res/mipmap-anydpi-v26/ic_launcher.xml` + `ic_launcher_round.xml` | Background colour Cream `#FBF8F1`. Also add a one-colour `ic_launcher_monochrome.xml` for Android 13 themed icons. The manifest currently uses a Bluetooth system icon (`AndroidManifest.xml`, `android:icon`); this replaces it. |
| Splash screen (app start) | Same `brand_mark`, via the AndroidX SplashScreen API (`Theme.BraceYourself.Starting`, `windowSplashScreenAnimatedIcon`) | Cream background, mark centred. |
| Play Store icon (later) | 512 x 512 PNG, not in the app | Same mark on Cream. |

In code there will be one `BrandLogo()` composable (`ui/brand/BrandLogo.kt`). It draws
`brand_logo` if the resource exists, otherwise the word "BraceYourself" in Nunito
ExtraBold, Forest. So the logo is a file drop, not a code change.

## 4. New app structure

Four tabs at the bottom, written for patients:

| Tab | Icon | Replaces | What it answers |
| --- | --- | --- | --- |
| **Today** | Home | Pods (top half) | Are my pods ready, what do I do today, how am I doing this week |
| **Exercise** | Play | Live | Am I in range right now |
| **Progress** | Chart | Sessions | Am I getting better |
| **Me** | Person | Pods (details), Sync, Setup | My device, my physio, settings, help |

Flows outside the tabs: first-run Welcome + Setup, the exercise flow (choose → get
ready → exercise → summary), session detail, and "Share with my physio".

Sync goes into the background: after each exercise, and when Today opens, the app quietly
fetches the pods' logs. The patient sees only "Saved to your phone ✓" or "2 sessions
waiting, tap to save". The current Sync screen stays as a developer page.

## 5. Screen by screen

### 5.1 Welcome (first run only)

Three swipeable cards, each with an illustration and one sentence:
1. "Know your knee is on track." (the poster headline)
2. "Two small pods snap onto the brace you already wear."
3. "Live cues while you exercise. Your data stays on your phone."

Then "Let's set up your pods" (primary) and "I've done this before" (text button).
Ask the patient's first name here (optional) for the greeting.

### 5.2 Setup (rewrite of the current 7-step Setup)

Same steps and logic as `SetupViewModel`, new words and visuals, one step per screen with
a progress dots row:

| Today's step | New title | What the patient sees |
| --- | --- | --- |
| INFO | "Turn on your pods" | Picture of both pods with the slide switch. "When the light glows blue, tap Find my pods." The Android passkey dialog is explained in advance: "Your phone will ask for a 6-digit code. It's on the card in your kit." (The kit card carries each pod's passkey; we never ask patients to read a serial log.) |
| PROVISION | "Introduce your pods to each other" | One button, a friendly spinner, then "Done, they'll talk to each other from now on." |
| POWER | "Restart both pods" | Animated picture: switch off, switch on. Big "I've restarted them" button. |
| TIME | (automatic) | Done silently right after the restart; no screen. |
| CAL_THIGH / CAL_SHANK | "A quick still check" | "Lay the thigh pod flat on a table and don't touch it." A 5-second circular countdown in Mint. Success: a check mark and "Thanks, that one's ready." Failure: "It moved a little. Let's try again." |
| DONE | "You're all set" | "Put on your brace and clip the pods on: the one marked T above the knee, S below." Button: "Go to Today". |

### 5.3 Today (home)

```
┌──────────────────────────────────────┐
│ [logo mark]              ● Pods ready│  ← status chip (Mint), tap → Me/Device
│                                      │
│ TODAY · TUESDAY 9 DEC                │
│ A little stronger, Alex.             │  ← headline, rotating kind messages
│ Small steps today. More confidence   │
│ tomorrow.                            │
│ ┌──────────────────────────────────┐ │
│ │ YOUR NEXT EXERCISE   (Mint card) │ │
│ │ Knee bends · 3 × 10              │ │  ← from the plan set with the physio
│ │ Aim: bend to 90°                 │ │
│ │ [ Start exercise  → ]            │ │
│ └──────────────────────────────────┘ │
│ ┌────────────┐ ┌────────────┐        │
│ │ Best bend  │ │ This week  │        │  ← stat cards with tiny sparklines
│ │ 92°  ↑ 8°  │ │ 4 of 5     │        │
│ └────────────┘ └────────────┘        │
│ ┌──────────────────────────────────┐ │
│ │ YOUR WEEK  M T W T F S S         │ │  ← 7 dots/bars: done, partly, rest
│ └──────────────────────────────────┘ │
└──────────────────────────────────────┘
```

Pod status chip states (always icon + words): "Pods ready" (Mint), "Looking for your
pods…" (Sky, spinner), "Turn on the S pod" (Butter), "Charge your pods soon" (Butter),
"Pods need a quick check" (Peach, opens help). Never "link lost (status 8)".

### 5.4 Exercise flow (the main experience)

1. **Choose:** three big illustrated cards: Knee bends (squat), Straightening (extension),
   Walking (gait). Each shows the aim from the physio ("bend to 90°", "get to 0°").
2. **Get ready:** "Stand tall and still for a moment." A 2-second ring fills, then
   "Starting point set". (This is today's "Mark standing zero".)
3. **Live:** see below.
4. **Summary:** "Nice work." Reps, best bend, best straightening, time, a mini chart of the
   whole set, and "How did your knee feel?" with five faces (saved with the session).
   Buttons: "Done" and "Do another set".

**Live screen**

```
┌──────────────────────────────────────┐
│ Knee bends              Set 1 of 3   │
│                                      │
│          ╭───── 0° ─────╮            │
│        ╱   (Mint band:    ╲          │  ← semicircle dial, 0° to 140°
│       │   target 70–90°)   │         │    needle = current angle
│            72°                       │  ← Display 56 sp, Forest
│       "You're in range"  ✓           │  ← cue: Mint chip; Peach "a little more"
│                                      │
│   Reps  ●●●●●●○○○○   6 / 10          │
│                                      │
│ ┌──────────────────────────────────┐ │
│ │ last 10 seconds, line with Mint  │ │  ← live trace with target band
│ │ target band and 0° baseline      │ │
│ └──────────────────────────────────┘ │
│        [ Pause ]   [ Finish ]        │
└──────────────────────────────────────┘
```

- Cues in plain words: "Bend a little more", "You're in range", "Nice and straight",
  "Slowly back up". Optional gentle sound and a short vibration at each completed rep
  (settings switch). No alarms.
- If the shank link drops mid-set: a calm Butter banner "Lost the S pod for a moment,
  keep going, we'll catch up", not an error screen.
- Start/stop recording on the thigh happens automatically with the set (today's Start
  and Stop buttons disappear from the patient view).

### 5.5 Progress

- **Range of motion over time:** line chart, one point per day: best bend (Forest) and
  best straightening (Sky), with the physio's goal as a dashed line. Range switch:
  1 week / 1 month / all.
- **Sessions per week:** rounded bar chart (Mint bars, Forest for this week).
- **How it felt:** the five-face rating as small dots under the ROM chart, so pain and
  progress sit together.
- **Session list:** cards ("Tue 9 Dec · Knee bends · 12 min · best 92°"), tap for detail.
- **Session detail:** full angle-over-time chart with rep markers and the target band,
  the numbers, the feeling, a note field, and "Share with my physio".

### 5.6 Share with my physio

One screen: pick a date range, choose "Summary PDF" (charts + table, patient name,
dates; the main option) or "Raw data CSV" (today's export, for clinicians who want it).
Opens the Android share sheet. Text on the screen: "Your data, your choice: nothing
leaves your phone unless you share it."

### 5.7 Me

- **My device:** the two pods as friendly cards (picture, "Thigh pod T", status in words,
  battery as a 4-step icon or "—" when the pod cannot measure it, "last saved 5 min
  ago"). "Pods not connecting?" opens a help checklist.
- **My plan:** exercises, sets × reps and target angles; editable, with a note that the
  physio should set them.
- **Settings:** first name, sounds and vibration, text size preview, reset pods (today's
  "Forget"), run setup again.
- **Details for your physio or technician:** a switch that shows the current technical
  screens (pod MACs, firmware, raw stream, log sizes, manual Sync, segments). Off by
  default.
- **About:** logo, version, "Brace Yourself helps you see how your knee moves. It is not
  a medical device and does not replace advice from your physio."

## 6. Graphs

| Graph | Where | Data | How to build |
| --- | --- | --- | --- |
| Knee angle dial | Live | current angle, target band | Custom Compose `Canvas` (arc, band, needle, animated with `animateFloatAsState`) |
| Live trace (10 s) | Live | `LiveViewModel.plot` (500 points) | Upgrade the existing `AnglePlot` Canvas: Mint target band, Cream grid, rounded line, gaps shown as breaks |
| Rep progress | Live | rep count from a peak detector | Row of dots, Compose only |
| Session trace | Session detail, Summary | knee angle over the whole session, rep markers | Canvas, with horizontal scroll and pinch zoom |
| ROM trend | Progress, Today sparkline | per-day best bend / best straightening | Vico (`com.patrykandpatrick.vico:compose-m3`) line chart, themed with the palette |
| Sessions per week | Progress, Today week strip | count per day / week | Vico column chart (rounded bars) |
| Feeling dots | Progress | 1–5 rating per session | Small Canvas row under the ROM chart |

Rules for every chart:
- A one-line plain summary above it ("Your best bend went from 78° to 92° this month"),
  which is also the TalkBack description.
- Axis labels in Stone, 14 sp; at most 4 grid lines; degrees always with "°".
- Target bands in Mint at about 50 % opacity; the patient's line in Forest, 3 dp.
- Empty states are friendly ("Your first session will show up here").

**Data the charts need (new):** today the app only computes angles live. Add a
`SessionMetrics` step that runs the existing `KneeAngleEstimator` over each merged synced
session once, then stores per session: duration, exercise, reps, best bend, best
straightening, time in range, the decimated angle trace (for example 5 Hz, for charts),
and the feeling rating. Cache it as JSON next to the session files in `SessionStore`, so
Progress opens instantly. The live set also writes its own metrics at Finish, so the
Summary works before any sync.

Rep counting: a simple peak detector on the angle with hysteresis (a rep = going past the
target and back below a return threshold). Tune it on recorded sessions before showing it
to patients.

## 7. Words (tone guide)

Short, warm, second person, no jargon, no blame, no promises.

| Today | New |
| --- | --- |
| Pods / Thigh pod / Shank pod | Your pods / Thigh pod (T) / Shin pod (S) |
| Scan / Connect | Find my pods (automatic most of the time) |
| Provision / pairing stored | Introduce your pods to each other |
| Calibrate / CAL_STILL | A quick still check |
| Mark standing zero | Stand tall to set your starting point |
| Knee flexion 72.0 deg | 72° bend |
| Start / Stop (recording) | Start exercise / Finish (recording is automatic) |
| Sync / segments / unsynced | Save to phone / "2 sessions waiting" |
| Session 3, rows, gaps, seq | Tue 9 Dec, Knee bends, 12 min |
| Export CSV | Share with my physio |
| link lost (status 8) | Lost the S pod for a moment |
| battery critical | Please charge your pods |
| IMU ERROR | This pod needs a check. (Help → contact us) |

Never: "cure", "heal", "recover faster", "medical-grade", "diagnosis", "risk of
re-injury", "warning!" in capitals.

## 8. Accessibility

- Body text 17 sp, nothing below 14 sp; the app follows the phone's font size up to 200 %
  without clipping (test at the largest size).
- Touch targets at least 48 dp, main buttons 56 dp.
- Contrast WCAG AA everywhere (see the colour rules).
- No information by colour alone; charts have a text summary; the live cue is also
  spoken by TalkBack and optionally as a sound.
- Respect "remove animations" (reduce motion): the dial jumps instead of sweeping.
- Portrait only for the exercise screen, so the phone can lean on something.

## 9. Technical work

| Item | Files |
| --- | --- |
| Rename: app label "Brace Yourself", theme `Theme.BraceYourself`, `KneePodTheme` → `BraceTheme`. Keep `applicationId = com.kneepod.app` for now so installed phones keep their pairing and data (change it only before a store release). | `res/values/strings.xml`, `res/values/themes.xml`, `AndroidManifest.xml`, `ui/Common.kt` |
| Theme: light colour scheme from §2, Nunito typography, shapes; remove the dark scheme and `isSystemInDarkTheme()` | new `ui/theme/Color.kt`, `Type.kt`, `Shape.kt`, `Theme.kt`; `res/font/` |
| Brand: `BrandLogo()`, `BrandMark()`, `PastelBackground()`, knee-angle watermark | new `ui/brand/` |
| Components: `ByCard`, `ByPrimaryButton`, `StatusChip`, `StatCard`, `StepDots`, `CountdownRing`, `FeelingPicker`, `FriendlyBanner` | new `ui/components/` |
| Charts: `AngleDial`, `LiveTrace`, `SessionTrace`, `RomTrendChart`, `WeekBars` | new `ui/charts/`; add Vico to `gradle/libs.versions.toml` |
| Navigation: 4 tabs + flows | `MainActivity.kt` |
| Screens: Welcome, Setup (re-skinned), Today, Exercise flow (Choose / GetReady / Live / Summary), Progress, SessionDetail, Share, Me, DeviceDetails, Help, About | `ui/today/`, `ui/exercise/`, `ui/progress/`, `ui/me/`, `ui/setup/` |
| Keep the current screens as developer pages behind the switch | `ui/dev/` (move Pods, Live raw, Sync, Sessions) |
| Data: `SessionMetrics` + cache, rep detector, feeling + note per session, patient profile and plan (targets) in `AppPrefs` | `data/Stores.kt`, new `data/Metrics.kt` |
| Background save: sync after Finish and on Today open (re-use `SyncEngine`), `WorkManager` optional later | `sync/SyncEngine.kt` |
| Friendly error mapping: one function from exceptions / pod states to the words in §7 | new `ui/Messages.kt` |
| Bug: connect/forget must not run in a screen's coroutine scope ("The coroutine scope left the composition"). Already fixed in the working tree (`PodRepository.connectInBackground`), not yet built. | `ble/PodRepository.kt`, `ui/PodsScreen.kt` |
| PDF summary for the physio (Android `PdfDocument`, draws the same charts) | new `export/PhysioReport.kt` |

## 10. Phases

| Phase | Content | Done when |
| --- | --- | --- |
| 1. Look and feel | Theme (colours, Nunito, shapes), rename, `PastelBackground`, logo slots, launcher icon placeholder, re-skin the existing screens with the new components | Every existing screen uses the new theme; the app is called Brace Yourself; dropping `brand_logo.xml` in shows the logo |
| 2. Structure and words | 4-tab navigation, Today screen, Me + Device, developer switch, tone pass (§7), friendly status chip and errors, background save | A patient can use the app without seeing a MAC, seq or "provisioned" |
| 3. Exercise experience | Choose / Get ready / Live (dial, trace, cues, reps) / Summary + feeling | One full set from Today to Summary, with cues, on the real pods |
| 4. Progress and charts | `SessionMetrics`, ROM trend, weekly bars, session detail, Today stat cards | Progress shows real data from at least a week of sessions |
| 5. Physio sharing and polish | PDF summary, Welcome + rewritten Setup with illustrations, accessibility pass (font scale, TalkBack, contrast), empty states | Test with 2–3 people outside the team; fix what confuses them |

Order matters: phase 1 is quick and makes the rest consistent; phases 3 and 4 depend on
the rep detector and metrics, which need recorded sessions to tune.

## 11. Open questions

1. Who sets the targets (angles, sets × reps): the patient typing them in from the
   physio's sheet, or a physio link later? (Plan: typed in under "My plan" for now.)
2. Which exercises for launch: only the three the firmware knows (squat, extension,
   gait), or more names mapped onto them?
3. One patient per phone, or several (a clinic demo phone)?
4. Is the five-face feeling rating enough, or does the physio want a 0–10 pain score?
5. Languages beyond English?
6. Illustrations: do we draw our own (team) or commission them? The deck's prototype
   screenshot and concept video frames set the style.
7. The setup text assumes each pod's 6-digit passkey is printed on the kit card. Check
   that the firmware's passkey stays the same for a pod across reboots and reflashes;
   if not, the firmware needs a fixed per-pod passkey before patients can pair alone.
