import type { Metadata } from "next";
import localFont from "next/font/local";
import Link from "next/link";
import { Links } from "@/components/Nav";
import "./globals.css";

const nunito = localFont({ src: "./fonts/nunito.ttf", variable: "--nunito", weight: "200 1000" });

export const metadata: Metadata = {
  title: { default: "BraceYourself: two small pods for your knee", template: "%s · BraceYourself" },
  description: "User guide, design story and technical documentation for the BraceYourself pods.",
};

function Mark() {
  return (
    <svg width="36" height="36" viewBox="0 0 100 100" aria-hidden="true">
      <rect width="100" height="100" rx="30" fill="#d3ead3" />
      <g stroke="#1f6140" strokeWidth="8" strokeLinecap="round" fill="none">
        <path d="M24 22 L46 48 L36 80" />
        <path d="M58 62 A18 18 0 0 1 41 65" strokeWidth="5" opacity=".7" />
      </g>
      <circle cx="46" cy="48" r="9" fill="#1f6140" />
    </svg>
  );
}

export default function RootLayout({ children }: { children: React.ReactNode }) {
  return (
    <html lang="en" className={nunito.variable} data-scroll-behavior="smooth">
      <body>
        <a className="skip" href="#main">Skip to content</a>
        <header className="top">
          <div className="wrap">
            <Link href="/" className="brand"><Mark /><span>Brace<b>Yourself</b></span></Link>
            <nav className="main" aria-label="Main">
              <Links items={[["/", "Home"], ["/guide", "User guide"], ["/story", "Our story"], ["/docs", "Tech docs"]]} />
            </nav>
          </div>
        </header>
        <main id="main">{children}</main>
        <footer>
          <div className="wrap">
            BraceYourself is a research prototype and an exercise aid. It is not a medical device, and it does not replace
            advice from your physio or clinician. Open source under the MIT license.
          </div>
        </footer>
      </body>
    </html>
  );
}
