"""Create the Ramelle recipe, palette and level in Unreal Python."""

import sys
from pathlib import Path

import unreal as ue

sys.path.insert(0, str(Path(ue.Paths.project_dir()).resolve() / 'scripts'))
from outdoor_recipe_setup import setup_outdoor_recipe

setup_outdoor_recipe(
    'Ramelle', 'ramelle.quays', ue.ERMapArchetype.RAMELLE, 2,
    'Shallow canal beneath twin masonry bridges and tall riverfront houses',
    ('PlasterCoating02', 'BrickRough03', 'PouredConcrete01', 'RoughPlanks',
     'StoneWall03', 'CortenSteel01', 'Glass_Clear'),
    ('GroundGravel01',), 'StoneWall03', 'StoneWall01', 'PouredConcrete01',
    'before-ramelle-v2.zip', arena=(4400, 6400, 1100),
)
