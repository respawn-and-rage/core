# Middle Eastern Alleys

Shared rules are in [MAPS.md](../MAPS.md).

**Code:** `ERAlleyGraphLayout.cpp`, `ERProceduralMap.cpp`, `ERMatch.cpp`,
`scripts/alleys-mutate-plans.py`. Legacy builders include `ERAlleyDistrict.cpp`,
`ERAlleyHouseModule.cpp` and `ERDustTown.cpp`.

### Match generation

Play Offline offers Map size from 2v2 through 8v8 for all maps.
It defaults to the configured team size and remembers the selection during this
app session. Bot counts are independent. The choice applies to offline session rules.

Offline, listen and dedicated matches use BuildDistricts for both scoring modes.
The authority supplies the match seed and expected team size through the existing
layout descriptor. Lobby size takes precedence over Map.ExpectedTeamSize. Geometry
uses the nearest profile from 2 through 8 without changing player limits.
Map.FixedSeed controls replay. Explicit standalone development URLs still select
their respective studies. Unsized editor recipes retain the original builder.

The native generator samples the district grammar at runtime. It needs no Python,
OBJ or plan archive. It targets 1,300 m² per team-size unit. The 3v3 base centres are 76 m apart. Main streets get an extra 105 cm per side
before area fitting and snapping to the one-metre grid. Each 8 × 10 m stair hall
contains two opposing flights of 16 steps with a shared landing. The generator
counts overlapping storeys once, and retries disconnected or out-of-budget layouts.
The study drawings show the intended topology. Runtime landings, widths, spawn
screens and rejected seeds can differ. Each stair occupies an opening in the upper
floor. Only stairs and ramps join the two floor masks. The regular match always
uses displaced fracture cells, independent of local preview switches.

Run `EclipseRecoil.Maps.TacticalPlan.DistrictRuntime` for collision, sizing and
patrol clearance and character traversal on seed 616 across all seven profiles.
The test also samples 24 signed seeds per size for logical generation and area.

Solid lots rise 3.2 to 4.4 m above their reference elevation. Each half of
a ramp uses its upper elevation for adjoining lots. Parapets follow the grade.
Short repeated offsets on single-level streets receive diagonal solid infill
with matching collision. Lot walls and infill share stone or plaster finishes
by seed and roof height. Foundations and stairs keep their original finish.
A setback perimeter wall closes the roof boundary.

Additional mirrored timber crates provide standing cover in courts and climbing
footholds beside low upper walls. Placement reserves spawn, stair, ramp and patrol
clearance.

### Offline plan studies

Use `--team-size 2` through `--team-size 8` (default 3) for twelve plans.
Non-default output directories have a team-size suffix. Use `--compare` instead
to find the first common valid seed and draw all seven sizes at the same scale
under `Saved/Exports/Alleys/sizes-<starting seed>`. The smaller 2v2 layout removes
optional loops. Larger teams add paired outer streets, courts, stair halls and
upper connections. The script exports previews only.

Run `python3 scripts/alleys-mutate-plans.py --seed 615` with Pillow and the measured
`Saved/Testing/AlleysGraph/dust2-superfici.json` report. The seed starts a batch of
1,200 candidates. Inspect `Saved/Exports/Alleys/districts-615/Alleys.png` and the per-plan
XYZ graphs in Alleys.zip. Yellow ramps appear on both sheets. Stair edges represent
a whole stairwell with coincident plan endpoints. The script uses the measured rise
and requires paired route bundles, then mutates an original district template.
Shared anchors move rooms and their entrances together. Upper courts may merge
into one footprint. Optional paired passage buildings add ground loops. JSON records
room footprints, doors and elevations. Checks reject overlapping rooms on the same
level and unconnected flat centerline crossings. Selection compares junction degrees after ignoring bends. Checks cover connectivity,
dead ends, half-turn symmetry, separate crossing levels and ramp grade. These
concepts have no collision geometry and do not change the playable map.

### Galleria development preview

The standalone URL option `?AlleysGalleria=1` builds one fixed 3v3 Galleria blockout
with the native Alleys materials. The street passes beneath a walkable plaza.
Two masonry arches frame the underpass, each with two breakable timber
leaves angled in opposite directions. The hinge edge supports each leaf.
The metal straps on both faces depend on the timber for support. The plaza overlooks the street behind
85 cm destructible brick parapets. The plaza floor has 15 cm of destructible brick over
stone abutments on either side of the open underpass. Permanent masonry and
road foundations use the stone finish. Solid foundations follow the ramp grade
and extend down to the base of the district. The layout has 58 hollow timber crates.
At opposite ends of the plaza, two crates of different heights provide access to an open
terrace beside the main ramp. The far edge of each terrace has a stone parapet. The two access routes are related
by a half-turn. Destroying the access crates can interrupt the climb.
Other pairs of crates line the side streets, markets, terraces and landings.
On both terraces the tallest crate meets a roof platform level with the wall cap.
Pairs of 210 cm crates provide standing cover in the markets and end courts.
Raised terminal court walls separate the bases from the exterior roof.
Horizontal masonry caps fill gaps outside the street footprints. The 3v3 layout moves each end court 12 m inward and each
market 4.5 m inward, giving a 103 × 106 m envelope. Bot counts follow the
offline menu settings. Each team has a covered market shortcut
with two six-step flights and a raised landing. The other market turns into
an open lane to the corner. Both alleys end at their last useful connection. Open elevation changes use ramps. Fixed masonry walls guard
floor edges that have no same-height continuation, including edges above lower
walkable levels. Unreal reads the authored
half from `Config/AlleysGalleria.json` and constructs the other half by a
half-turn. The development URL `?AlleysGalleria=1` opens this same layout.

Standalone Galleria defaults to a displaced grid for all breakable panels.
The brick deck has two layers averaging one litre per cell. Their horizontal
fracture offsets match through the depth to avoid overhanging step edges. A strength factor
of 1.5 preserves nominal resistance across two layers. Hollow wooden crates
use roughly 10 cm spacing along each board and keep the original thickness.
Both board faces share the same fracture outline. Rendered triangles also
provide collision. Both street-facing parapets use roughly 10 cm displaced
brick cells supported by the deck. The stone end walls, foundations and arches
remain fixed.

Set `rr.AlleysIrregular` to 0 (original grid), 1 (displaced grid throughout),
or 2 (3D Voronoi on the deck with displaced parapets and wooden boards),
then run `ERBlockRegenerate`. Enable `rr.AlleysFractureStats 1` for the latest
synchronous update and `stat unit` for frame timing. The AlleyGalleria test
logs ER_FRACTURE_SAMPLE for a 30 cm radius opening. Discard warmup trial 0.

### Measured graph and district variants

`scripts/alleys_routes.py` starts each candidate from the measured surface report.
It keeps the two crossing levels separate, finds two bundles of alternative
paths out of the lower surface and edits their secondary routes. The measured
surface samples remain reference data. The layout adapter projects these bundles
onto paired districts around the crossing. Other measured regions are retained
in the graph but their footprints are not reconstructed by this adapter.

Use `--full-map --seed N` with the pilot script for a repeatable offline preview.
The output includes the edited graph, district decisions and a half-turn OBJ.
The OBJ covers the base layout. Unreal adds the compact offsets, detailed
stairs, props and rooftop routes. These details belong to the explicit Galleria preview.

Generation rejects disconnected graphs, new terminal nodes, unpaired changes,
missing market exits, excessive slopes and long blind extensions of road pieces.
Floor contact checks approximate widths and elevations before props and walls.
They cannot establish full character traversal or match balance. Run
`python3 scripts/tests/test_alleys_routes.py` and the Unreal traversal test below.

To regenerate the recipe from the local surface report, run
`python3 scripts/generate-alleys-surface-pilot.py --full-map --district-graph galleria --runtime-recipe Config/AlleysGalleria.json <surface-report.json> <export-folder>`.

The earlier graph blockout is available through the development URL
`?AlleysGraphLayout=1`. Its characterized input in `Config/AlleysBlockout.json`
contains 23 regions and 27 links, with ramps on open links and paired treads
in covered passages.

Run `EclipseRecoil.Maps.TacticalPlan.AlleyGraphLayout` to check spawn screening,
route support and walking up and down the ramps and flights in the earlier graph blockout.
The development URL `?AlleysStreetLayout=1` selects the separate curved-street prototype.

After a successful generation, the static blockout is written as a Z-up OBJ
in metres to `Saved/Exports/Alleys/alleys-blockout.obj`, with a companion MTL
for preview colours. From the Mac workspace, run `scripts/export-alleys-obj.command`
to generate and validate it without a game window. The export contains ground,
walls, roofs, ramps and stairs. Destructible cells and game textures stay in Unreal.

Pass 1, 2 or 3 to the export command to generate one of the preview placements
in `Config/AlleysVariants`. They share the base graph and write to separate
`variant-*` export folders. In these previews, return walls frame both mouths of
the staggered junction. Their OBJ objects have the `Junction_10` prefix. The
preview recipes also use sampled lower clearances for the two roofed sections.


### Reference surface analysis

Run `python3 scripts/extract-alleys-surface-graph.py <reference.obj-or-zip> <output.json>`
to measure a local reference independently of the blockout. The report retains
floor samples, sampled boundary segments, overhead clearance, and the two
endpoints of each traversable contact. Shared XY footprints at different
heights are recorded as overlap patches with separate surface IDs. Height bands
provide provisional surface segmentation. The report supplies geometric
evidence for the graph and does not infer doors or classify stair flights.

### Experimental plan archive

The 4v4 layouts are available through the development URLs below.

| Entry | Seed | Layout |
| --- | --- | --- |
| 1 | 289 | Two approaches around a held middle and short chokes |
| 2 | 653 | A direct middle street and cross connections |
| 3 | 221 | A plaza with two flank forks |
| 4 | 615 | Two raised rooms with four ladders |
| 5 | 308 | Two plazas on a network with three independent approaches and covered connectors |

The shortlist uses grammar 2 for Alleys at 4v4, half-turn symmetry and the corridor builder.
It weights the Map Lab graph score and resemblance to the Dust2 radar equally. The search
evaluated game seeds 0–767 and tried the AttachVantage rewrite (gene seeds 0–4) on the top
220 to include an elevated variant.

Run `python3 scripts/measure-alley-reference.py /path/to/de_dust2-cs-map.zip` to measure the
private OBJ. On a 16-unit XY lattice it selects the lowest upward face with 72 units of
headroom, measures the shorter enclosed axial span at eye level (56 units) and keeps samples
near its centre. P10, median and P90 widths are 224, 463 and 859 OBJ units. The median
inclination among samples sloped at least 3° is 14°. These are geometric samples, including
some roofs and courtyards, without spawn reachability or calibrated physical units.

The archive uses the approximately 2:1 median-to-narrow width ratio in its fixed area
budget. Nominal street/alley widths are 10.4/5 m in ground districts and 8/3.6 m in the
raised district. Covered passages stay at kit width. The longest eligible straight run
on the widest non-base approach and its half-turn mate have a graded floor. Their approach
grades rise at up to 25% (14°), level out at up to 1.35 m, and return to grade at junctions
and shop thresholds. Routes use the collision height field. A raised-room doorway marks its adjoining choke and keeps the ladder shaft clear.

Dust2's OBJ has 13.3% of its vertical face area more than 5° off the horizontal map axes.
By area, the 10th and 50th percentile deviations of those faces are 15° and 45°. The other archive
entries use tapered 15° street fronts and cut exposed corners at 45°. Angled volumes and the closed
footprints agree when measuring walkable area. Approaches bend into the space opened at a
junction, and patrols follow those same ways. The underlying tactical plan and its half-turn
pairing still determine which districts connect.

Run `EclipseRecoil.Maps.TacticalPlan.OfflineAlleys` to check the five built signatures,
spawn screening, conformance, street support, oblique frontages and approaches, and ladder traversal. It also checks collision on the
raised and recessed streets and walks the preview stairs in both directions. Its geometry exports
are in `Saved/Testing/MapLab/OfflineAlleys`.
For a physical report, launch the Alleys level standalone with `?AlleysArchive=1` through
`?AlleysArchive=5` and `-ERMapPlayability=ReportOnly`.

### Regular districts

Original seeded districts informed by a user minimap and *Making of Dust 2*. Generates 2–4 main
approaches, winding streets, plazas, and 0–2 central walls with 2–4 arches. Separators have narrow firing slits below a walkable crown. Access is paired at the lateral
ends through 6m annex roofs, with separate ground-to-roof and roof-to-crown ladders;
aprons are reserved before lot partitioning. The 3v3 and 4v4 profiles extend house lots into the center,
use smaller market courts, staggered central approaches and a paired 3m cross alley with
seeded elbows instead of the open central square. Unequal lot divisions vary house frontages.
Market courts stay open at ground level.
Short elevated decks span the gap between roof edges; exterior stair landings meet the roof slab at its edge. Flat covers use square paving with visible joints. Some elevated decks use destructible timber. Team bases stand on sand terraces at +1.8m. Gameplay profiles reserve opaque masonry spawn
screens inside the base courts, with the starts behind them and lateral dogleg exits.

For 3v3 and 4v4, the original match seed selects one Dust II, one Mirage and one Monastery
per aligned group of three unsigned seeds. A candidate retry preserves the family.
Dust II has two main streets: a low side with fewer bends and a raised side that reaches
toward +1.45m, plus a longitudinal underground route. Dust Mid has opposing fixed timber leaves framing
the cross-alley junction. Long has two offset timber gates and a walled vestibule.
Masonry lintels cap the Mid and Long openings. The traversals
are paired across the arena. Generation checks the Mid view and screens both spawn banks,
including secondary starts, from the door passages. Mirage has a low middle street,
two raised side streets reaching toward +1.95m and a transverse underground route.
In 3v3 each half has a window room at +1.8m facing across mid. Before the visible crossing,
a covered stair leads to a landing. One branch turns behind a masonry screen into the
window room and another joins the raised side street at walking level. The seed sets the crossing depth.
Layout and world checks sample the window aperture, the approaches to both connectors,
and the spawn slots from each window and landing.
Monastery has three surface approaches and paired cross alleys around a central raised
cloister. At +2.2m its open-sided pavilion shelters the middle crossing. The two lower
side streets bypass the court. In 3v3, an L-shaped portico on each side shelters
the walk from its entrance to a fork. The fork opens onto the court, a side
alley and stairs to the portico roof, 3m above the court. A second flight
joins each roof to the transverse alley. A low parapet faces the cloister
crossing, while the taller returns screen the approaches and spawn banks.
The height field blends into the house foundations and
the spawn terraces, so actual street heights vary. The area target is 1,000m² per player.

- `Town.ProceduralHouses`: native lime-coloured brick masonry with Brick resistance, 160×240cm doors, flat 15cm slabs, windows, flat
  roofs flush or with 25cm-high, 40cm-wide rims and 180cm gaps. Exterior switchback stairs have solid rear landings to the lot edge so drops land on the stair route. One hollow
  skin per house; floor and roof skins are separate bounded panels, not merged into wall panels.
  Every hollow house has a reserved route to the street, directly or through aligned
  doorways in adjoining houses. Isolated lots retain their roof as solid masonry.
  Ceiling lights on these houses attach to the underside of the destructible roof slab. Cutting away their mount detaches them and clears the fall route.
  Keep parent structure tags and support contacts. Stone is reserved for permanent
  structures and selected cover.
  `setup_alley_lime_brick.py` binds the existing shared lime-coloured finish.
- Lower passage at -3.6m with paired ramps and two breachable brick road sections, over real
  terrain holes, with clear approaches through the market courts. Low cover: masonry 65–90cm, timber crates 110cm. Ground-set masonry anchors its bottom row at the local terrain height.
- Watchtowers 700–900cm with ladders and notched sniper parapets. Their walls, decks and
  parapets are destructible 10cm Brick with ordinary material HP; only ground rows anchor.
  Removing the supporting walls can collapse the deck. Ladder metal remains independently
  grounded. Perimeter, terrain and stair foundations stay permanent. Stair treads retain
  fixed collision even when their finish is shared with destructible roof slabs.

## Verify

`EclipseRecoil.Maps.TacticalPlan.AlleyGalleria` checks spawn collision, blocks a standing capsule at exterior edges, checks visibility between street and plaza, opens both parapets down to the fixed stone, removes the doors and checks strap support, and walks the four market routes, both levels of the crossing, both stepped galleries, both terrace access routes in both directions. It also crosses a 15 cm broken deck edge from 16 directions.

`EclipseRecoil.Maps.TeamSizingPhysics` checks standing capsule traversal of all six Dust thresholds in both directions. Map generation also checks the Mid sightline to the junction and both teams’ starts against the spawned collision. Use `-ERMapPlanTemplates=MiddleEasternAlleys -ERMapPlanTeamSize=3 -ERMapPhysicsSeeds=1,4,6,10,14,16,18,21,26,28` for ten Dust layouts, or repeat with team size 4. The Alleys gallery from `scripts/preview-map-sizing.py` includes a Mid and Long detail for each Dust plan.

For Mirage 3v3 run the same physics test with `-ERMapPhysicsSeeds=0,3,8,9,13,15,20,23,25,27`.
It also checks standing capsule clearance and continuous support to both the window and the flank.
Native plan exports include these routes and the mid sightline.

For Monastery 3v3 use `-ERMapPhysicsSeeds=2,5,7,11,12,17,19,22,24,29`.
The test sweeps a standing capsule along the porticos, their exits and both
stair flights and samples the supporting floor. It traces from both lookouts
to the cloister crossing, checks overhead cover up to each fork and tests
the covered approaches and all starts from positions across both roofs.
The preview shows the ground-level choices and the roof routes at the same scale.

`test-dust-template.py` (`--architecture`, `--render`, `--network`, `--plans`, `--passage`, `--modules`). Native: `EclipseRecoil.Destruction.MiddleEastern*`. The architecture test settles a character on the intact roof, opens the slab and checks that the character falls and lands inside. The brick tower test compares both support evaluators on the intact district, then cuts the tower walls and checks that the deck collapses.
