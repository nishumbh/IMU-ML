import { ImportPanel } from '../components/ImportPanel';

export function ImportPage() {
  return (
    <section>
      <h1>Import</h1>
      <p className="lead">Bring recordings from the SD card into this browser. Files are decrypted here and never uploaded.</p>
      <ImportPanel />
    </section>
  );
}
