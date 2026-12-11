# Turnpike

**Code:** `ERUrbanDistricts.cpp` (`FUrbanPlan::Turnpike`), `ERMapSizing.cpp`, `setup_turnpike.py`.

A station hall below a transverse viaduct has benches, broad front entrances and two
side exits. External stairs at opposite ends lead up to a path between the rails. Below, a side
street joins the outer lanes through the concourse. Office windows overlook loading
yards. Each yard has a raised dock with a short flight of steps into an open container.

The seed offsets the freight bays, offices and starts. Longer approaches accommodate
additional office and dock pairs.

## Verify

Run `python3 scripts/test-urban-districts.py --templates Turnpike` for both stair heights,
office access and the passage beneath the viaduct. Add `--network` for the local clients.
