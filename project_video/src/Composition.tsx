import { Audio } from "@remotion/media";
import { Sequence, staticFile, useVideoConfig } from "remotion";
import { Angle, Enclosure, Hardware, Hook, Idea, ML, Next, Privacy } from "./scenes";
import { SCRIPT } from "./script";
import { SceneLen } from "./ui";

const SCENES = [Hook, Idea, Hardware, Enclosure, Angle, ML, Privacy, Next];

// Scene start/length come from script.ts, so SCRIPT.md and the video never disagree.
export const KneeVideo: React.FC = () => {
  const { fps } = useVideoConfig();
  return (
    <>
      <Audio name="Voice-over" src={staticFile("voiceover.mp3")} volume={0.29} />
      {SCRIPT.map((s, i) => {
        const Body = SCENES[i];
        return (
          <Sequence key={s.num} name={`${s.num} ${s.title}`} from={Math.round(s.start * fps)} durationInFrames={Math.round(s.len * fps)}>
            <SceneLen.Provider value={Math.round(s.len * fps)}>
              <Body />
            </SceneLen.Provider>
          </Sequence>
        );
      })}
    </>
  );
};
