"""Create the City recipe, palette and level in Unreal Python."""

import sys
from pathlib import Path

import unreal as ue

sys.path.insert(0, str(Path(ue.Paths.project_dir()).resolve() / 'scripts'))
from outdoor_recipe_setup import setup_outdoor_recipe

setup_outdoor_recipe(
    'City', 'city.boulevard', ue.ERMapArchetype.CITY, 2,
    'Avenue with offset through-blocks, shopfronts and climbable freight',
    ('PlasterCoating03', 'BrickRough03', 'PouredConcrete05', 'Plywood01',
     'StoneWall02', 'AluPanels150x150', 'Glass_Tinted'),
    ('AsphaltRoad02',), 'PouredConcrete05', 'ConcreteSlabs01', 'PouredConcrete05',
    'before-city-v2.zip', arena=(3600, 7300, 1100),
)
