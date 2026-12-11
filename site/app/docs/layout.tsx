import { Links } from "@/components/Nav";

export default function DocsLayout({ children }: { children: React.ReactNode }) {
  return (
    <div className="wrap docs">
      <aside aria-label="Tech docs">
        <Links items={[["/docs", "Overview"], ["/docs/hardware", "Hardware & wiring"], ["/docs/build", "Print & assemble"],
          ["/docs/firmware", "Firmware"], ["/docs/protocol", "Bluetooth protocol"], ["/docs/data", "Data & angle"],
          ["/docs/tools", "Tools & hacking"], ["/docs/contribute", "Contributing"]]} />
      </aside>
      <article>{children}</article>
    </div>
  );
}
