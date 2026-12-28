# Central Building

Shared rules are in [MAPS.md](../MAPS.md).

**Code:** `ERCircularCentralBuilding.cpp`, `ERCentralTerrain.cpp`, `ERMapSymmetry.cpp`,
`ERCentralBuilding.cpp`, `ERIndustrialFence`.

The playable ground mirrors teams across Y=0. In seeded 3v3 and 4v4 play each consecutive aligned group of three unsigned match seeds produces one of each family in a shuffled order. Candidate selection and geometry retries keep the same family.

| Family | 3v3 ground budget | Building and circulation |
| --- | ---: | --- |
| Lake | 9,000 m² | Three-storey villa on the west shore, water stairs, dry entrances and outbuildings on the opposite hill. The water footprint is included in the budget. |
| Bank | 5,000 m² | A fixed 3.54 m mesh divider joins the perimeter to the bank and two service buildings on the midline. Each building has a through route. The bank has two storeys and mirrored roof ladders. Some layouts connect the wings with a gallery. |
| Safehouse | 4,000 m² | Elongated lot with a 3.4 m brick wall from both sides of the raised house to the perimeter. The house and a garden stair cross the divider. Each team can climb to the roof on its own side. A four-step platform overlooks the far approach over the roof edge. Some houses have twin L-shaped wings, patios and spiral stairs. |

The 4v4 budgets are four thirds of the 3v3 values. Each family varies the aspect ratio while keeping its footprint. Other team sizes and forced crossing studies use the general sizing rule. In those layouts, open and railing arenas are circular;
the wall layout is an ellipse stretched along the spawn axis, moving both starts farther from the centre while retaining the same area budget. The seed chooses:

- A central building on a raised, flat hilltop, with sloping approaches on every side.
- A building on the west side and a separate hill on the east side. Both teams have
  equivalent approaches to both features. Compact arenas reduce the lateral offset
  to keep the complete building inside the circle.

The seed retains its hill configuration, the building profile (rectangle, H, cross, stepped wings or the 3v3 wing villas), and one of three crossing rules across geometry retries.
Some open lateral-hill layouts flood the west side from a straight shoreline to the
curved perimeter wall. The villa overhangs the water on concrete foundations.
Mirrored water-side stairs lead to ground-floor doors, and dry doors face the
spawn approaches. The basin is 90cm deep with a shallow bank along the shoreline.
The light concrete villa stays within 15 × 22m even on large arenas. Width and
depth vary independently. A solid concrete floor follows the ground-floor plan
and sits 5cm above the outdoor terrain. Main entrances sit on the west-facing
side walls of each half. Every window has destructible clear glass. Ground-floor windows have 110cm sills and concrete mullions at most 55cm apart, so breaking the glazing alone leaves an opening narrower than the player. Upper front bays retain their low sills.

Outside the three families, the villa has two storeys in 1v1, three in 2v2 and 3v3, and four from 4v4 onward. In the four standard profiles a straight stair against the inner west facade on each level connects every storey and reaches the roof when it has a pool. The treads meet the inside face of the west wall. Destructible glass follows the open side of the treads under a continuous sloping metal cap. A separate glass guard protects the open side of the upper floor opening, with both ends open where the stairs continue. At the final landing a glass return closes the drop over the low end. On the pool roof, glass also follows the exposed west edge and any setback beside the exit. The seed chooses which team's side has the low end of the ramp; every floor uses the same direction. The ramp is the sole deliberate exception to the arena's mirror geometry; spawns and exterior approaches remain mirrored. The east wing has full-height walls and 130cm doorways off the hall. The seed chooses the starting plan: two private rooms, two rooms with a connecting doorway, or one long living room with two hall entrances. Storeys cycle through the three plans. Rooms use 10cm destructible drywall partitions with wide openings, destructible timber tables with open space beneath their tops, and low counters without blocking the central passage. Where the approach has room, mirrored exterior flights lead to the recessed first-floor terraces and their doors. Stairs use
20cm risers and 25cm tread depth, and main doors are 240cm wide.

Bank uses the service-room furnishing kit. Other villas declare their lounge beside the entrance, the side room and the second room to the
[interior kit](../MAPS.md#shared-rules) as living rooms, kitchens, bedrooms, dining rooms or
studies; outbuildings become stores, kitchens or offices. The hall spine and stairwell stay clear.

Wing villas occupy 15 × 22 m. The L family pairs two reflected L-shaped wings, with a patio on the east or west depending on the seed. Ground doors connect each wing and the inner rooms through the patio. A first-floor balcony follows two sides of the recess. A 270-degree spiral in each wing connects the storeys, with a 1 m destructible glass pane along the outer edge of each tread. The H family connects the two wings through a ground-floor hall and an upper gallery. Paired doors open onto the west court and a straight stair in each wing reaches the gallery. The side entrances and their paths to the foot of the corresponding stairs are reflected in the same match.

Some central-hill layouts have a single courtyard pool across Y=0. The concrete basin is
210cm deep, with exit stairs at both ends. In divided layouts the wall or railing spans
the pool at the waterline, so a player can walk fully submerged beneath the intact separator.
The water surface has no collision, and wading speed drops to half at 100cm depth.
An immersed camera applies blue-green color grading to the whole scene. See
[gameplay](../GAMEPLAY.md) for drowning and [audio](../AUDIO.md) for underwater sound.
The wall separator on dry ground extends below the local terrain grade to hide its underside.
`setup_pool_water.py` creates the owned translucent water material in Unreal.
Open central-hill layouts without a courtyard pool can have a compact roof pool even in 1v1. Its waterline is flush with the roof, its basin extends 100cm into the slab, and five square treads in a corner of each mirrored half lead from the rim to the floor. The 120cm roof assembly keeps a 300cm interior ceiling under the basin. The interior stairwell extends five treads to the raised roof beside the pool.

- Open: connected ground routes, with no central separator.
- Wall division: 340cm exterior Brick separator, above the default jump and climb
  reach. It stops at the villa facade, leaving the interior free of the divider.
- Railing division: the 100cm concrete plinth and steel module match the outer fence height; the divider stops at the villa facade and meets a small side building at its outer walls.
  A ground route crosses the seam through its two connected rooms.
- The wall division also has paired exterior stairs on the flank, away from
  the main building.

Lateral-hill layouts include 2–4 enterable secondary Brick, Concrete or Wood buildings, with seeded plain, parapet or entrance-canopy profiles. Each has
an open doorway, destructible roof and a level terrain foundation. Fixed ladders on
the side away from the villa reach the roofs, with clear gaps in any parapets.
Timber buildings use timber ladders. Both mirrored ladders on the railing annex face
the same side. The level foundation extends an extra 1.2m on that side to keep
the approach flat as the character moves onto the rungs. Flank routes pass beside them. The shared 1–3 spawn-zone generator retains screened, paired
starts; every opposing start pair is occluded on the intact map.

In 3v3 the match seed also chooses a flank approach. On some central-hill layouts the
outer crossing sits 5.5m farther east. Its approach starts on the opposite side of the
spawn screen from the villa route. A 6m metal canopy in each half meets a villa-facing brick wall. The middle of the passage
screens standing players from the villa’s upper floor and roof. Both ends open onto uncovered ground.
On some lateral-hill layouts the outer pair of houses has two aligned 2m end doors
as well as its villa-facing side door. Players can traverse the building under a roof
or turn into the yard midway. The furnishing pass reserves both routes.

Outdoor cover combines straight walls, L corners, U pockets, staggered block pairs
and deep timber blocks. Seeds vary the number of exterior bands, dimensions, standing/crouching heights, quarter-turn
orientations, Brick/Concrete/Wood materials and placement. Groups within one generation use different materials. Every group has
paired geometry, a level foundation, a clear rear approach and a checked hiding site.
From 4v4 onward, additional groups are sampled on a 16m grid through the larger approaches, with
a bounded area-based count. Their physical dimensions stay unchanged. Foundations keep separation,
and placement reserves the spawn-to-villa and flank routes. On central slopes next to the
entrance path, the level pad stays within the cover clearance so its bank does not
steepen the approach. Rejected sites can leave larger gaps;
route exposure and cover-access reports measure the result rather than assuming a uniform density.
Some straight, L and U covers have mirrored rear firing steps: two 30cm treads and
a 90cm landing with three 20cm rises, reaching a 60cm firing platform. Ground hiding
sites remain clear. Standing capsule support and firing clearance are checked; the
pawn probe walks these flights and fires over their cover.

Terrain is a synchronous collision mesh with a 256-sided circular or elliptical edge and radial
spacing at most 75cm. Spawn and route heights use the same triangles as collision.
The perimeter uses visible concrete plinths and original-height steel fence courses;
there is no rectangular floor underneath or taller invisible perimeter wall.
Team sizing budgets the rounded ground area, excluding upper storeys and roofs.
The level's authored lighting is the sun and skylight. Local lighting comes from
the generated breakable fixtures; `setup_central_building_remove_legacy_lights.py`
removes the obsolete pair of fixed fill lights from older level assets.

`CircularTerrain=false` retains rectangular authored studies and their crossing rules
in `ERCentralBuilding.cpp`: open yard, destructible wall with timber crossings, or
fixed fence crossed through elevated routes. `MapCrossing` can force the three rules for non-shipping authoring probes.

Crossing routes are open polylines. Each segment must have positive finite length
and the entire route must span at least 100 cm along the path. The native PCG
preview loads the seed 42 snapshot and sends `Crossings` directly to the output.
`setup_industrial_pcg_preview.py` records each crossing's length in centimetres as
the constant `PathLength` attribute on its points.

## Verify

Native: `EclipseRecoil.Maps.VillaGroundWindow` breaks all ground-floor panes and sweeps a crouched capsule against the exposed concrete frame.
`EclipseRecoil.Maps.CentralAnnexAccess` walks and climbs from frontal and offset
starts on both sides of the divider in generated 2v2 and 8v8 maps.
`EclipseRecoil.Maps.CircularCentralBuilding`, `EclipseRecoil.Maps.TemplateMirror`,
`EclipseRecoil.Destruction.CentralBuilding*` (rectangular studies).
`preview-map-sizing.py --verify-seeds 512` exports measured plans.
`test-industrial-map.py` (`--game`, `--render --gallery`, `--network`) exercises real
pawn stairs, rifle and blast damage, cover breaches, round regeneration, and initial
plus late client snapshots. `--finish-gallery --offscreen` captures intact Metal rendering.
