# Ramelle

**Code** — `ERUrbanDistricts.cpp` (`FUrbanPlan::Ramelle` and `Belfry`), `ERTerrainField.cpp`
(bank heights), `setup_ramelle.py`.

A half-turn around the canal centre pairs the two banks. Each church has an
arcade, a square with a stepped fountain and a belfry diagonally opposite its
counterpart. The church stands in the far corner, halfway along the bank or on the quay. The two cornices have contrasting finishes. Their geometry matches.

Enter either church under the masonry and climb four ladders on alternating
sides of the shaft. The last hatch opens into a bell chamber 12.8 m above
the street with open views on all four sides.

Both timber-roofed bridges meet the streets at grade. Guarded timber balconies
overlook the approaches from the house terraces. Stone quays rise 2 m above
the water. Bridge decks and parapets are destructible brick. Their posts, beams and roofs, the
balconies, the nave roof and the pitched hall roofs are destructible timber. Decks bear only on
the quays and roofs on their posts, so a severed part falls. An eave also lies on the balcony
beside it. The channel holds 1 m of water and stays open beneath both bridges.
Three stairways along each quay lead from the riverbed to street level.
The seed places the churches, spaces the bridges, exchanges the hall and terrace sides and
leaves one street lot open as a square. Larger villages can keep a whole row as a market
green. Channel width, starting positions and village depth vary too.

## Verify

`EclipseRecoil.Destruction.Bridges` cuts the posts, decks and parapets and checks what falls.

Run `python3 scripts/test-urban-districts.py --templates Ramelle`. The seed checks
compare the paired geometry and routes. Physics checks the channel, bridges,
all six quay stairs and the ladders and landings in both towers with a game pawn.
Use `--render` for the quay, bridge and bell chamber views.
Use `--network` to check regeneration with initial and late local clients.
