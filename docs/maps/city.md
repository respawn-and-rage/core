# City

**Code:** `ERUrbanDistricts.cpp` (`FUrbanPlan::City`), `ERMapSizing.cpp`, `setup_city.py`.

An asphalt boulevard separates two staggered rows of shops and loading halls. Walk the
footpaths, cut through the blocks or cross the broken centre line at the zebra crossing.
The shop awnings project over the pavement. Jump up the timber loads to get onto a
trailer. Each block has four ground doors and an inside ladder. Shops look down on
the street through upper windows and halls open onto parapeted terraces.

The seed sets the shop side, setbacks, block depths and start offset. Longer plans add
cross streets and wider plans add a second row of back rooms.

## Verify

Run `python3 scripts/test-urban-districts.py --templates City`. Add `--network` to check
the through-route, window damage, regeneration and early and late local clients.
