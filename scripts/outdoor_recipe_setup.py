"""Shared Unreal asset setup for paired outdoor maps."""

import hashlib
import json
from pathlib import Path
from zipfile import ZIP_DEFLATED, ZipFile

import unreal as ue


ART = '/Game/EclipseRecoil/Art/'
TEMPLATES = ART + 'MapTemplates/'
SEEDS = (*range(512), 7919, -17, 2147483647, -2147483648)
ASSETS = ue.EditorAssetLibrary


def load(path):
    asset = ASSETS.load_asset(path)
    if not asset:
        raise RuntimeError('Missing asset ' + path)
    return asset


def set_properties(obj, **properties):
    for key, value in properties.items():
        obj.set_editor_property(key, value)


def digest(path):
    with path.open('rb') as handle:
        hasher = hashlib.sha256()
        for chunk in iter(lambda: handle.read(1024 * 1024), b''):
            hasher.update(chunk)
        return hasher.hexdigest()


def save_data(package, cls, owner, **properties):
    if ASSETS.does_asset_exist(package):
        asset = load(package)
    else:
        folder, name = package.rsplit('/', 1)
        factory = ue.DataAssetFactory()
        factory.set_editor_property('data_asset_class', cls)
        asset = ue.AssetToolsHelpers.get_asset_tools().create_asset(name, folder, cls, factory)
        if not asset:
            raise RuntimeError('Cannot create ' + package)
        ASSETS.set_metadata_tag(asset, owner, '1')
    set_properties(asset, **properties)
    if not ASSETS.save_loaded_asset(asset, False):
        raise RuntimeError('Cannot save ' + package)
    return asset


def create_level(recipe, level, name, owner):
    levels = ue.get_editor_subsystem(ue.LevelEditorSubsystem)
    actors = ue.get_editor_subsystem(ue.EditorActorSubsystem)
    if not levels.new_level(level):
        raise RuntimeError('Cannot create ' + level)
    world = ue.get_editor_subsystem(ue.UnrealEditorSubsystem).get_editor_world()
    game_mode = ASSETS.load_blueprint_class('/Game/EclipseRecoil/Core/BP_ERGameMode')
    explosion = ASSETS.load_blueprint_class('/Game/EclipseRecoil/Effects/Grenade/BP_ERGrenadeExplosion')
    if not game_mode or not explosion:
        raise RuntimeError('Missing gameplay Blueprint dependencies')
    set_properties(world.get_world_settings(), default_game_mode=game_mode, kill_z=-800)

    def spawn(cls, label, position=(0, 0, 0)):
        actor = actors.spawn_actor_from_class(cls, ue.Vector(*position), ue.Rotator(pitch=0, yaw=0, roll=0))
        if not actor:
            raise RuntimeError('Cannot place ' + label)
        actor.set_actor_label(label)
        return actor

    generator = spawn(ue.ERProceduralMap, f'{name}_Generator')
    layout = generator.get_editor_property('layout_config')
    layout.set_editor_property('template_asset', recipe)
    set_properties(generator, layout_config=layout, ceilings=False, explosion_effect_class=explosion,
                   material_catalog=load(ART + 'Destruction/DA_ER_BlockMaterials'))
    for label, team in (('Alpha', ue.ERTeam.ALPHA), ('Omega', ue.ERTeam.OMEGA)):
        for index in range(10):
            spawn(ue.ERTeamPlayerStart, f'{label}_Start_{index}', (0, 0, 100)).set_editor_property('team', team)
    for index in range(12):
        spawn(ue.ERBotPatrolPoint, f'{name}_Patrol_{index}', (0, 0, 100)).set_editor_property('route_index', index)

    sun = spawn(ue.DirectionalLight, f'{name}_Sun', (0, 0, 2500))
    sun.set_actor_rotation(ue.Rotator(pitch=-49, yaw=-35, roll=0), False)
    sun.light_component.set_mobility(ue.ComponentMobility.MOVABLE)
    set_properties(sun.light_component, intensity=4.0, atmosphere_sun_light=True,
                   light_color=ue.Color(r=255, g=246, b=232, a=255))
    sky = spawn(ue.SkyLight, f'{name}_Sky', (0, 0, 2200))
    sky.light_component.set_mobility(ue.ComponentMobility.MOVABLE)
    set_properties(sky.light_component, intensity=1.7, real_time_capture=True, lower_hemisphere_is_black=True,
                   lower_hemisphere_color=ue.LinearColor(.24, .22, .19, 1))
    spawn(ue.SkyAtmosphere, f'{name}_Atmosphere')
    ASSETS.set_metadata_tag(world, owner, '1')
    if not levels.save_current_level():
        raise RuntimeError('Cannot save ' + level)


def setup_outdoor_recipe(name, template_id, archetype, revision, reference, physical,
                         grounds, wall, floor, ceiling, backup_name, arena=(6000, 6000, 1500),
                         symmetry=ue.ERTemplateSymmetry.HALF_TURN):
    level = '/Game/EclipseRecoil/Maps/L_' + name
    packages = (TEMPLATES + 'DA_Theme_' + name, TEMPLATES + 'DA_' + name, level)
    owner = 'ER' + name + 'Setup'
    root = Path(ue.Paths.project_dir()).resolve()
    content = root / 'Assets/maps/Content'
    owned = {content / (path.removeprefix('/Game/') + suffix)
             for path, suffix in zip(packages, ('.uasset', '.uasset', '.umap'))}
    protected = {path: digest(path) for path in content.rglob('*')
                 if path.suffix in ('.uasset', '.umap') and path not in owned}
    for package in packages:
        if ASSETS.does_asset_exist(package) and ASSETS.get_metadata_tag(load(package), owner) != '1':
            raise RuntimeError('Refusing to overwrite unowned package ' + package)
    backup = root / 'Saved' / (name + 'Backup') / backup_name
    backup.parent.mkdir(parents=True, exist_ok=True)
    if not backup.exists():
        with ZipFile(backup, 'w', ZIP_DEFLATED) as archive:
            hashes = {}
            for path in sorted(owned):
                if path.is_file():
                    filename = path.relative_to(content).as_posix()
                    hashes[filename] = digest(path)
                    archive.write(path, filename)
            archive.writestr('hashes.json', json.dumps(hashes))
    with ZipFile(backup) as archive:
        for filename, value in json.loads(archive.read('hashes.json')).items():
            if hashlib.sha256(archive.read(filename)).hexdigest() != value:
                raise RuntimeError('Invalid rollback ' + filename)

    catalog = load(ART + 'SharedMaterials/DA_SharedMapSurfaces')
    finishes = {surface.get_name().removeprefix('MI_'): surface for surface in catalog.get_editor_property('surfaces')}
    palette = ue.ERMapThemePalette()
    set_properties(palette, name=name, materials=[finishes[name] for name in physical],
                   grounds=[finishes[name] for name in grounds],
                   wall=finishes[wall], floor=finishes[floor], ceiling=finishes[ceiling],
                   shell_steel=finishes['AluminiumSiding04'], ladder_steel=finishes['GalvanisedSteel01'],
                   deck_steel=finishes['AluPanels150x150'], cargo_steel=finishes['LightMetalFlakePaint'])
    library_properties = dict(themes=[palette], shared_surfaces=catalog, require_shared_surfaces=True, revision=revision)
    library = ue.new_object(ue.ERMapThemeLibrary)
    set_properties(library, **library_properties)
    recipe_properties = dict(template_id=template_id, revision=revision, archetype=archetype,
                             symmetry=symmetry, arena_size=ue.Vector(*arena),
                             require_shared_surfaces=True, theme_library=library,
                             source_reference=reference)
    complete = (all(ASSETS.does_asset_exist(path) for path in packages)
                and all(load(path).get_editor_property('revision') == revision for path in packages[:2])
                and load(packages[1]).get_editor_property('arena_size') == ue.Vector(*arena))
    candidate = load(packages[1]) if complete else ue.new_object(ue.ERMapTemplate)
    if not complete:
        set_properties(candidate, **recipe_properties)
    if not candidate.validate_layout(42, 0):
        raise RuntimeError(f'{name} rejected its authored editor dimensions')
    for seed in SEEDS:
        if not candidate.validate_layout(seed, 2):
            raise RuntimeError(f'{name} rejected seed {seed}')

    if not complete:
        recipe_properties['theme_library'] = save_data(packages[0], ue.ERMapThemeLibrary, owner, **library_properties)
        recipe = save_data(packages[1], ue.ERMapTemplate, owner, **recipe_properties)
        if not ASSETS.does_asset_exist(level):
            create_level(recipe, level, name, owner)
    if not all(path.is_file() for path in owned):
        raise RuntimeError(f'{name} packages must be saved in the private maps repository')
    for path, value in protected.items():
        if digest(path) != value:
            raise RuntimeError('Protected asset changed ' + str(path))
    print(f'ER_{name.upper()}_SETUP_COMPLETE seeds={len(SEEDS)} protected={len(protected)}')
