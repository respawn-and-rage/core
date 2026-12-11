"""Create the LittleTown recipe, palette and level in Unreal Python."""

import sys
from pathlib import Path

import unreal as ue

sys.path.insert(0, str(Path(ue.Paths.project_dir()).resolve() / 'scripts'))
from outdoor_recipe_setup import setup_outdoor_recipe

setup_outdoor_recipe(
    'LittleTown', 'little_town.market', ue.ERMapArchetype.LITTLE_TOWN, 2,
    'A compact market with garden walls, awnings and ladder hatches',
    ('PlasterCoating02', 'BrickClean05', 'BareConcrete03', 'OldPlanks',
     'StoneWall02', 'AluminiumSiding02', 'Glass_Clear'),
    ('PavementHerringbone02',), 'StoneWall02', 'PavementSquare01', 'BareConcrete03',
    'before-little_town-v2.zip', arena=(4400, 5000, 1100),
)
