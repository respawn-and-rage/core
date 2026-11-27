# Ruins

**Code** — `ERRuins.cpp`, `ERMapSizing.cpp`, `scripts/setup_ruins.py`.

Two switchback outer lanes and an S-shaped central passage run between the spawn courts and
the canal. On each half one lane skirts a long walled ruin, while the opposite
arcade has two shorter ruins with a cross-passage between them. The seed chooses
the arcade side and displaces the central passage. Side doors meet the central passage at different depths, giving the cross-passages diagonal approaches. Courts widen at the bends.
Six inaccessible inner courts and the deep exterior recesses have no floor at
play height. The same trapezoids supply ground collision, rendering and net area.
Ruins uses the same street-density budget as Town. A stepped temple behind each
base is visible over the enclosure.

Even match seeds place a single wide timber bridge on the axis. Odd seeds place two
narrower bridges on either side of a water court. A broken gatehouse at each stair forces a turn around either shoulder before reaching the first tread. Both decks stand 2.6 m above the dry banks. The canal bed lies 48 cm below the grass and holds 24 cm of water. Graded banks connect the wading route to the paths. Four right-angle bends carry the canal around the retaining walls beyond the bridges. At each end the water runs beneath a stone lintel into a blind drain in the perimeter wall. The water meets the back stone across its full width. Players can traverse the canal underneath
or climb the masonry stairs from either bank. Production plans use half-turn symmetry.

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
