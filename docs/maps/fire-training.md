# Fire Training

Shared rules are in [MAPS.md](../MAPS.md).

**Code:** `ERFireTraining.cpp`, `ERFireTrainingTests.cpp`, `ERFireTrainingProbe.cpp`,
`scripts/setup_fire_training_procedural.py`.

`UERMapTemplate::PlannedFamily` is on in the shipped template: every match seed is built from a tactical plan of the
[plan archive](../TACTICAL_PLAN.md#archive) by the
shared [Planned family](town.md#planned-family) builder instead, in its Yards district style, with this
template's theme and the street area budget (`ERProcedural::PlannedAreaM2`). The families below are what the template builds with the flag off.

A procedural training hall with continuous perimeter walls. Visible concrete walls and ceiling slabs provide
matching collision. Width, depth and ceiling height are independent of the retired
warehouse modules; length is always at least 1.12 times width and at most 1.5 times width. Team sizing
retains the common floor-area budget. The hall ceiling retains its collision when the general ceiling display option is disabled.

For 3v3, each aligned pair of match seeds contains one Killhouse-inspired hall
and one Sugarcane-inspired hall. The choice survives geometry retries. Killhouse
has a freestanding central tower with two opposite ladders, four timber posts,
a roofed L-shaped classroom on the left approach and a transverse cargo container
with a low observation wall on the right. The classroom opens onto the outer lane and
the tower approach. An offset concrete screen makes each exit visible from a different
position on the deck. The half-turn repeats both choices for the other team. Sugarcane opens the two loading yards to the standard daylight, sunset and night skyboxes. From each yard a covered fork leads to
an inclined conveyor or a low doorway into the hall. The conveyor joins a gallery
with a short bridge overlooking the gap between two staggered presses. A machine guard
screens the low doorway and the passage behind it from the bridge.
Both families reserve the ground approaches before placing optional rooms and cargo.
Generation and spawned collision check the starts from sampled high routes and
the corners of the tower on the intact map.

- Two protected concrete courts with offset gates, enterable timber barracks,
  3m local roofs and two exterior ladders each. Shared 1–3 spawn zones remain paired
  and every opposing start pair is occluded.
- Outside the two specialized 3v3 families, steel routes vary in width, wall inset, end position and height. H crossings,
  paired inner bridges, an end-linked ring, double doglegs, offset connections and S routes provide six patterns. Rails follow the deck union so junctions remain open.
  Optional paired islands occupy a separate height plane with two ladder accesses.
- Ground timber rooms and corridors include paired interior through-rooms with offset doors, window openings and optional internal returns. Interiors can run along or
  across the hall. Some layouts include paired suites of two connected offices with a
  shared partition, interior window and a route between offset exterior doors. Destructible cargo uses matte ribbed sheets with smooth perimeter frames and seeded oxide red, green or ochre paint. Cargo and denser staggered groups of six cover types fill the ground; only movement and ladder volumes remain reserved.
  Clear routes, full climbing shafts and ladder exit sweeps are reserved before
  furnishing. Ladders are fixed instanced steel and step off at deck level instead of
  overshooting into overhead decks.
- Elevated projection ≤30%, overhead ≤40%, and a connected region open to the ceiling
  ≥45%, measured on the shared 50cm plan raster. Every elevated area has at least
  two independent accesses and checked standing headroom.
- Roof groups are omitted from minimap capture. Bounded attempts end with a safe
  procedural reference composition. White emissive 60cm square ceiling panels share Rooms'
  owned office finish. Up to four breakable panels share a sector fill and contribute
  equally to its brightness. The shared outdoor lighting preset persists across rounds
  as the hall alternates between families. The skylight captures the panorama at runtime
  (see [MAPS.md](../MAPS.md#outdoor-backdrop)).

The warehouse kit, wet concrete and their import sources are retired. The hall uses the Rooms corridor palette for its walls, floor and ceiling. Shared steel derivatives live in the Industrial library.
Geometry uses generated solids, cell constructions
and procedural steel barriers. Legacy kit properties remain readable for serialized
asset compatibility and do not constrain generation.

## Verify

`verify_warehouse_removal.py` checks all production package dependencies and shared palette bindings.
Native: `EclipseRecoil.Destruction.FireTraining*`, `EclipseRecoil.Maps.TeamSizing`,
`EclipseRecoil.Maps.DensityBudgets`, `EclipseRecoil.Maps.SpawnZones`.
`preview-map-sizing.py --templates FireTraining --team-size 3 --seeds 0 1 --verify-seeds 30`
exports paired floor and upper plans. For the full gallery pass seeds 0 through 29.
`TeamSizingPhysics` sweeps the standing routes, checks the high deck support
and tests spawn occlusion against visibility and projectile collision. On Killhouse it
also checks the covered classroom approach, the view from the low wall to mid,
spawn screening from the wall, and separate views of the two exits from the tower.
On Sugarcane it checks the roof and sightlines at both forks, the exposed sky above
the conveyors, the view from the bridge to the press gap, occlusion of both low
returns and screening of the starts. A character ascends and descends each conveyor.
The plan details draw sightlines measured on the spawned geometry.
`test-fire-training.py` (`--game`, `--render`, `--network`, `--team-size 3`) checks real ladder movement,
closed-shell collision, material rendering, regeneration and initial/late snapshots.
