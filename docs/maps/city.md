# City

**Code** — `ERUrbanDistricts.cpp` (`FUrbanPlan::City`), `ERMapSizing.cpp`, `setup_city.py`.

The shop fronts and balconies line one side of the main avenue. Across the street
loading halls have ladders through roof hatches. Their parapets open onto metal
bridges that carry a continuous walk above the pavement. Jump up the timber loads
to reach the parked trucks. Follow the side street into the recessed eastern garage.

The seed sets the width and position of the T junction and the depth and setback of
each shop. Longer streets gain cross lanes and wider ones gain back rooms.

## Verify

Run `python3 scripts/test-urban-districts.py --templates City`. The pawn walks the
length of the warehouse roofs. Add `--network` for window damage and regeneration
with initial and late local clients or `--render` for the five views.
