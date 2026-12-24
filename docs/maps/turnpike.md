# Turnpike

**Code** — `ERUrbanDistricts.cpp` (`FUrbanPlan::Turnpike`), `ERMapSizing.cpp`, `setup_turnpike.py`.

A rail viaduct crosses the station between two offset factory wings. Enter from the
street under the tracks or follow the outside stairs to the raised line. The upper
office corridors open onto the viaduct through gaps in the parapets. Downstairs
the covered side walks overlook cargo yards and stepped freight docks.

The seed chooses a single yard with an annex, paired yards, tight wings or broad forecourts
in front of the bases. Station doors face each other or stand at opposite ends of the hall.
Goods sheds replace some docks, and the platform stair moves along the viaduct. Longer plans
add offices to the galleries.

## Verify

Run `python3 scripts/test-urban-districts.py --templates Turnpike` for the station,
both stair heights and upper connections. Add `--network` for the local clients.
