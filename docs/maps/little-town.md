# Little Town

**Code** — `ERUrbanDistricts.cpp` (`FUrbanPlan::LittleTown`), `ERMapSizing.cpp`, `setup_little_town.py`.

White shop fronts and striped awnings enclose a narrow paved market between wider
courts. A timber crossing spans the market. Its deck, the roof walks, stalls and brick roofs break;
the plaster and stone street fronts do not. The western
houses have walkable terraces beside pitched wings. Pass through their hatches
and follow the linked roofs from one end of the district to the other. Where the
lane widens, a side terrace leads over the arcade to a covered balcony.
The eastern houses have gardens and connected upstairs rooms. A second ladder
leads to a continuous roof walk above the rooms and market at 6.4 m. The
market crossing connects the upstairs rooms to the western terraces at 3.2 m.

The seed chooses one of four outlines (corner courts, a market cross, offset courts or
four courts), the number of houses on each bank, the open plot and the arcade. Longer
plans add courtyard houses and bridges between neighbouring roofs.

## Verify

Run `python3 scripts/test-urban-districts.py --templates LittleTown` for the roof
walk, ladders and through-houses. Add `--render` to see the ridge and crossing.
