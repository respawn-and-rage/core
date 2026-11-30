# Ruins

**Code** — `ERRuins.cpp`, `ERMapSizing.cpp`, `scripts/setup_ruins.py`.

`UERMapTemplate::PlannedFamily` is on in the shipped template: every match seed is built from a tactical plan of the
[plan archive](../TACTICAL_PLAN.md#archive) by the
shared [Planned family](town.md#planned-family) builder instead, with this template's theme and the
street area budget (`ERProcedural::PlannedAreaM2`). The families below are what the template builds with the flag off.

Two switchback outer lanes and an S-shaped central passage run between the spawn courts and
the canal. From 3v3 upwards the seed selects four long enclosed courts, six mixed courts or eight
shorter courts with staggered cross-passages. The lane profiles flare or narrow
at different depths. The match seed selects a continuous river bearing between −45° and +45° from the transverse map axis. Half-turn layouts turn the central crossing and its approaches together. Compact 1v1 and 2v2 maps use the six-court plan. Enclosed courts and exterior recesses have no floor at play height.
The same trapezoids supply ground collision, rendering and net area.
Ruins uses the same street-density budget as Town. A stepped temple behind each
base is visible over the enclosure.

Even match seeds place a single wide timber bridge on the axis. Odd seeds outside the single-flank family place two
narrower bridges, with spacing determined by the court plan. In the twin-bridge layout from 3v3 upwards, two shorter canals terminate at graded banks beside the bridges. Between them a ground-level street and stone tunnel link the courts on dry land. A broken gatehouse at each stair forces a turn around either shoulder before reaching the first tread. Both decks stand 2.6 m above the dry banks. The canal bed lies 48 cm below the grass and holds 24 cm of water. Graded banks connect the wading route to the paths. The compact 1v1 and 2v2 canal bends around retaining walls. At each end the water runs beneath a stone lintel into a blind drain in the perimeter wall. The water meets the back stone across its full width. Players can traverse the canal underneath
or climb the masonry stairs from either bank. Most plans use half-turn symmetry. From 3v3, match seeds congruent to 1 modulo 4 reflect the courts across midfield. Beyond the bridge the short canal follows two mirrored bearings to the perimeter. At low angles the water and drain mouths merge. The plan labels the signed bearing of the first wading route. On the dry flank the paved cross-passages wrap additional walled courts alongside the switchback alley, central tunnel and covered bends.

The palette uses StoneWall02 on masonry, weathered CinderblockBare02 on breakable
gallery walls, OldPlanks on the bridges, and RocksMossy01 on the low retaining
courses and rocks beside the canal. Grass and forest litter are the ground finishes.

The elevated wooden crossing draws on Aztec. The courts and stone portals draw on
Ancient. Anubis inspired the independent canal route below the bridge.
[Aztec illustrated guide, p. 70](https://valvearchive.com/Games/Counter-Strike%20Condition%20Zero/Documents/Counter_Strike_Condition_Zero_Prima_Official_eGuide.pdf#page=72) ·
[Ancient overview](https://csdb.gg/maps/ancient/) ·
[Anubis designer interview](https://www.hltv.org/news/35368/anubis-creator-explains-how-csgos-newest-active-duty-map-was-designed).

Generate both floor plans with `python3 scripts/preview-map-sizing.py --team-size 3 --templates Ruins --seeds 42 73 --verify-seeds 512`. The comparison is saved as `ruins-radar.png` beside the dimensioned plans.

**Verify** — `python3 scripts/test-ruins.py` checks layouts, physical collision, surface assignments and interior clearance.
Use `--game` to walk the bridge, damage masonry and regenerate, `--network` for
initial and late client snapshots, or `--render` for the overview, bridge and canal.
