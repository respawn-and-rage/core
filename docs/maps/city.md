# City

**Code** — `ERUrbanDistricts.cpp` (`FUrbanPlan::City`), `ERMapSizing.cpp`, `setup_city.py`.

Staggered loading bays and trucks interrupt the main avenue. The central
T junction leads to a recessed garage with a bridge to the loading halls. The seed varies the street width,
junction position and shop depth.

Above the shops, a gallery passes through the apartments and across steel
bridges from one end of the avenue to the other. A second ladder in each
apartment leads to the roof walk at 6.4 m. Cross the avenue from the gallery
near either end or by the junction to reach the loading hall roofs at 3.2 m.

## Verify

Run `python3 scripts/test-urban-districts.py --templates City`. The pawn walks the
length of the warehouse roofs, apartments and upper roofs. Add `--network` for window damage and regeneration
with initial and late local clients or `--render` for the five views.
