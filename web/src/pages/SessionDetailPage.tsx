import { useLiveQuery } from 'dexie-react-hooks';
import { useMemo } from 'react';
import { Link, useParams } from 'react-router-dom';
import { CartesianGrid, Cell, Line, LineChart, ResponsiveContainer, Scatter, ScatterChart, Tooltip, XAxis, YAxis } from 'recharts';
import { analyzeSession, lsbFromHeader, segmentPitches } from '../lib/analysis';
import { isComplete, type DecodedSession } from '../lib/types';
import { db } from '../lib/db';
import { CONFIG } from '../lib/config';

import { downsampleSeries } from '../lib/series';
import { SERIES_COLORS, AXIS_COLOR, GRID_COLOR, TOOLTIP_STYLE } from '../lib/palette';
import { StatTile } from '../components/StatTile';
import { fmtDate, fmtDuration, fmtPct } from '../lib/format';
import { downloadText } from '../lib/download';
import { imuToCsv, inferToCsv, sessionToJson } from '../lib/exporters';

export function SessionDetailPage() {
  const { id: rawId } = useParams();
  const id = rawId ? decodeURIComponent(rawId) : '';
  const stored = useLiveQuery(() => db.sessions.get(id), [id]);
  const model = useMemo(() => (stored ? buildModel(stored.session) : null), [stored]);

  if (stored === undefined) return <p>Loading session...</p>;
  if (stored === null || !model) {
    return (
      <section>
        <h1>Session not found</h1>
        <p><Link to="/sessions">Back to sessions</Link></p>
      </section>
    );
  }

  const { analysis, session } = model;
  const partial = !isComplete(session);
  const errorTotal = analysis.errorBreakdown.reduce((a, e) => a + e.count, 0);

  return (
    <section aria-labelledby="detail-heading">
      <p><Link to="/sessions">&larr; All sessions</Link></p>
      <h1 id="detail-heading">Session {session.header.sessionNumber}</h1>
      <p className="lead">
        {fmtDate(stored.dateMs)} &middot; pod {session.header.deviceId} &middot; firmware {session.header.firmwareVersion}
        {partial ? null : <span className="badge good">Complete file</span>}
      </p>

      {partial ? (
        <div className="notice warn" role="alert">
          <strong>Partially recovered.</strong> {session.recoveryNote ?? 'The file was cut short.'} Showing the {session.chunks} verified chunk(s).
        </div>
      ) : null}

      <div className="tiles">
        <StatTile label="Duration" value={fmtDuration(analysis.durationS)} />
        <StatTile label="Active" value={fmtDuration(analysis.activeS)} />
        <StatTile label="Correct form" value={fmtPct(analysis.correctFormShare)} hint="Share of model windows" />
        <StatTile label="Link loss" value={`${analysis.linkLossPct.toFixed(1)}%`} hint="Shank samples missed" />
        <StatTile label="Exercises done" value={String(analysis.exercisesDone)} />
        <StatTile label="Battery" value={model.battery.value} hint={model.battery.hint} />
      </div>

      <figure className="card">
        <figcaption>Thigh and shank tilt (degrees, filtered; downsampled for display)</figcaption>
        {model.signal.length === 0 ? (
          <p className="muted">No IMU samples.</p>
        ) : (
          <div className="chart" role="img" aria-label={`Tilt of thigh and shank over ${model.signal.length} plotted points`}>
            <ResponsiveContainer width="100%" height={260}>
              <LineChart data={model.signal} margin={{ top: 8, right: 8, left: 0, bottom: 0 }}>
                <CartesianGrid strokeDasharray="3 3" stroke={GRID_COLOR} />
                <XAxis dataKey="t" type="number" domain={['dataMin', 'dataMax']} tickFormatter={fmtSeconds} tick={{ fill: AXIS_COLOR, fontSize: 12 }} />
                <YAxis tick={{ fill: AXIS_COLOR, fontSize: 12 }} />
                <Tooltip {...TOOLTIP_STYLE} labelFormatter={(v) => `${Number(v).toFixed(1)} s`} formatter={(v) => `${Number(v).toFixed(1)} deg`} />
                <Line type="linear" dataKey="thigh" name="Thigh" stroke={SERIES_COLORS[0]} dot={false} isAnimationActive={false} />
                <Line type="linear" dataKey="shank" name="Shank" stroke={SERIES_COLORS[1]} dot={false} isAnimationActive={false} />
              </LineChart>
            </ResponsiveContainer>
          </div>
        )}
      </figure>

      <figure className="card">
        <figcaption>Window predictions over time</figcaption>
        {model.timeline.length === 0 ? (
          <p className="muted">No prediction windows in this session.</p>
        ) : (
          <div className="chart" role="img" aria-label={`${model.timeline.length} prediction windows over time`}>
            <ResponsiveContainer width="100%" height={220}>
              <ScatterChart margin={{ top: 8, right: 8, left: 0, bottom: 0 }}>
                <CartesianGrid strokeDasharray="3 3" stroke={GRID_COLOR} />
                <XAxis dataKey="t" type="number" name="Time" tickFormatter={fmtSeconds} tick={{ fill: AXIS_COLOR, fontSize: 12 }} />
                <YAxis dataKey="label" type="number" name="Result" domain={[-0.5, 2.5]} ticks={[0, 1, 2]} allowDecimals={false}
                  tickFormatter={(v: number) => (v === CONFIG.correctClass ? 'Correct' : `Error ${v}`)} width={64} tick={{ fill: AXIS_COLOR, fontSize: 12 }} />
                <Tooltip {...TOOLTIP_STYLE} cursor={{ strokeDasharray: '3 3' }} content={<TimelineTip />} />
                <Scatter data={model.timeline} isAnimationActive={false}>
                  {model.timeline.map((w, i) => (
                    <Cell key={i} fill={w.label === CONFIG.correctClass ? SERIES_COLORS[2] : SERIES_COLORS[1]} />
                  ))}
                </Scatter>
              </ScatterChart>
            </ResponsiveContainer>
          </div>
        )}
        <p className="muted small">Each dot is one model window: green is correct form, orange is an error (hover for its name). Windows the model was unsure about are not shown.</p>
      </figure>

      <section className="card" aria-labelledby="events-heading">
        <h2 id="events-heading">What happened</h2>
        {model.events.length === 0 ? (
          <p className="muted">No events recorded.</p>
        ) : (
          <ul className="event-list">
            {model.events.map((e, i) => (
              <li key={i}>
                <span className="event-time">{e.t === null ? 'start' : fmtClock(e.t)}</span>
                <span>
                  {e.text}
                  {e.batteryMv > 0 ? <span className="muted small"> &middot; battery {(e.batteryMv / 1000).toFixed(2)} V</span> : null}
                </span>
              </li>
            ))}
          </ul>
        )}
      </section>

      <section className="card" aria-labelledby="errors-heading">
        <h2 id="errors-heading">Error breakdown</h2>
        {analysis.errorBreakdown.length === 0 ? (
          <p>No errors predicted in this session.</p>
        ) : (
          <div className="table-wrap"><table>
            <thead>
              <tr><th scope="col">Error type</th><th scope="col">Windows</th><th scope="col">Share of errors</th></tr>
            </thead>
            <tbody>
              {analysis.errorBreakdown.map((e) => (
                <tr key={e.label}>
                  <td>{e.name}</td>
                  <td>{e.count}</td>
                  <td>{errorTotal ? Math.round(e.share * 100) : 0}%</td>
                </tr>
              ))}
            </tbody>
          </table></div>
        )}
      </section>

      <section className="card" aria-labelledby="estimate-heading">
        <div className="card-head">
          <h2 id="estimate-heading">Estimated knee range</h2>
          <span className="badge warn">Uncalibrated estimate</span>
        </div>
        {analysis.kneeEstimate ? (
          <p>
            About {Math.round(analysis.kneeEstimate.lowDeg)} to {Math.round(analysis.kneeEstimate.highDeg)} degrees (range {Math.round(analysis.kneeEstimate.rangeDeg)}).
            Only compare it with your other sessions: it is not a measured angle.
          </p>
        ) : (
          <p className="muted">Not enough IMU samples to estimate.</p>
        )}
      </section>

      <section className="card" aria-labelledby="export-heading">
        <h2 id="export-heading">Export this session</h2>
        <div className="field-row">
          <button type="button" className="button secondary" onClick={() => downloadText(`${stored.id.replace(/[^\w.-]/g, '_')}.json`, sessionToJson(session), 'application/json')}>
            Download JSON
          </button>
          <button type="button" className="button secondary" onClick={() => downloadText(`${stored.id.replace(/[^\w.-]/g, '_')}_imu.csv`, imuToCsv(session), 'text/csv')}>
            Download IMU CSV
          </button>
          <button type="button" className="button secondary" onClick={() => downloadText(`${stored.id.replace(/[^\w.-]/g, '_')}_windows.csv`, inferToCsv(session), 'text/csv')}>
            Download windows CSV
          </button>
        </div>
      </section>
    </section>
  );
}

function buildModel(session: DecodedSession) {
  const analysis = analyzeSession(session);
  const pitches = segmentPitches(session.imu, lsbFromHeader(session.header));
  const rows = session.imu.map((s, i) => ({
    t: s.tMs / 1000,
    thigh: pitches.thigh[i] ?? 0,
    shank: pitches.shank[i] ?? 0,
  }));
  const signal = downsampleSeries(rows, CONFIG.maxPlotPoints);
  const timeline = session.infer
    .filter((w) => w.label !== CONFIG.rejectLabel)
    .map((w) => ({ t: w.tMs / 1000, label: w.label, name: className(w.exercise, w.label), exercise: exerciseName(w.exercise) }));

  // Event times: each event carries the seq of the IMU sample just before it.
  const tBySeq = new Map(session.imu.map((s) => [s.seq, s.tMs / 1000]));
  const events = session.events.map((e) => ({
    t: e.seq === null ? null : (tBySeq.get(e.seq) ?? null),
    text: eventText(e.kind, e.payload),
    batteryMv: e.batteryMv,
  }));

  const volts = session.events.map((e) => e.batteryMv).filter((mv) => mv > 0).map((mv) => mv / 1000);
  const battery =
    volts.length === 0
      ? { value: 'n/a', hint: 'Not recorded' }
      : volts.length === 1
        ? { value: `${volts[0]!.toFixed(2)} V`, hint: 'At start' }
        : { value: `${volts[0]!.toFixed(2)} V`, hint: `Start, ${volts[volts.length - 1]!.toFixed(2)} V at end` };

  return { analysis, session, signal, timeline, events, battery };
}

function exerciseName(ex: number): string {
  return CONFIG.exercises[ex] ?? `Exercise ${ex}`;
}

function className(ex: number, label: number): string {
  return CONFIG.classNames[ex]?.[label] ?? (label === CONFIG.correctClass ? 'Correct form' : `Error ${label}`);
}

function eventText(kind: string, payload: number): string {
  switch (kind) {
    case 'start': return 'Recording started';
    case 'stop': return 'Recording stopped';
    case 'exercise_change': return `Exercise: ${exerciseName(payload)}`;
    case 'low_battery': return 'Battery low warning';
    default: return 'Unknown event';
  }
}

/** Axis tick in seconds: one decimal for short sessions, so ticks never repeat. */
function fmtSeconds(v: number): string {
  return Math.abs(v) < 10 ? `${Number(v.toFixed(1))}s` : `${Math.round(v)}s`;
}

function fmtClock(seconds: number): string {
  const s = Math.max(0, Math.round(seconds));
  return `${Math.floor(s / 60)}:${String(s % 60).padStart(2, '0')}`;
}

interface TipProps {
  active?: boolean;
  payload?: { payload: { t: number; name: string; exercise: string } }[];
}

function TimelineTip({ active, payload }: TipProps) {
  const p = active ? payload?.[0]?.payload : undefined;
  if (!p) return null;
  return (
    <div style={{ ...TOOLTIP_STYLE.contentStyle, padding: '0.4rem 0.6rem' }}>
      <div style={TOOLTIP_STYLE.labelStyle}>{fmtClock(p.t)} &middot; {p.exercise}</div>
      <div>{p.name}</div>
    </div>
  );
}
