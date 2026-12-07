import { Link } from 'react-router-dom';
import { useSessions } from '../hooks/useSessions';
import { fmtDate, fmtDuration, fmtPct } from '../lib/format';

export function SessionsPage() {
  const sessions = useSessions();

  if (!sessions) return <p>Loading...</p>;
  if (sessions.length === 0) {
    return (
      <section>
        <h1>Sessions</h1>
        <p className="lead">Every recording you have imported.</p>
        <div className="empty">
          <h2>No sessions yet</h2>
          <p>Import the files from the thigh pod's SD card to see them here.</p>
          <p className="field-row" style={{ justifyContent: 'center' }}>
            <Link className="button primary" to="/import">Import from SD card</Link>
            <Link className="button" to="/guide">How to record a session</Link>
          </p>
        </div>
      </section>
    );
  }

  const ordered = [...sessions].reverse();
  return (
    <section>
      <h1>Sessions</h1>
      <p className="lead">{sessions.length} recording{sessions.length === 1 ? '' : 's'}, newest first. Open one to see its details.</p>
      <div className="table-wrap">
        <table>
          <caption className="visually-hidden">Imported sessions, newest first</caption>
          <thead>
            <tr>
              <th scope="col">Date</th>
              <th scope="col">Pod</th>
              <th scope="col">Duration</th>
              <th scope="col">Active</th>
              <th scope="col">Correct form</th>
              <th scope="col">Exercises</th>
              <th scope="col">File</th>
            </tr>
          </thead>
          <tbody>
            {ordered.map(({ stored, analysis }) => (
              <tr key={stored.id}>
                <td>
                  <Link to={`/sessions/${encodeURIComponent(stored.id)}`}>{fmtDate(stored.dateMs)}</Link>
                </td>
                <td>{stored.deviceId} #{stored.sessionNo}</td>
                <td>{fmtDuration(analysis.durationS)}</td>
                <td>{fmtDuration(analysis.activeS)}</td>
                <td>{fmtPct(analysis.correctFormShare)}</td>
                <td>{analysis.perExercise.filter((e) => e.windows > 0).map((e) => e.name).join(', ') || <span className="muted">none</span>}</td>
                <td>{analysis.partial ? <span className="badge warn">Partial</span> : <span className="badge good">Complete</span>}</td>
              </tr>
            ))}
          </tbody>
        </table>
      </div>
      <p className="muted small">
        Correct form is the share of prediction windows labelled correct by the research model. It is not a clinical score.
      </p>
    </section>
  );
}
