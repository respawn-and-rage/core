"""Create the Turnpike recipe, palette and level in Unreal Python."""

import sys
from pathlib import Path

import unreal as ue

sys.path.insert(0, str(Path(ue.Paths.project_dir()).resolve() / 'scripts'))
from outdoor_recipe_setup import setup_outdoor_recipe

setup_outdoor_recipe(
    'Turnpike', 'turnpike.station', ue.ERMapArchetype.TURNPIKE, 1,
    'Transit hall below a viaduct with offices, service stairs and freight docks',
    ('Plasterboards01', 'CinderblockBare02', 'ConcreteSlabs01', 'Paneling01',
     'StoneWall01', 'AluminiumSiding04', 'Glass_Clear'),
    ('Asphalt02',), 'CinderblockBare02', 'TilesConcrete05', 'ConcreteSlabs01',
    'before-turnpike.zip', arena=(4600, 5700, 1100),
)
