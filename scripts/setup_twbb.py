"""Create the Twbb recipe, palette and level in Unreal Python."""

import sys
from pathlib import Path

import unreal as ue

sys.path.insert(0, str(Path(ue.Paths.project_dir()).resolve() / 'scripts'))
from outdoor_recipe_setup import setup_outdoor_recipe

setup_outdoor_recipe(
    'Twbb', 'twbb.loading_yard', ue.ERMapArchetype.TWBB, 1,
    'Industrial loading yard with paired service halls and an upper transfer bridge',
    ('PlasterCoating02', 'CinderblockBare02', 'PouredConcrete01', 'OldPlanks',
     'StoneWall02', 'AluPanels150x150', 'Glass_Clear'),
    ('ConcreteSlabs01',), 'PouredConcrete01', 'ConcreteSlabs01', 'PouredConcrete01',
    'before-twbb.zip', arena=(4300, 6000, 950),
)
