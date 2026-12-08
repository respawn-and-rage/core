"""Create the Wall recipe, palette and level in Unreal Python."""

import sys
from pathlib import Path

import unreal as ue

sys.path.insert(0, str(Path(ue.Paths.project_dir()).resolve() / 'scripts'))
from outdoor_recipe_setup import setup_outdoor_recipe

setup_outdoor_recipe(
    'Wall', 'wall.spillway', ue.ERMapArchetype.WALL, 9,
    'Original slotted divider with paired raised flanks and breakable spawn towers',
    ('PlasterCoating02', 'CinderblockBare02', 'PouredConcrete01', 'OldPlanks',
     'StoneWall02', 'AluPanels150x150', 'Glass_Clear'),
    ('ConcreteSlabs01',), 'PouredConcrete01', 'ConcreteSlabs01', 'PouredConcrete01',
    'before-wall-raised-flanks.zip', arena=(5200, 4700, 1120),
)
