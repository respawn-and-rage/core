# Middle Eastern Alleys

Shared rules are in [MAPS.md](../MAPS.md).

**Code:** `ERAlleyDistrict.cpp`, `ERAlleyHouseModule.cpp`, `ERAlleyCover.cpp`, `ERAlleyUnderpass.cpp`, `ERAlleyDestruction`, `ERDustTown.cpp`.

`UERMapTemplate::PlannedFamily` is on in the shipped template: every match seed is built from a tactical plan of the
[plan archive](../TACTICAL_PLAN.md#archive) by the
shared [Planned family](town.md#planned-family) builder instead, with this template's theme and the
street area budget (`ERProcedural::PlannedAreaM2`). The families below are what the template builds with the flag off.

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
