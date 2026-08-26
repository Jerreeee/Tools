# House As-Built — Brief

## The Problem

There is no record of where anything runs in the house. Every cable, water
pipe, waste pipe, gas line, heating loop and duct is concealed, and the only
documentation that exists is a sticker inside the consumer unit door and a
drawer of appliance manuals.

The practical consequences show up constantly:

- Drilling into a wall is a gamble.
- Nobody knows which stopcock isolates what, or which way it turns, until
  water is already coming through a ceiling.
- When a wall or floor *is* opened for unrelated work, the information that
  becomes visible is lost again the moment it closes.
- Appliance serial numbers, install dates and warranty ends live in a drawer,
  disconnected from the thing they describe.

This is a documentation problem, not a design problem. The house is built.
Nothing needs sizing, calculating or proving compliant — it needs recording.

## The Goal

One model, one file, one piece of software, containing:

1. **Every device** — sockets, switches, luminaires, valves, radiators, air
   valves, sanitary ware, appliances, meters, the consumer unit, the manifolds.
2. **Every run, drawn in 3D** — not just "cable A connects point X to point Y",
   but a visible line going from A to B through the building. Roughly is fine;
   centimetre accuracy is not the point. Being able to *look* at it is.
3. **The non-geometric facts** — circuit numbers, breaker ratings, cable specs,
   pipe materials and diameters, what each valve isolates, serial numbers,
   install dates, links to photographs.
4. **An honest record of certainty** — because most runs will never be seen
   directly, the model must distinguish what was observed from what was
   reasoned out from what was guessed by convention.

Requirement 4 is the one that makes 2 safe. A drawn line makes an implicit
promise it cannot keep for concealed work, so certainty is recorded as data
rather than left to memory.

### Constraints

- **One tool.** Not a modeller plus a spreadsheet plus a diagramming app.
- **Longevity over features.** This document has to open in twenty years. The
  file format matters more than the authoring UI.
- **Existing building, no design work.** Load calculations, pipe sizing,
  voltage drop, compliance checking — all out of scope. They are what makes
  professional MEP software expensive, and none of it is needed here.
- **Homeowner budget**, and a willingness to trade money for learning curve.

## Why Blender + Bonsai

Options considered:

| Option | Verdict |
|--------|---------|
| **Blender + Bonsai** (ex-BlenderBIM) | **Chosen.** Free, GPL. Authors IFC natively — the `.ifc` file *is* the working file, not an export. Unlimited custom properties. Scriptable via IfcOpenShell, so the model is queryable and checkable. MEP tooling is thinner than its architectural tooling, which is the real cost. |
| Revit + MEP | The reference implementation, and overkill. Subscription in the €2–3k/yr range, and its value is concentrated in exactly the calculation features that are out of scope. Also proprietary format. |
| ArchiCAD + MEP Modeler, Vectorworks Design Suite | Same objection as Revit at a similar price. |
| BricsCAD BIM | Cheapest credible perpetual licence with solid IFC support, but its MEP toolset is also generic — the money buys nicer CAD ergonomics, not MEP capability. |
| Chief Architect / Home Designer Pro | ~€150 and fast, but shallow data model and a proprietary format. Produces a drawing, not a database. Fails the longevity constraint. |
| FreeCAD BIM | Free and exports IFC, but electrical modelling is weak. |
| CAD + spreadsheet, or a diagramming tool | Fails the one-tool constraint, and separates geometry from data — which is precisely the split that makes existing house documentation useless. |

The deciding factors were the open format (IFC is ISO 16739, readable by
anything, indefinitely) and scriptability (a model that can be queried and
validated programmatically stays correct; one that relies on discipline does
not).

Notably, IFC already models this domain properly: `IfcDistributionSystem`,
`IfcDistributionCircuit`, `IfcCableSegment`, `IfcPipeSegment` and friends are
part of the standard, so "circuit" is a first-class concept rather than
something to invent.

## Key decisions taken

Recorded in full in the schema document; summarised here so the reasoning
survives:

- **`Confidence` on every element** — `VERIFIED` / `INFERRED` / `ASSUMED`,
  rendered with distinct materials so the distinction is visible before any
  property panel is opened.
- **Concealed runs follow the DIN 18015-3 installation zones** when the real
  route is unknown, marked `ASSUMED`. A defensible convention, not an invention.
- **`RouteBasis` is separate from `Confidence`** — confidence says how much to
  trust a line, route basis says *why* it is where it is, which is what tells
  you whether re-surveying would improve it.
- **Six custom property sets, prefixed `ASB_`** — never `Pset_`, which
  buildingSMART reserves for the standard sets.
- **Shared spec on the Type, instance facts on the occurrence** — one
  `IfcCableSegmentType` per cable designation, referenced by many occurrences.
- **IDS for completeness checking** — declare the rules, audit against them,
  rather than relying on remembering to fill fields in.
- **A deliberate exclusion list** — no individual conductors, no fitting per
  bend, no furniture, no wall build-ups. The failure mode for this project is
  abandonment at forty percent, not inaccuracy.

## Open questions

- **Heat pumps and manifolds have no dedicated IFC4 entity.** Working
  convention: `IfcUnitaryEquipment`/SPLITSYSTEM and an `IfcElementAssembly`
  respectively. Needs to be written into the project description once settled.
- **Which concealed-routing convention to adopt.** DIN 18015-3 zones, or the
  common Dutch practice of dropping straight from the accessory to the nearest
  zone. Pick one and stay consistent; older housing stock predates both.
- **Whether the survey starts before or after the next planned works.** Any
  wall opened is a free survey, and photographs of open structure are the one
  input that cannot be reconstructed later.

## Next steps

1. Photograph everything currently open or accessible. This outranks the model.
2. Install Blender + Bonsai, confirm the MEP element types in the schema
   document are all creatable in the installed version.
3. Build the spatial spine — storeys and spaces — and the seven distribution
   systems.
4. Model the origins: consumer unit, meters, boiler, manifolds, MVHR, patch
   panel. Everything terminates at one of these.
5. Write `ids/as-built.ids` with the three starter rules before modelling runs,
   so drift is caught from the first session rather than the fiftieth.
