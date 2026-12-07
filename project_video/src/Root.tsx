import { Composition } from "remotion";
import { KneeVideo } from "./Composition";
import { TOTAL_SECONDS } from "./script";

export const RemotionRoot: React.FC = () => {
  return (
    <Composition
      id="KneeRehab"
      component={KneeVideo}
      durationInFrames={Math.round(TOTAL_SECONDS * 30)}
      fps={30}
      width={1920}
      height={1080}
    />
  );
};
