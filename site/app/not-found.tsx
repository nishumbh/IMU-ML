import Link from "next/link";

export default function NotFound() {
  return (
    <section className="wrap">
      <h1>That page has wandered off.</h1>
      <p><Link href="/">Back to the home page</Link></p>
    </section>
  );
}
