# Ramelle

**Code:** `ERUrbanDistricts.cpp` (`FUrbanPlan::Ramelle`), `ERRuins.cpp` (bank heights),
`setup_ramelle.py`.

A shallow transverse river connects two covered passages. A player can wade along the
bed beneath both bridges or leave the channel on either sloping bank. Four stone
flights climb to two separate bridges 3.2 m above street level. A through-house on
one approach has an upper room and a second ladder at the opposite corner reaching
a 6.4 m tower terrace. A lower roof faces it across the water. A timber walkway
connects that roof to an opening in the bridge parapet, bypassing one flight of stairs.

The seed moves the starts, changes the channel width and separates the bridges by
different distances. Longer banks gain more houses.

## Verify

Run `python3 scripts/test-urban-districts.py --templates Ramelle` for the water depth,
towers, stair flights, hatches and standing routes. Use `--network` for the local clients.
