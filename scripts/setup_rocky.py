"""Create the Rocky recipe, shared palette and playable level in Unreal Python."""

import sys
from pathlib import Path

import unreal as ue

sys.path.insert(0, str(Path(ue.Paths.project_dir()).resolve() / 'scripts'))
from outdoor_recipe_setup import setup_outdoor_recipe

setup_outdoor_recipe(
    'Rocky', 'rocky.canyon', ue.ERMapArchetype.ROCKY, 3,
    'Original terrain guided by the height changes and rocky cover of Lunacy',
    ('PlasterCoating02', 'BrickRough03', 'PouredConcrete01', 'RoughPlanks',
     'RocksMossy01', 'AluPanels150x150', 'Glass_Clear'),
    ('GroundGravel01', 'GroundCracked01'), 'RoughPlanks', 'RoughPlanks', 'OldPlanks',
    'before-natural-rocky.zip',
)
