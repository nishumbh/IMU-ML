"use client";

import Link from "next/link";
import { usePathname } from "next/navigation";

export function Links({ items }: { items: [string, string][] }) {
  const path = usePathname();
  return (
    <>
      {items.map(([href, label]) => (
        <Link key={href} href={href} aria-current={path === href ? "page" : undefined}>{label}</Link>
      ))}
    </>
  );
}
