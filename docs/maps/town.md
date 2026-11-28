# Town

**Code:** `ERUrbanTown.cpp`, `ERPlannedTown.cpp`, `FERUrbanTownRecipe` in `ERMapTemplate.h`,
`scripts/setup_town.py`, `ERUrbanTownProbe.cpp`.

`DA_Town` / `L_Town` is an original urban layout inspired by the supplied Chinatown
overhead reference. The open-air ring bends around angled facades, recesses and
projecting closed lots. Compact layouts have one broad, stepped building mass per
half, with paired closed service buildings that split the corner courts into
staggered lanes. Larger layouts add more parcels. A bent covered passage joins the wings,
with outdoor courts in their recesses. Doors sit on different axes and deeper
wings add a third room, creating successive turns through the complex. Screened
spawn pockets sit at opposite ends of the ring. Each primary bank reserves two dogleg exits around
its screen. The perimeter bypass is 2.4m wide, leaving space for opposing standing player traffic;
the other bypass reaches the transverse street independently. Initial spawn occlusion remains mandatory.

At every team size from 1v1 to 16v16, each aligned seed pair contains one Chinatown and one Inferno layout. Chinatown has
a roofed central arcade, through-shops and paired open markets with staggered counters.
Inferno has open mid, residential through-rooms and a bent outdoor lane through a masonry
arch. The courtyard wall cuts the sightline between the lane mouths. Markets and bent
lanes can sit on either side of the through-shops. Geometry and area
retries keep the family of the match seed. Both layouts retain the two base exits and
the Town net playable-area budget. In 3v3 the inner spawn exit turns 2.2 m before the
front screen so an equipped player can approach head-on from the nearest slot. The
side wall ends 2.9 m short of the front screen to leave room for the diagonal exit.
The outer approach turns 2 m from the boundary before angling into the perimeter bypass.

Compact layouts place the market or bent lane beside the through-building. Larger arenas add rows and parcels. Street fronts are
glazed beside their door or across a doorless recess, in panes of at most 180cm (`Storefront`).
Each shop declares its sales floor, back rooms and court to the
[interior kit](../MAPS.md#shared-rules): groceries with gondola rows, bars, boutiques, agencies
and garages in front, storerooms, kitchens and offices behind. In 3v3, furniture stays at
least 1.9 m from each interior route bend so players can turn with a long rifle raised.
Kerb furniture backs onto the
outer walls of the ring, clear of both spawn corners.

The builder keeps its own circulation on the ground, with 12cm pavement thresholds. One to
three storeys give the blocks height and overhead shelter; exterior walls use the same brick cells on each storey, and upper windows sit on the wall they belong to, stepping
back with the front past the shoulder. The shared [upper levels](../MAPS.md#shared-rules) rule
then opens some of it: a first floor becomes a furnished room behind open windows, a
single-storey roof a terrace, each reached by one wall ladder. Walls, partitions, decks, roofs, awnings and window frames take cell damage. Buildings draw their brick finishes from the shared palette. Roofs remain visible in play
and use the normal minimap roof tag. The builder adds no roof routes, stairs or ladders.
Metal window frames and glazed panels mark the upper facades; metal awnings mark
the ground-floor portals. The ground is flat asphalt. In daylight, ceiling fixtures are restricted to indoor rooms. Outdoor lighting is available at night.

Closed central wings, projecting perimeter lots and triangular corner recesses are
excluded from the intact floor plan. Destruction can breach closed lots. Their clipped polygon/rectangle union is excluded from the measured ground area; sizing
fits the net playable footprint, rather than the outer rectangle. The plan exporter
shows these exclusions in black.

The seed varies bounds, parcel widths, setbacks, courtyard cuts, wing orientation,
masonry and storeys; the area budget adds
blocks and screens for larger teams. Every sampled building and route has a half-turn
mate. The optional mirror mode uses the shared fold. Team sizing changes dimensions
and counts rather than resizing meshes, doors, materials or cells.

The dedicated Town palette reuses existing asphalt, brick, concrete, wood, stone,
metal and glass. The setup owns only `DA_Town`, `DA_Theme_Town` and `L_Town`, keeps a
verified rollback and hashes all other map packages. No reference-game geometry or
new third-party assets are imported.

## Planned family

`FERUrbanTownRecipe::PlannedFamily` adds a third family drawn from a
[tactical plan](../TACTICAL_PLAN.md). It is off in `DA_Town`; turning it on there needs a versioned
setup script and an `AERBlockRoom::Protocol` bump. With it on, a composition seed whose remainder
by three is 2 builds the Planned family and every other seed keeps exactly the layout it has today.

The plan is routed on its grid, and every ground edge and node is carved out of a district of fixed,
indestructible brick mass two or three storeys high. The intact ground plan therefore walks the
planned graph and nothing else:

- streets and alleys at their recipe widths, junctions opening into small squares, the middle as a
  furnished court;
- a covered passage as a roofed corridor with a shop or home inside;
- a choke as a narrow way under a brick lintel;
- a breach as a timber wall across its passage, shot open in play;
- a raised room one storey up in the block between two lanes, with a ladder up from each lane;
- each base as a court with ten starts behind a brick screen and two dogleg exits.

Shops open off the streets into the blocks: a brick front with a door and storefront glass, a
furnished floor up to 10 m deep and, where the block is deeper, an open yard behind it through a
door in the back wall. They are dead ends, so they add floor and places without adding a way.

The grid pitch is the smallest that keeps solid mass between parallel ways and can hold the area
budget; shops are then taken in seeded order until the open ground meets it. Rows are spaced so the
district is a little deeper than wide. A layout fails, and the shared retry loop tries the next
composition, when its arena would exceed 240 m, its open ground misses the budget, a route is
blocked or the walkable ground does not conform to the plan. Secondary spawn pockets keep out of
shops and yards and within a quarter of the way to the opposing starts. The patrol walks to the
opposing base and back along the plan.

## Verify

Compile the editor, then run `scripts/setup_town.py` through Unreal Python.
`python3 scripts/test-town.py` checks 516 seeds, every team size, cell budgets,
physical standing routes, spawn occlusion, damage and regeneration. For the 3v3 families,
`EclipseRecoil.Maps.TeamSizingPhysics` checks the alternative routes, central ceiling,
Banana sightline and every opposing spawn pair in the spawned world. Mid and the midpoint
of each market aisle or Banana bend must also be screened from all starts.
`preview-map-sizing.py --templates Town --team-size 3` exports the family comparison.
`--game` walks an equipped pawn through the interior, street and spawn exits. In
3v3 it also walks both inner exits from the nearest front slot, facing the screen.
On Inferno the host walks every recorded house passage and both Banana lanes.
`--network` adds initial and late localhost clients. During the spawn walks the probe
moves an idle client near the tested exit to the cleared shop entrance. Use `--preset sniper` (or another
loadout) with either walk to check that the host crosses the shop with its primary
weapon equipped. The pawn climbs each generated ladder and reaches the landing using
forward input alone. `--render --offscreen` captures three Metal views.
These are local regression probes, not physical-LAN tests or balance playtests.
The Planned family has its own tests: see [TACTICAL_PLAN.md](../TACTICAL_PLAN.md#verify).
