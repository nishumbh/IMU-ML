# BraceYourself documentation site

Next.js site: user guide, design story and tech docs, with 3D views of the pods.

```sh
npm install
npm run dev      # http://localhost:3000
npm run build
```

## Deploy on Vercel

- Import the project and set **Root Directory** to `site` (or run `npx vercel` from this folder).
- Optional environment variable `NEXT_PUBLIC_REPO_URL`: shows a link to the source on the tech docs.

## Content and assets

- 3D models: `public/models/`, exported from the CAD STEP files with
  `.venv/bin/python site/tools/export_models.py` (run from the repo root).
- Downloads: `public/downloads/` holds copies of the rev 8.1 print files, STEP files and a
  trimmed parts list. Refresh them when the CAD or BOM changes.
- Font: Nunito (SIL OFL, `app/fonts/Nunito-OFL.txt`).
- The text is written by hand from the repo's docs and code; update it when those change.
