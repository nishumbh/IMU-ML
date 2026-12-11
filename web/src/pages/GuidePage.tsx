import { Link } from 'react-router-dom';

/** Plain-language guide for the person wearing the pods. Matches the thigh pod firmware
 * (main_thigh.cpp: button, show_led) and CAD rev 6 (battery door). */
export function GuidePage() {
  return (
    <section aria-labelledby="guide-heading">
      <h1 id="guide-heading">Using the pods</h1>
      <p className="lead">How to record a session, read the light and change the battery.</p>

      <div className="grid-2">
        <section className="card" aria-labelledby="record-heading">
          <h2 id="record-heading">Record a session</h2>
          <ol className="steps">
            <li>Switch both pods on.</li>
            <li>
              <strong>Short press</strong> the button on the thigh pod to pick the exercise. Each press moves to the
              next one: squat, then leg extension, then walking (gait), then back to squat.
            </li>
            <li><strong>Hold the button for about 1.5 seconds</strong> to start recording. The light gets brighter.</li>
            <li>Do the exercise. You can short press to change exercise during the session.</li>
            <li><strong>Hold the button again</strong> to stop. The recording is saved on the SD card.</li>
          </ol>
          <p className="muted small">
            The pods only save data while a session is recording. Moving around without starting one is not saved.
          </p>
        </section>

        <section className="card" aria-labelledby="light-heading">
          <h2 id="light-heading">What the light means</h2>
          <p className="muted small">On the thigh pod. Dim means ready, bright means recording.</p>
          <dl className="key-list">
            <dt><span className="swatch" style={{ background: '#2b59ff' }} aria-hidden="true" />Blue</dt>
            <dd>Squat selected (also blue for a moment while starting up)</dd>
            <dt><span className="swatch" style={{ background: '#b13cc8' }} aria-hidden="true" />Purple</dt>
            <dd>Leg extension selected</dd>
            <dt><span className="swatch" style={{ background: '#d9a400' }} aria-hidden="true" />Yellow</dt>
            <dd>Walking (gait) selected</dd>
            <dt><span className="swatch" style={{ background: '#ff8a00' }} aria-hidden="true" />Orange</dt>
            <dd>Battery low: finish soon and change the battery</dd>
            <dt><span className="swatch" style={{ background: '#e0302a' }} aria-hidden="true" />Red</dt>
            <dd>Problem with the SD card, or the pod is not set up. It cannot record.</dd>
          </dl>
        </section>
      </div>

      <div className="grid-2">
        <section className="card" aria-labelledby="battery-heading">
          <h2 id="battery-heading">Change the battery</h2>
          <ol className="steps">
            <li>Switch the pod off.</li>
            <li>Pull the battery door out (use the small notch under its edge).</li>
            <li>Slide the battery out until you can reach its plug, then unplug it.</li>
            <li>Plug in a charged battery and slide it in, wire end towards the door.</li>
            <li>Lay the plug flat beside the battery and press the door back in.</li>
          </ol>
          <p className="muted small">Charge batteries in a separate LiPo charger, not in the pod.</p>
        </section>

        <section className="card" aria-labelledby="care-heading">
          <h2 id="care-heading">Good to know</h2>
          <ul className="steps">
            <li><strong>Switch the pod off before plugging in USB.</strong></li>
            <li>If the light is red because of the SD card, check the card is pushed in, then switch the pod off and on again. Pressing the button does not fix it.</li>
            <li>To see your sessions, copy the <code>KB</code> folder from the SD card and <Link to="/import">import it here</Link>.</li>
            <li>Wear a soft pad between the strap plate and your skin, and take the pods off between sessions.</li>
          </ul>
        </section>
      </div>
    </section>
  );
}
