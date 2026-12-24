# Maps

`ERMapCatalog` is the single menu, travel, rotation and rotation-settings catalog. Only production
entries expose rotation toggles; a Town-only pool remains Town-only. All maps cook through
`MapsToCook` in `Config/DefaultGame.ini`.

| ID | Level | Recipe | Rotation |
| --- | --- | --- | --- |
| `central_building` | `L_CentralBuilding` | `DA_CentralBuilding` | yes |
| `middle_eastern_alleys` | `L_MiddleEasternAlleys` | `DA_MiddleEasternAlleys` | yes |
| `fire_training` | `L_FireTraining` | `DA_FireTraining` | yes |
| `village` | `L_Village` | `DA_Village` | yes |
| `town` | `L_Town` | `DA_Town` | yes |
| `rocky` | `L_Rocky` | `DA_Rocky` | yes |
| `ruins` | `L_Ruins` | `DA_Ruins` | yes |
| `wall` | `L_Wall` | `DA_Wall` | yes |
| `twbb` | `L_Twbb` | `DA_Twbb` | yes |
| `city` | `L_City` | `DA_City` | yes |
| `little_town` | `L_LittleTown` | `DA_LittleTown` | yes |
| `ramelle` | `L_Ramelle` | `DA_Ramelle` | yes |
| `turnpike` | `L_Turnpike` | `DA_Turnpike` | yes |
| `depot` | `L_Depot` | fixed reference | offline only |

Recipes live in `Art/MapTemplates`. Reproduce a layout with
`/Game/EclipseRecoil/Maps/<Level>?MapSeed=42`, or `ERMapGenerate <seed>` on authority.

**Code:** `ERSpawnZones.cpp`, `ERLayoutSolids.h`, `ERMapCatalog`, `ERMapTemplate.h`, `ERProceduralConfig.h`, `ERProceduralMap`, `ERMapSizing.cpp`, `ERMapTheme.h`, `ERInteriors.cpp`, `EROpenGround.cpp`.

## Design goals

A template earns its geometry: every piece should give a route, a sight line to break or cover to
fight from. Fill is not a goal.

- **Readable places.** A room reads as a shop, a kitchen or a depot, a street as a street. Places
  give callouts, and their furniture is the cover.
- **Several routes, a contested middle.** At least two independent ways between bases, a lateral
  route, and a centre worth holding. See [PROCEDURAL_MAP_PLAYABILITY.md](PROCEDURAL_MAP_PLAYABILITY.md).
- **Mixed fighting distances.** Long lines are broken by tall pieces; low pieces give cover to
  crouch behind and shoot over. No route crosses open ground without a way to cover.
- **Comparable time to contact.** Size follows the walk between bases, not the floor area alone.
- **Symmetry.** Pair structures and routes unless a district has a distinct street outline
  or a single landmark. Opposing starts always stay paired and screened.
- **Earned vantage.** A strong position is reached by a way that has to be found: a ladder
  inside a house, a hatch, a firing step behind a wall, an entrance that opens only when its
  boards are broken. Never a tower in plain sight with its ladder facing the fight.
- **No bare ground.** Wide flat floor with a few scattered obstacles is a defect. Open floor is
  taken by structures that give rooms, enclosures and height, not by more obstacles.
- **More than one level.** A fight has a floor above or below it: an upper room behind windows,
  a roof, a terrace, a lower passage. Each level is reached by its own climb.
- **Variety between seeds.** A seed should change the layout as well as its dimensions: streets,
  openings, blocks and landmarks move or change number. Jitter on one plan is not variety.
- **General rules first.** A rule that makes maps play better belongs in a shared pass that reads
  only common layout data, so every template, present or future, inherits it.

Owner-supplied plans and map archives inform the traits below. The builders generate their own
geometry. Source maps, scripts and textures stay outside the project.

| Template | References | Traits to reach |
| --- | --- | --- |
| Central Building | Lake, Safehouse, Bank | Three equal-weight small-team families with a waterfront villa, a central bank with service access, or a raised house in a narrow garden. |
| Town | Chinatown and Inferno (1v1–16v16) | A street ring around building masses, passages through them, narrow side alleys, upper rooms and roofs over the street, small courts. |
| Village | Shoots, St. Marc | Long multi-storey timber blocks facing a central lane, or separate houses and sheds around a yard; side lanes and corner shacks. |
| Alleys | District graph | Paired streets, stacked plazas and stair halls. Profiles from 2v2 through 8v8 add outer districts and upper connections. |
| [Ruins](maps/ruins.md) | Aztec, Ancient, Anubis | Winding passages around four to eight enclosed ruins, recessed flanks and one or two low bridges above a walkable canal. |
| [Wall](maps/wall.md) | The Wall, The Wall 2 | Slotted central wall, separate flank corridors and destructible brick towers. |
| [Twbb](maps/twbb.md) | Supplied industrial arena references | Covered L-shaped galleries, graded flanks with undercroft links, and a raised central terrace. |
| [City](maps/city.md) | ut4_city | T junction, recessed loading yard, staggered shop fronts, trucks and linked warehouse roofs. |
| [Little Town](maps/little-town.md) | ut_little_town | Covered market, gardens, pitched houses and linked terraces above the stalls. |
| [Ramelle](maps/ramelle.md) | su_ramelle_a5 | Two climbable belfries on opposite banks, covered bridges, church squares and quayside terraces. |
| [Turnpike](maps/turnpike.md) | ut4_turnpike_z | Offset factory wings, station, railway, upper office galleries and raised freight docks. |
| Rocky | Lunacy | Circular rock field divided by a climbable crest, two tunnels and small lunar outposts. |

## Shared rules

- `ERProcedural::Build` is deterministic from the replicated seed and validates before
  committing; invalid layouts are rejected atomically. Each peer repeats the same bounded
  attempts (16, or 1024 for alleys), and the attempt index enters the digest.
- **Paired symmetry.** Ramelle uses a half-turn for both banks, including its church towers,
  bridge approaches and recessed street fronts. City, Little Town and Turnpike use asymmetric street plans
  with paired starts. Their builders declare each unique building and route explicitly.
  For paired layouts, sample one half, then apply the recipe’s half-turn or reflection
  across Y=0 to geometry, spawns and collision. `EERTemplateSymmetry::Mirror` is available
  to builders that support reflection. Specialized generators fold their canonical construction at the axis,
  reflecting cell grids with positive unit scale and reversing skin winding and openings.
  Oblique cell seams are rejected atomically; imported members stay whole and are
  paired by reflection without being resized. Teams never
  roll independently. Symmetry is not a claim of balance.
- **Seeded plans.** `ERProcedural::PlanChoice` picks a discrete plan and gives each aligned group of
  seeds every plan once. Keep it on `PlanSeed`, the match seed, so composition retries preserve it.
  `SwapLayoutSides` then mirrors a finished box-built layout left to right (urban districts, Town,
  Alleys Classic, Wall and Twbb). It must cover every positional field those builders fill, and
  tests must read the hand of the plan from the layout instead of assuming a side.
- **No initial spawn exposure:** every opposing start pair must have blocked visibility and
  direct projectile lines on the intact map, at every supported size and seed. The common
  gameplay builder requires opaque known-solid cover, then authority checks real collision
  before publishing an epoch or allowing players in. Candidate selection is optional; this
  rule is not. Exhausted retries fail closed. Destruction may open lines later.
- Walkable decks, roofs and treads use solid surfaces with matching visible and collision
  geometry. Detailed art never provides a walkable surface.
- Use `UERMapMeshComponent` for generated surfaces with triangle collision. In the editor
  it keys the Chaos cache by the actual collision data so different terrain heights,
  triangulations and breach shapes stay distinct across regenerations.
- Protect exposed stair landings and switchbacks with approximately 1 m high guards.
  Leave the stair mouth and any continuation open. Keep at least 1 m of usable width
  through passages. Shared furniture and Alleys crate placement reject gaps between
  15 cm and 1 m, allowing tight construction seams. Spawn screens reserve a 1 m
  corridor along protected routes, including stairs, and on pocket exits.
- **Few, large pieces.** Every destructible panel is at least one draw call and one collision
  body. Build floors, walls and covers from the largest panels the design allows (a run of
  planks is one board; split only around openings and wells). Small repeated details such as
  ladder rails and rungs are fixed instanced metal, never cell panels; join small brick or timber
  members with `JoinPieces` so they break as one panel. Check `panels=` and
  `chunks=` in `ER_BLOCK_GENERATED` when a template changes.
- **Brick and timber always break.** A builder may lay them as plain fixed boxes: the shared pass
  converts them (see [DESTRUCTION.md](DESTRUCTION.md)). What must never open, such as street fronts
  and perimeter walls, uses Stone, Concrete or Metal, also for its flush trim and shutters. Do not
  hang fixed pieces on a brick or timber wall: they would float once it falls.
- All peers rebuild the same layout behind the loading gate. See [DESTRUCTION.md](DESTRUCTION.md).
- Gameplay generation distributes the existing player slots over 1–3 paired spawn zones.
  The seed requests the count; up to seven valid compositions (geometry-rejected attempts do
  not count) look for it, stopping once two in a row hold no more zones than the best, and the
  best fit may keep fewer where the map has no safe space. Secondary zones sit at least 10m apart, in screened brick pockets beside existing
  standing routes, with checked rear exits. They stand at most `SpawnPocketReach` of the way
  towards the opposing starts (35% unless the builder sets less) and outside the layout's
  `SpawnPocketExcluded` boxes. A pocket is 4×3m with starts 130cm apart where the
  site has room, otherwise 2.8×2.4m with starts 90cm apart. Pre-physics pocket and exit checks
  apply the standing-capsule margin in world axes, so decks and beams overhead count.
  The primary zone retains its original start.
  Existing standing routes and cover entry paths remain clear of the new screens.
  Every opposing pair stays screened. Real standing, support and exit collision checks
  run before readiness. Zone count is independent of player slots and capacity.
- **Open ground.** `ERProcedural::EnrichOpenGround` runs on every accepted, unsealed layout before
  the interiors, and needs nothing from the builder. It rasters the arena at 1m, blocks the
  boundary, exclusions, water, base courts, declared house footprints and every solid, keeps lanes
  along recorded routes (170cm), starts and pockets (7m), cover entries and ladders, and measures
  how far each open cell is from the nearest solid. While a cell on the sampled half is at least
  4m clear, it builds there and at the mate position, facing the middle of the arena: a
  **lookout** (one-room house with an internal ladder through a roof hatch,
  at least 18m from every start). The first pair is open. Later pairs may have
  boarded doors. Some open lookouts have a side exit around a corner.
  A **compound** has 2m walls around a yard with either a boarded rear gate or
  two open gates separated by a short wall. Three 20cm rises lead to a raised step.
  Both types of through passage reserve the full walk for the furniture pass
  and require suitable ground at both ends on each half. Other options include
  a **terrace** (fixed 140cm platform, at least 12m from every
  start: seven 20cm rises at the back, a 1 m guard at the stair landing, a 90cm parapet with a gap in front, and two timber crates
  of 45 and 95cm on the flank that can be jumped, or shot away), **boulders**, or a **cover
  group**. At most two pairs of each large kind, three of boulders, the one built least going
  first, and 2–10 pairs in all by arena area. Boulders are three rocks side by side with flat tops
  50, 100 and 150 or 215cm above the ground, each a hop above the last, so the lower large rock
  can be climbed. They are a kind of their own on natural ground (a template with terrain and no
  houses), replace two cover groups in ten between houses on terrain, and never appear on flat
  built ground. A rock follows the ground under it, so it needs no plinth. `FERLayoutBoulder` is a
  generated faceted ellipsoid (`ERBoulders.cpp`), fixed and indestructible: its world mesh is its
  collision, and layout queries see a pawn box around it and a smaller sight box inside it. Its
  finish is bare rock from the shared catalog, `GroundCracked01` on sand and `RocksMossy01`
  elsewhere. On graded terrain a structure stands on its own plinth with its doorway on the uphill
  side, a compound yard gets a level slab, and a ladder stands on that finished floor; lookouts
  accept 90cm of fall, cover 30cm, compounds 20cm, terraces 10cm. Houses and yards are declared to
  the interior kit. The same pass then cuts **boarded breaches**: a 110cm gap through a builder's
  ground-level Brick or Concrete wall at least 4m long (never a district tower's: a board would carry
  its deck once the thin walls fall), closed by timber boards, where both sides
  are standing floor within 3m of a recorded route, 15m from every start and 12m from another
  breach; 1–4 pairs by area, each with its mate gap in the mate wall. A gap is kept only if the
  open hole, without its boards, still leaves every opposing pair of starts screened. Breaking the
  boards joins two ways the intact map keeps apart, which is how dense templates get their hidden
  routes. Last it opens **upper levels**: a group of touching roof-tagged fixed slabs 2.5–4.5m
  above the ground, at least 20m² and reached by no ladder, stair or route, gets a metal ladder up
  a solid stretch of its wall, beside a recorded route and off it where it can, 12m from every
  start. Under open sky that is roof access. Under a ceiling it is an upper room: `CarveFixed`
  cuts a 110×210cm doorway at the head of the ladder through the fixed boxes in the way. Both ladders in the pair must have standing clearance from the climb line
  through to the landing at the top of the transition. Every
  glazed plate on the level's walls is cut open as a window, leaving the plate behind it as the
  frame. A window or a roof that a start could see stays closed. Upper rooms are declared to the
  interior kit; 1–3 pairs by area. A builder gets this by tagging its slabs `Roof` and marking
  windows with thin Glass plates. Names land in `FeatureNames` as `Ground.*`, and each run logs
  one `ER_OPEN_GROUND` line with what it built and why spots were rejected. `ERProcedural::Build`
  rechecks spawn occlusion after the pass and keeps the plain plan if it would be lost
  (`ER_OPEN_GROUND_REVERTED`), then logs the cost of both shared passes as `ER_SHARED_PASSES`. The pass appends pieces and moves the remainders of any fixed box
  it cuts to the end:
  `GroundPanelStart`, `GroundFixedStart` and `GroundLadderStart` mark where the builder's own
  construction ends, so a template's tests judge its materials, counts and exact pairing up to
  those indices.
- **Interiors.** A builder declares its rooms, courts and street edges as `FERLayoutInterior`
  (`AddInteriorPair`). `ERProcedural::FurnishInteriors` runs once on the accepted layout, after
  spawn zones and before the palette, and fills each with a room program from the shared kit:
  backed pieces along the usable walls, free-standing pieces on a row lattice or scattered.
  It only adds solids. Every recorded route keeps a 90cm half-width, doors 130cm, starts 120cm,
  and free-standing pieces a 110cm aisle on every side, so a furnished room stays connected.
  Timber pieces are destructible cells; lockers, fridges, dumpsters and stall canopies are fixed
  instanced metal. Mates share a room type and budget; half of the pairs repeat the arrangement
  and one in four swaps the second room's type within its family. Furnishing stops on a pair
  boundary inside the panel and cell budgets, and `Interior.<Program>` lands in `FeatureNames`.
  Both shared passes draw on `ERProcedural::SharedCellRoom`: what the builder left of the dense
  cell limit, or a fixed allowance on skinned templates, whose shells are stored sparsely.
- Rounds advance the seed before respawn. Menu sessions use fresh seeds.
- Cosmetic rolls use a separate stream and never consume geometry RNG.

## Outdoor backdrop

When an offline, hosted or dedicated match loads Central Building, Alleys, Fire Training, Village, Town,
Rocky, Ruins, Wall, Twbb, City, Little Town, Ramelle, Turnpike or Depot with a random sky,
it chooses standard daylight (58%), sunset (28%) or night (14%),
then picks a panorama from that group. The authority draws once per map load using
the random tail of a fresh GUID, independently of the layout seed and map identity.
The choice replicates to joining clients
and persists through arena regeneration. Standard lighting uses the authored lights and the full Atmospheric
Skybox palette. Sunset picks a FreeStylized panorama, with warm direct light at
19.25° elevation, cool skylight and a dedicated fill for the first-person rig.
Checkouts without those textures fall back to the Atmospheric Skybox sunset palette.
Play Offline shows Map size (2v2 through 8v8) for every map. Procedural maps
use it for generation. Depot has a fixed layout. Bot counts are independent.

Play Offline offers a named sky picker with previews for outdoor maps. It has 15
standard panoramas, six sunset panoramas and four night panoramas. Every sunset uses the same 19.25°
lighting and rotates the panorama to align its sun or brightest opening in azimuth.
Central Building also exposes its three crossing variants.
Each panorama rotates toward the strongest directional light using an approximate sun azimuth.
Overcast images use their brightest opening. The backdrop uses
one unlit texture (2048px for standard skies, 4096px for sunset and night) and a flat ground
plane below the playable terrain.
Village and variants with a grass ground use a dedicated horizon finish with the shared grass texture.
The sky is visible in real-time Skylight captures. Night disables the level sun,
reduces skylight and adds six perimeter steel poles on the outdoor arenas other than Fire Training. Each square panel has four
breakable lenses powering a broad, shadowless fill in its own sector. Each broken
lens removes a quarter of that fill. Ceiling fixtures on outdoor maps also use
local fill at night. A severed pole
collapses through the cell support graph and its bank goes dark. Night uses reduced
exposure and a dim fill that remains on presets without global illumination.

Fire Training groups
them in sectors of up to 2×2 panels. Each group uses broad, shadowless fill whose
intensity follows the fraction of panels still working. The fill fades at sector
edges. If the backdrop is unavailable, Fire Training uses a low ambient minimum
(`er.InteriorKeyLux`, `er.InteriorFillLux`, `er.InteriorBounceLux`).
`er.InteriorLights 0` disables the ambient minimum. Only cell masks replicate damage to the
fixtures. Dedicated servers build the same collision without render emitters.

`setup_outdoor_backdrops.py` creates the private art derivatives in Unreal and
`setup_outdoor_sunsets.py` imports the sunset and night textures and menu previews from the maps bundle.
`setup_outdoor_sky_capture.py` updates the sky material flag and `setup_outdoor_sky_yaw.py` adds the yaw parameter in existing installations. Verify
with the Metal galleries for Central Building and Village, and compare the
`ER_OUTDOOR_BACKDROP` log across seeds and peers.

## Team sizing

`Map.ExpectedTeamSize` (1..16) budgets **1000m² per expected player on open ground**:
`target area = team size × 2000m² × AreaDensity`, never below 2000m², **±10% of area**, not per
axis. `ERProcedural::AreaDensity` is 1 for Central Building, Village, Fire Training and Rocky,
0.7 for Town, Ruins and Ramelle, 0.65 for Alleys, Twbb, City and Turnpike, 0.55 for Little Town
and 0.5 for Wall. `TargetAreaM2` is the only place that knows the budget.
Upper floors, roofs and
lower passages do not count. Central Building counts
the circular or elliptical footprint (`PlayableAreaM2`). Its [three small-team families](maps/central-building.md) set explicit budgets for 3v3 and 4v4. Ruins measures its floor strips around closed courtyards and perimeter recesses. Town subtracts
the exact union of inaccessible central wings and polygonal perimeter recesses from its envelope.
Twbb measures its chamfered floor strips from court to court. City, Little Town, Ramelle and
Turnpike sum the projected areas between street fronts, excluding the recessed lots.
Rocky subtracts solid ridge outcrops, spawn screens and tall rock cover from its circular footprint.
No saturation at 8.

`ERMapSizing.cpp` configures transient recipe copies: structural counts, spacing and bounds.
It never scales characters, portals, stairs, ladders, kit meshes, material thickness or cells.
Zero keeps geometry-only authored editor studies, not gameplay approval. Hosted games always
apply the server’s positive team-size rule and mandatory spawn validation. The size travels
in the protocol descriptor.
When starting from a lobby, the server uses half the human roster rounded up, capped
at 16 per team. The budget stays fixed across rotation. Direct map launches use
`Map.ExpectedTeamSize`. Admission, capacity and bot counts are independent of sizing.

```sh
python3 scripts/preview-map-sizing.py --team-size 2 --seeds 42 73 7919 --verify-seeds 512
```

Plans land in `Saved/Testing/MapPlans/<N>v<N>/`, with metres, actual area, target and
deviation. They are technical plans, not renders. `--playability` overlays the tactical graph:
see [PROCEDURAL_MAP_PLAYABILITY.md](PROCEDURAL_MAP_PLAYABILITY.md).

## Palettes

All production templates share `Art/SharedMaterials/DA_SharedMapSurfaces`, with the
Twinmotion finishes used by the themes or cell fallbacks listed in `scripts/shared_material_catalog.py`.
Each template binds its own
`DA_Theme_<Name>` (`ThemeLibrary`) with a selection suited to the place. **A finish always shows the physical material:** every
`EERBlockMaterial` row has its own
recognizable surface, so what a block looks like is how it behaves. Palettes never change
geometry, physics, calibration or damage, and their identity enters the digest.

| Template | Palette | Character | Ground |
| --- | --- | --- | --- |
| Central Building | Urban | light concrete villa with clear glazing and steel upper decks | asphalt, grass or snow, from the seed |
| Alleys | Stone | lime-coloured brick houses and stone perimeter | desert sand |
| Fire Training | Warehouse | concrete courts and through-rooms, with open loading yards on Sugarcane 3v3 | dry light concrete |
| Village | Jungle | timber and corrugated sheet cladding | jungle ground |
| [Town](maps/town.md) | Town | urban street loop, ground-floor through-shops, closed upper storeys | asphalt or pavers |
| [Ruins](maps/ruins.md) | Ruins | stepped masonry, weathered blockwork, timber bridges and mossy canal stones | grass or forest litter |
| [City](maps/city.md) | City | painted brick, poured concrete and tinted glass | road asphalt |
| [Little Town](maps/little-town.md) | LittleTown | white plaster, brick roofs and timber | herringbone paving |
| [Ramelle](maps/ramelle.md) | Ramelle | rough brick, old stone and weathered planks | gravel |
| [Turnpike](maps/turnpike.md) | Turnpike | blockwork, concrete and ribbed metal | asphalt |
| [Rocky](maps/rocky.md) | Rocky | offset stone ridges, rock outcrops and matte metal outposts | exposed bedrock |

Roles stay separate so structures read at distance: shell sheets, structural steel, galvanized
ladders, decks and painted cargo. `CargoSteel` replaces supplied container paint; the Jungle
palette replaces imported building skins and cladding too. Alley house walls follow their
physical material and slabs use `Floor`. `DeckSteel` uses matte 150 cm metal panels on thin Metal slabs.
Fire Training cargo uses matte ribbed `AluminiumSiding02`. Other cargo uses `LightMetalFlakePaint`; `CortenSteel01` and `AluminiumSiding04` remain available
in the shared catalog for oxidized and ribbed finishes.
Village has no exterior trees. Fire Training uses an owned unlit white
emissive finish on square 60cm ceiling panels. The outdoor backdrop, light panels
and water surfaces are exceptions to the shared finish catalog. Characters,
weapons and combat effects are separate systems.

Both recipes and theme libraries require the shared catalog. Missing catalog references,
foreign palette finishes and legacy cargo preservation reject generation before publishing
any layout. The shared catalog identity/revision enters the replicated layout digest.
`setup_shared_material_library.py` owns the derivatives, bindings and seven debris/cell
fallback surfaces. It verifies rollback and protected hashes and rejects dependency leaks
back to the unversioned pack download. Supplied originals remain immutable. Rebuilding older
palettes cannot silently introduce non-catalog finishes: the runtime rejects them.
`setup_retire_unused_shared_finishes.py` applies the catalog reduction to installed projects
with `ER_RETIRE_SHARED_FINISHES=detach`, then `verify` and `prune` in separate Unreal sessions.

The shared triplanar functions use world position and unit object scale, retaining the
source physical dimensions and tiling across generated cell meshes. Role assignments are
per-template; weighted choices per building and roof construction variation are not enabled.

`setup_retire_map_dependencies.py` removes legacy surface references and unused Unreal demo
packages. The migration compares `EclipseRecoil.Maps.AssetUsage` logs at each stage under
`Saved/Testing/map-asset-usage-{before,after-detach,after-prune}.log`. Use
`ER_RETIRE_MAP_DEPENDENCIES=detach`, `verify` and `prune` in separate Unreal sessions.

`setup_retire_legacy_map_finishes.py` migrates the final asphalt, concrete and steel fallbacks
and removes their unused packages. Capture `EclipseRecoil.Maps.AssetUsage+EclipseRecoil.Audio`
under `Saved/Testing/legacy-map-finishes-{before,after-detach,after-prune}.log`.
Run `RR_LEGACY_FINISH_MODE=detach`, capture after detach, then run `verify` and `prune` in
fresh Unreal Python sessions. Capture after pruning and run `verify` again.

### Water

`setup_pool_water.py` builds the shared two-sided, translucent, unlit
`M_PoolWater`. Two scrolling samples of the same engine water normal use
world coordinates so ripples continue across mesh seams. View angle controls
the sky tint and highlights. Opaque scene depth softens intersections and
varies the tint and opacity. The material uses no scene colour, reflection
capture, refraction or vertex displacement. There is no simulation tick.

Each wet layout draws one collision-free mesh on rendering clients. Rectangular
reaches use two triangles each at the top of the local water volume, including
rotated canals. Village clips the surface against the bed and Lake against the
fence and shore. Immersion and splash queries use the same local waterline.

## Add a map

Check drops from accessible roofs, stairs and landings. Any reachable landing must have a
route back to the playable area, including the ground behind stairs and raised platforms.

1. Recipe `DA_<Name>` and level `L_<Name>` through a `setup_<name>.py` that validates 516 seeds.
2. Register in `ERMapCatalog.cpp`, and add it to `MapsToCook` in `Config/DefaultGame.ini`.
3. Native builder `ER<Name>.cpp`, reached from `ERProcedural::Build`; team sizing in `ERMapSizing.cpp`
   and an `AreaDensity`. Record every standing route, set `LayoutSymmetry` and the exclusion boxes:
   the open-ground pass then works unasked. Tag walkable roof slabs `Roof` and mark windows with
   thin Glass plates to have upper levels opened. Declare enterable rooms with `AddInteriorPair`
   to have them furnished. Add the template to `EclipseRecoil.Maps.Interiors`.
4. Bind a `DA_Theme_<Name>` palette as `ThemeLibrary`, and add the map to the digest-affecting fields if it has new geometry data.
5. Bump `AERBlockRoom::Protocol` for any change in generated geometry.
6. Layout and physics automation, a `test-<name>.py`, and a page in `docs/maps/`.

## Depot

Fixed reference map with finite ammunition, used by offline play and baseline regressions.
Excluded from ballots and rotation through `InRotation`, so a listen server started
on it by URL restarts its rounds in place.

## Textures

On large walls and roofs, choose finishes whose joints or pattern remain visible at play distance.
Check connections between generated elements from both sides and at grazing angles. Roof links
and landings should meet the neighboring slab at its edge so their visible faces do not overlap.

Production construction palettes use owned Twinmotion derivatives under
`Art/SharedMaterials`; their textures and shader functions are in the private maps repository.
The public manifest contains source package identifiers only. `setup_retire_material_sources.py`
removes the raw Fab download, its vendor preview scene and unreferenced legacy finishes after
outside-reference checks. Git/LFS payloads are verified before tracked files are removed;
the raw pack can be acquired again from Fab. Old finishes still referenced by retained mesh
slots or authoring inputs stay on disk. Sky and owned emissive panels remain separate.
Use DX normals, linear masks and sRGB base colour; preserve packed channels and 16-bit data.
Never execute supplied scripts or reacquire removed sets through pipeline reruns.

## Rebuilding

Each template has one setup script (`setup_central_building.py`, `setup_middle_eastern_alleys.py`,
`setup_fire_training_procedural.py`, `setup_village.py`, ...) plus versioned migrations (`setup_alley_*`,
`setup_village_*`, `setup_map_variety.py`). They validate seeds, keep
a verified rollback and save only owned packages. Completed markers stop older
scripts from downgrading. Do not recreate retired levels (Killhouse, Dust, laboratories).

`setup_retire_map_generator_assets.py` retires the Factory imports,
pre-procedural Alley houses and structures, and unreferenced finishes and
Village scenery. Set `ER_RETIRE_MAP_GENERATOR_ASSETS=detach` to archive packages
and compare generated PCG transforms before saving the recipes. Run `prune`
and then the default `verify` mode in fresh Unreal sessions. The older Factory
and map-palette setup scripts apply to archived pre-catalog recipes.

## Verify

`preview-map-sizing.py --verify-seeds 512`, `test-lobby.py --industrial --map-sizing`,
`test-map-playability.py`, `test-map-selection.py`. Native: `EclipseRecoil.Maps.OutdoorSkyRoll`, `EclipseRecoil.Maps.*`, `EclipseRecoil.Destruction.SharedMapThemes`.
`EclipseRecoil.Maps.Variety` compares the walls and routes of eight consecutive seeds on every
template at 2v2, 3v3 and 8v8, ignoring scale and mirrors, and fails when they repeat one plan.
`EclipseRecoil.Maps.Interiors` covers the shared open-ground and furniture passes on every template. Every template meets the same
bar: 516 seeds natively, several physical seeds with real capsules, a real pawn on stairs and doors,
damage, regeneration, and initial plus late client snapshots.
