/** Okabe-Ito colour-blind-safe series colours. Used as SVG attributes, so plain hex. */
export const SERIES_COLORS = ['#0072B2', '#D55E00', '#009E73', '#CC79A7', '#E69F00', '#56B4E9'] as const;
export const AXIS_COLOR = '#6b6b6b';

/** Recharts tooltip box, themed through the CSS variables (inline style, so var() works). */
export const TOOLTIP_STYLE = {
  contentStyle: {
    background: 'var(--surface)',
    border: '1px solid var(--border)',
    borderRadius: 10,
    color: 'var(--text)',
    boxShadow: 'var(--shadow)',
  },
  labelStyle: { color: 'var(--muted)', fontWeight: 600 },
  itemStyle: { color: 'var(--text)' },
} as const;
export const GRID_COLOR = '#8883';
