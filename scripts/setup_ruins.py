"""Create the Ruins recipe, reviewed palette and level in Unreal Python."""

import sys
from pathlib import Path

import unreal as ue

sys.path.insert(0, str(Path(ue.Paths.project_dir()).resolve() / 'scripts'))
from outdoor_recipe_setup import setup_outdoor_recipe

setup_outdoor_recipe(
    'Ruins', 'ruins.causeway', ue.ERMapArchetype.RUINS, 2,
    'Original temple courts and a canal crossing inspired by Aztec, Ancient and Anubis',
    ('PlasterCoating02', 'CinderblockBare02', 'ConcreteSlabs01', 'OldPlanks',
     'StoneWall02', 'AluPanels150x150', 'Glass_Clear'),
    ('GrassPlain01', 'ForestBranches01'), 'RocksMossy01', 'StoneWall01', 'StoneWall03',
    'before-ruins-v2.zip', arena=(8000, 10000, 1300),
)
