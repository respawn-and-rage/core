# City

**Code** — `ERUrbanDistricts.cpp` (`FUrbanPlan::City`), `ERMapSizing.cpp`, `setup_city.py`.

Staggered loading bays and trucks interrupt the main avenue. Each side
street leads to a recessed garage with a bridge to the loading halls. The seed chooses one
T junction (in the middle or one block away), a crossroads or two staggered side streets. It also sets the
number of lots, which rows bridge the avenue and which lots are open squares. Brick shops, garages
and kerb walls break; the plaster and stone street fronts do not.

Above the shops, a gallery passes through the apartments and across steel
bridges from one end of the avenue to the other. A second ladder in each
apartment leads to the roof walk at 6.4 m. Cross the avenue on the balconies
or by the junction to reach the loading hall roofs at 3.2 m.

## Verify

Run `python3 scripts/test-urban-districts.py --templates City`. The pawn walks the
length of the warehouse roofs, apartments and upper roofs. Add `--network` for window damage and regeneration
with initial and late local clients or `--render` for the five views.
