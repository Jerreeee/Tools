# SandLetters

A planning tool for digging two names into the hard sand at Middelkerke and reading them from a 7th-floor apartment on the dijk. Answers two questions: how big the letters must be, and when in the morning the shadows make them legible.

## Running

```bash
cd SandLetters && node serve.js     # http://localhost:3010
node serve.js 4000                  # different port
node serve.js --build               # write SandLetters-standalone.html
```

No dependencies — plain Node, no `npm install`. The HTML is re-read on every request, so edit and refresh; no restart needed.

`--build` emits a double-clickable copy for phones and tablets (the beach use case: it works with no signal). That output is generated and gitignored — never edit it, regenerate it. Offline it falls back to system fonts, since the Google Fonts stylesheet is the page's only external reference.

## The one thing to know before editing

`SandLetters.html` is stored **without** a `<!doctype>`/`<html>`/`<head>`/`<body>` shell. That is deliberate: the file doubles as the source for a Claude Artifact, and the Artifact publisher supplies the shell itself and rejects the tags. Browsers need the shell, so `serve.js` wraps the file on the way out rather than keeping a second, drift-prone copy on disk. Don't "fix" this by adding the tags.

Published at `https://claude.ai/code/artifact/2aa2ff04-104e-49a7-b33c-911b2c60c4ee`. To update that page from a new session, pass the URL as the Artifact tool's `url` argument — publishing without it creates a *separate* artifact.

## Architecture

One file, three canvases, no libraries.

| View | What it draws |
|------|---------------|
| From your window | Perspective render of the letters lying on the beach, with cast shadows and the dijk's own shadow. `Zoomed` (framed on the letters) vs `True scale` (55° window) |
| Sight line | True-scale side elevation: dijk, building, eye, depression angle, the sun ray grazing the roofline |
| Dig template | Top-down, to scale, with dimensions, north arrow and shadow direction |

A scrubbable timeline under the main view plays the morning and colour-codes it: beach still in the dijk's shadow, shadows so long the letters bloat, crisp, contrast fading. Jump buttons snap to sunrise / dijk clears / best light / fading, all computed from the current settings.

Sun position is the NOAA algorithm with refraction (`solar()`), fixed to 51.185°N 2.820°E, CEST. The per-minute morning scan is cached against everything except the time itself, so the play loop stays smooth.

Ground coordinates are `X` along the shore (positive = to the viewer's right) and `Y` seaward from the dijk. The coastline bearing is a control, defaulting to 056° — the trend between Westende and Raversijde.

## Geometry that is easy to get wrong

Each of these was a real bug.

- **Screen y runs opposite to ground distance.** Further out on the beach = higher up the frame. The dijk's shadow covers ground 0→reach, which on screen is `yReach`→`h`, *not* `waterline`→`yReach`. Getting this backwards shades exactly the sunlit complement.
- **Foreshortening is anisotropic.** Letter width runs along the shore and appears full size; letter depth runs away from the viewer and appears at `sin(θ)` ≈ 24%. So strokes running along the shore look ~4× thinner than strokes running inland, and letters must be drawn ~4× deeper than wide to read as square.
- **Strokes are per-segment quads plus round joins** (`strokeParts`), never one mitred ribbon. At a sharp corner — the N's stem meeting its diagonal at ~158° — the two segment normals nearly cancel, and the averaged normal points almost along the foreshortened axis, pinching the stroke to a third of its width.
- **Lighting is continuous in sun elevation** (`darkShade` / `darkSun`), never thresholded on sunrise. `reach` is `Infinity` before sunrise and finite-but-huge just after, so a threshold there made the scene jump *darker* at dawn. The two levels are equal at sunrise and separate as the sun climbs.

The plan view is orthographic, so it strokes with canvas `lineWidth` and round joins. Only the perspective view needs the ground-space polygons.

## calc/

Standalone Node scripts used to derive the numbers. Not used at runtime.

| Script | Answers |
|--------|---------|
| `sun-position.js` | Sunrise, elevation/azimuth, shadow length and direction, how far the seafront wall shades the beach |
| `letter-sizing.js` | Letter size vs viewing distance, storey and dijk height; trench length and sand volume |
| `stroke-length.js` | Total stroke length per name — which name is more digging |
