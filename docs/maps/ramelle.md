# Ramelle

**Code** — `ERUrbanDistricts.cpp` (`FUrbanPlan::Ramelle` and `Belfry`), `ERTerrainField.cpp`
(bank heights), `setup_ramelle.py`.

A half-turn around the canal centre pairs the two banks. Each church has an
arcade, a square with a stepped fountain and a belfry diagonally opposite its
counterpart. The two cornices have contrasting finishes. Their geometry matches.

Enter either church under the masonry and climb four ladders on alternating
sides of the shaft. The last hatch opens into a bell chamber 12.8 m above
the street with open views on all four sides.

Both timber-roofed bridges meet the streets at grade. Guarded timber balconies
overlook the approaches from the house terraces. Stone quays rise 2 m above
the water. The channel holds 1 m of water and stays open beneath both bridges.
Three stairways along each quay lead from the riverbed to street level.
The seed varies channel width, bridge spacing, starting positions and the
depth of the village.

## Verify

Run `python3 scripts/test-urban-districts.py --templates Ramelle`. The seed checks
compare the paired geometry and routes. Physics checks the channel, bridges,
all six quay stairs and the ladders and landings in both towers with a game pawn.
Use `--render` for the quay, bridge and bell chamber views.
Use `--network` to check regeneration with initial and late local clients.
