# HouseAsBuilt

Documenting an existing house's services — every cable, pipe, duct, valve and
device — as a single IFC model authored in Blender + Bonsai. Planning material
only at this stage: there is no `.ifc` file yet.

`house-as-built-brief.md` states the problem, the goal and why Bonsai was
chosen over Revit, BricsCAD and the rest. `house-as-built-schema.html` is the
modelling convention itself — entity mappings, property sets, naming, survey
order — and is the document to consult while actually modelling.

## Layout

| File | What it is |
|------|------------|
| `house-as-built-brief.md` | The problem, the goal, the tool evaluation, open questions, next steps |
| `house-as-built-schema.html` | The modelling convention — also the source for the published Artifact |

## The schema document

Published at `https://claude.ai/code/artifact/51561c65-54c8-4581-90fd-040fbfcdbf11`.
To update that page from a new session, pass the URL as the Artifact tool's
`url` argument — publishing without it creates a *separate* artifact.

Like `SandLetters.html`, this file is stored **without** a
`<!doctype>`/`<html>`/`<head>`/`<body>` shell, because the Artifact publisher
supplies the shell itself and rejects those tags. Don't "fix" it by adding them.

It differs from SandLetters in one way: it carries a leading `<meta charset>`
and `<meta name="viewport">`. Those are *not* on the publisher's rejected list,
and they let the file be double-clicked and read correctly in a browser without
a wrapper script — which matters because the page is full of `—`, `·`, `Ø`, `²`
and `≈`, all of which garble if a local browser guesses windows-1252. There is
deliberately no `serve.js` here; the file is a static document, not a tool.

Google Fonts is the page's only external reference. Offline it falls back to
system fonts.

## Conventions the model itself must follow

These are decided and should not be quietly revised — the schema document
carries the full reasoning for each:

- **Custom property sets are prefixed `ASB_`**, never `Pset_` or `Qto_`, which
  buildingSMART reserves for the standard sets.
- **Every element carries `ASB_Common.Confidence`** — `VERIFIED` / `INFERRED` /
  `ASSUMED`. An element without it is not finished. This is what makes drawn
  routes for concealed services safe rather than misleading.
- **Shared spec goes on the IFC Type, instance facts on the occurrence.**
- **Concealed runs with no observed route follow the DIN 18015-3 installation
  zones**, marked `ASSUMED` with `RouteBasis = ZONE_RULE`.
- **The exclusion list is deliberate** — no individual conductors, no fitting
  per pipe bend, no furniture, no wall build-ups. The project's failure mode is
  abandonment part-way, so scope discipline is a feature.

## Two mappings that are convention, not standard

IFC4 has no dedicated entity for either. The working choices are
`IfcUnitaryEquipment`/SPLITSYSTEM for a heat pump and an `IfcElementAssembly`
for a manifold. If these change, change them in the schema document *and* in the
IFC project description, so the file explains itself to whoever opens it next.
