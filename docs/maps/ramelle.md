# Ramelle

**Code** — `ERUrbanDistricts.cpp` (`FUrbanPlan::Ramelle` and `Belfry`), `ERRuins.cpp`
(bank heights), `setup_ramelle.py`.

A half-turn around the canal centre pairs the two banks. Each church has an
arcade, a square with a stepped fountain and a belfry diagonally opposite its
counterpart. The two cornices have contrasting finishes. Their geometry matches.

Enter either church under the masonry and climb four ladders on alternating
sides of the shaft. The last hatch opens into a bell chamber 12.8 m above
the street with open views on all four sides.

Wade between covered passages beneath the bridges or climb the graded banks.
Four stone flights lead onto the timber-roofed bridges 3.2 m above street level.
A timber walk connects each bridge to a house terrace. The seed varies channel
width, bridge spacing, starting positions and the depth of the village.

## Verify

Run `python3 scripts/test-urban-districts.py --templates Ramelle`. The seed checks
compare the paired geometry and routes. Physics checks the channel, bridges,
ladders and landings in both towers with a game pawn.
Use `--render` for an exterior detail and the view from the bell chamber.
Use `--network` to check regeneration with initial and late local clients.
