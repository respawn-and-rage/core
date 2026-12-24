# Wall

**Code** · `ERWall.cpp`, `ERMapSizing.cpp`, `scripts/setup_wall.py`.

Wall has a compact, near-square footprint with two open courts. Each low
spawn room opens to the left and into a covered right wing extending almost
to the perimeter. A rear aisle links furnished rooms with doors or windows
onto the court. The 7.2 m stone divider has horizontal slits at standing
eye height and ladders up to its walkable crest.

Two corridors run 4.2 m above the courts inside the perimeter walls. Each
has ladder access from both courts. At one end a short bridge and steps
reach the lower roof of the covered wing. At the other, an open-sided
connector follows the rear wall to the outside ladder of that base's tower. A separate ladder rises directly from
the base through a shaft to the same platform. The open tower platform
overlooks its own court over a 75 cm parapet. The walls, platform and
parapet use destructible brick cells and rely on the lower brick walls
for support.

The two asymmetric bases and their routes are paired by a 180° rotation.
The seed chooses a straight divider, a divider stepped to either side at mid-court or one
with posterns, then sets the base offset, the room count, the court proportions and the
slit widths. The whole arena can be mirrored left to right. The build reserves the
courts from generated obstacles and spawn pockets.

## Verify

For matched views of both raised corridors with and without Lumen, see
[Performance settings](../PERFORMANCE.md#verify).

Run `scripts/setup_wall.py` through the Unreal Python commandlet to create
`DA_Wall`, `DA_Theme_Wall` and `L_Wall` in the private maps repository.
`python3 scripts/test-wall.py` checks the area budget, clear courts, spawn
occlusion, physical ladder climbs, corridor support, the slit collision
channels, tower sightlines into its own court, collapse and reset. Use `--team-size` to check a different
arena size.
