import { Composition } from "remotion";
import { KneeVideo } from "./Composition";
import { AppPromoVideo } from "./AppPromoVideo";
import { TOTAL_SECONDS } from "./script";

export const RemotionRoot: React.FC = () => {
  return (
    <>
    <Composition
      id="KneeRehab"
      component={KneeVideo}
      durationInFrames={Math.round(TOTAL_SECONDS * 30)}
      fps={30}
      width={1920}
      height={1080}
    />
    <Composition
      id="AppPromo"
      component={AppPromoVideo}
      durationInFrames={900}
      fps={30}
      width={1920}
      height={1080}
    />
    </>
  );
};
