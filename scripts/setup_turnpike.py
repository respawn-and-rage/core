"""Create the Turnpike recipe, palette and level in Unreal Python."""

import sys
from pathlib import Path

import unreal as ue

sys.path.insert(0, str(Path(ue.Paths.project_dir()).resolve() / 'scripts'))
from outdoor_recipe_setup import setup_outdoor_recipe

setup_outdoor_recipe(
    'Turnpike', 'turnpike.station', ue.ERMapArchetype.TURNPIKE, 3,
    'Station and raised rail line with offices opening onto the viaduct',
    ('Plasterboards01', 'CinderblockBare02', 'ConcreteSlabs01', 'Paneling01',
     'StoneWall01', 'AluminiumSiding04', 'Glass_Clear'),
    ('Asphalt02',), 'CinderblockBare02', 'TilesConcrete05', 'ConcreteSlabs01',
    'before-turnpike-v3.zip', arena=(5250, 6200, 2000), symmetry=ue.ERTemplateSymmetry.NONE,
)
