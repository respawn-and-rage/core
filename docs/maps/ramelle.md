# Ramelle

**Code** — `ERUrbanDistricts.cpp` (`FUrbanPlan::Ramelle` and `Belfry`), `ERRuins.cpp`
(bank heights), `setup_ramelle.py`.

The church stands on the wide western bank overlooking a bend in the village.
Enter under the masonry and climb four ladders on alternating sides of the shaft.
The last hatch opens into a single bell chamber 12.8 m above the street, with
open views on four sides. The other bank opens onto a square with a stone fountain.

Wade between covered passages beneath the bridges or climb the graded banks.
Four stone flights lead onto the bridges 3.2 m above street level. The eastern
bridge has a pitched timber roof and the western bridge is open. A timber walk
connects each bridge to a house terrace. The seed varies channel width, bridge
spacing, starting positions and the depth of the village.

## Verify

Run `python3 scripts/test-urban-districts.py --templates Ramelle`. Physics checks
the channel, bridges, ladders and all the belfry landings with a game pawn.
Use `--render` for an exterior detail and the view from the bell chamber.
Use `--network` to check regeneration with initial and late local clients.
