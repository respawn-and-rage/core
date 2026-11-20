"""Retire audited map dependencies after matching native layout and footstep captures."""
from datetime import datetime
from hashlib import file_digest
import json
import os
from pathlib import Path
import re
from zipfile import ZIP_DEFLATED, ZipFile

import unreal as ue


ROOT = Path(ue.Paths.project_dir()).resolve()
MAPS = ROOT / 'Assets/maps/Content'
WEAPONS = ROOT / 'Assets/weapons/Content'
ART = '/Game/EclipseRecoil/Art/'
FOOTSTEPS = '/Game/EclipseRecoil/Audio/Footsteps/DA_ER_Footsteps'
WORLDS = ('/Game/FirstPerson/Lvl_FirstPerson', '/Game/Variant_Shooter/Lvl_ArenaShooter')
GROUPS = json.loads(Path(__file__).with_name('retired_map_dependencies.json').read_text())
RETIRED = {p for group in GROUPS.values() for p in group}
RECEIPT = ROOT / 'Saved/AssetAudit/retired-map-dependencies.json'
assets = ue.EditorAssetLibrary
registry = ue.AssetRegistryHelpers.get_asset_registry()
options = ue.AssetRegistryDependencyOptions(include_hard_package_references=True,
    include_soft_package_references=True, include_searchable_names=False,
    include_soft_management_references=True, include_hard_management_references=True)


def disk(package):
    content = WEAPONS if package == FOOTSTEPS else MAPS
    suffix = '.umap' if package in WORLDS else '.uasset'
    return content / (package.removeprefix('/Game/') + suffix)


def digest(path):
    with path.open('rb') as stream:
        return file_digest(stream, 'sha256').hexdigest()


def verify_hashes(hashes):
    for relative, expected in hashes.items():
        assert digest(ROOT / relative) == expected, relative


def verify_backup(receipt):
    with ZipFile(receipt['archive']) as archive:
        for name, expected in receipt['backup_hashes'].items():
            with archive.open(name) as stream:
                assert file_digest(stream, 'sha256').hexdigest() == expected, name


def write_receipt(receipt):
    RECEIPT.parent.mkdir(parents=True, exist_ok=True)
    temp = RECEIPT.with_suffix('.tmp')
    temp.write_text(json.dumps(receipt, indent=2) + '\n')
    temp.replace(RECEIPT)


def references(changed=(), allow_internal=True):
    allowed = set(changed)
    if allow_internal:
        allowed |= RETIRED
    blockers = {}
    for p in sorted(RETIRED):
        outside = set(map(str, registry.get_referencers(p, options) or ())) - allowed
        if outside:
            blockers[p] = sorted(outside)
    assert not blockers, blockers


def capture(stage):
    log = (ROOT / 'Saved/Testing' / f'map-asset-usage-{stage}.log').read_text()
    assert 'Result={Success} Name={AssetUsage} Path={EclipseRecoil.Maps.AssetUsage}' in log, stage
    if stage != 'before':
        assert 'Result={Success} Name={SurfaceQueries} Path={EclipseRecoil.Audio.SurfaceQueries}' in log, stage
    plans = re.findall(r'ER_MAP_ASSET_LAYOUT (\w+ \d+ \d+)', log)
    surfaces = re.findall(r'ER_MAP_ASSET_SURFACE (\S+ \d+ \S+)', log)
    assert len(plans) == 28 and surfaces, stage
    assert not {p.split('.', 1)[0] for p, _, _ in map(str.split, surfaces)} & RETIRED, stage
    return dict(layouts=sorted(plans), surfaces=sorted(surfaces))


def package_name(asset):
    return asset.get_path_name().split('.')[0] if asset else None


def detach_fields(template, field, arrays, singles):
    recipe = template.get_editor_property(field)
    palette, = template.get_editor_property('theme_library').get_editor_property('themes')
    physical = palette.get_editor_property('materials')
    roles = {name:palette.get_editor_property(name) for name in ('wall','floor','ceiling','deck_steel','ladder_steel')}
    roles.update(wood=physical[3], metal=physical[5], ground=palette.get_editor_property('grounds')[0])
    changed = False
    for key in arrays:
        previous = list(recipe.get_editor_property(key))
        kept = [asset for asset in previous if package_name(asset) not in RETIRED]
        if previous != kept:
            recipe.set_editor_property(key, kept)
            changed = True
    for key, role in singles.items():
        if package_name(recipe.get_editor_property(key)) in RETIRED:
            recipe.set_editor_property(key, roles[role])
            changed = True
    if field == 'rooms':
        themes = list(recipe.get_editor_property('themes'))
        for theme in themes:
            for role in ('wall','floor','ceiling','wood'):
                if package_name(theme.get_editor_property(role)) in RETIRED:
                    theme.set_editor_property(role, roles[role])
                    changed = True
        if changed:
            recipe.set_editor_property('themes', themes)
    if changed:
        assert template.get_editor_property('require_shared_surfaces')
        template.set_editor_property(field, recipe)
    return changed


def detach():
    existing = json.loads(RECEIPT.read_text()) if RECEIPT.exists() else None
    if existing and existing['stage'] != 'backup':
        verify_hashes(existing['modified'])
        ue.log('ER_MAP_DEPENDENCIES_DETACHED already_complete=true')
        return
    before = capture('before')
    changed = {}
    recipes = {
        'CentralBuilding': ('central_building', ('concrete_surfaces','brick_surfaces','wood_surfaces','ground_surfaces'),
                            {'deck_surface':'deck_steel','steel_surface':'metal'}),
        'FireTraining': ('fire_training', ('concrete_surfaces','wood_surfaces'),
                         {'deck_surface':'deck_steel','steel_surface':'metal','ground_surface':'ground'}),
        'MiddleEasternAlleys': ('town', (), {'wood_surface':'wood','iron_surface':'metal','wall_surface':'wall',
                                            'road_surface':'floor','roof_surface':'ceiling','ground_surface':'ground'}),
        'Rooms': ('rooms', (), {}),
    }
    for name, (field, arrays, singles) in recipes.items():
        package = ART + 'MapTemplates/DA_' + name
        template = assets.load_asset(package)
        if detach_fields(template, field, arrays, singles):
            for seed in (0, 42, 73, 7919):
                assert template.validate_layout(seed, 3), (name, seed)
            changed[package] = template
    footsteps = assets.load_asset(FOOTSTEPS)
    aliases = dict(footsteps.get_editor_property('material_surfaces'))
    remaining = {asset: sound for asset, sound in aliases.items() if package_name(asset) not in RETIRED}
    if remaining != aliases:
        footsteps.set_editor_property('material_surfaces', remaining)
        changed[FOOTSTEPS] = footsteps

    references(changed)
    if existing:
        receipt = existing
        verify_backup(receipt)
        verify_hashes(receipt['protected'])
        assert changed.keys() <= set(receipt['modified_packages']) and receipt['capture'] == before
    else:
        assert changed, 'Expected legacy recipe or footstep references'
        touched = {disk(p) for p in RETIRED | changed.keys()}
        for path in touched:
            assert path.is_file() and not any(path.with_suffix(ext).exists() for ext in ('.uexp','.ubulk','.uptnl')), path
        hashes = {p.relative_to(ROOT).as_posix(): digest(p) for p in sorted(touched)}
        protected = {p.relative_to(ROOT).as_posix(): digest(p) for content in (MAPS, WEAPONS)
                     for p in content.rglob('*') if p.suffix in ('.uasset','.umap') and p not in touched}
        backup = ROOT.parent / 'asset-backups' / f'Map-dependencies-{datetime.now():%Y%m%d-%H%M%S-%f}.zip'
        backup.parent.mkdir(parents=True, exist_ok=True)
        with ZipFile(backup, 'x', ZIP_DEFLATED, compresslevel=1) as archive:
            for name in hashes:
                archive.write(ROOT / name, name)
            archive.writestr('hashes.json', json.dumps(hashes, indent=2))
        receipt = dict(stage='backup', archive=str(backup), backup_hashes=hashes, protected=protected,
                       capture=before, groups=GROUPS, modified_packages=sorted(changed),
                       bytes=sum(disk(p).stat().st_size for p in RETIRED))
        verify_backup(receipt)
        write_receipt(receipt)
    for package, asset in changed.items():
        assert assets.save_loaded_asset(asset, False), package
    verify_hashes(receipt['protected'])
    receipt['modified'] = {disk(p).relative_to(ROOT).as_posix(): digest(disk(p)) for p in receipt['modified_packages']}
    receipt['stage'] = 'detached'
    write_receipt(receipt)
    ue.log(f'ER_MAP_DEPENDENCIES_DETACHED packages={len(receipt["modified"])} footstep_aliases_removed={len(aliases)-len(remaining)}')


def verify(mode):
    receipt = json.loads(RECEIPT.read_text())
    assert receipt['groups'] == GROUPS
    stage = receipt['stage']
    assert stage in ('detached', 'verified', 'pruning', 'pruned')
    verify_hashes(receipt['modified'])
    verify_hashes(receipt['protected'])
    references(allow_internal=stage != 'pruned')
    present = {p for p in RETIRED if disk(p).is_file()}
    if stage in ('detached', 'verified'):
        assert present == RETIRED
    if stage == 'pruned':
        assert not present and not any(registry.get_assets_by_package_name(p) for p in RETIRED)
        assert capture('after-prune') == receipt['capture']
    assert capture('after-detach') == receipt['capture']
    if mode == 'verify' or stage == 'pruned':
        if stage == 'detached':
            receipt['stage'] = 'verified'
            write_receipt(receipt)
        ue.log(f'ER_MAP_DEPENDENCIES_VERIFIED stage={receipt["stage"]} outside_refs=0 present={len(present)}')
        return

    assert stage in ('verified','pruning'), 'Run verify after the native comparison and before pruning'
    verify_backup(receipt)
    names = {disk(p).relative_to(ROOT).as_posix() for p in present}
    verify_hashes({name: receipt['backup_hashes'][name] for name in names})
    receipt['stage'] = 'pruning'
    write_receipt(receipt)
    for p in set(WORLDS) & present:
        assert assets.delete_asset(p) and not disk(p).exists(), p
    # World Partition leaves some external actors on disk. Unreal's package
    # builder also handles the other demo packages without loading their worlds.
    demos = sorted(p for p in RETIRED if p.startswith(('/Game/FirstPerson/', '/Game/Variant_Shooter/',
                   '/Game/LevelPrototyping/', '/Game/Input/', '/Game/__External')) and disk(p).is_file())
    if demos:
        assert ue.ERMapTemplate.delete_template_demo_packages(demos)
        assert not any(disk(p).exists() for p in demos)
    pending = {p for p in RETIRED if disk(p).is_file()}
    while pending:
        leaves = {p for p in pending if not (set(map(str, registry.get_referencers(p, options) or ())) & pending) - {p}}
        assert leaves, 'Unexpected dependency cycle outside the demo assets'
        batch = sorted(leaves)[:24]
        loaded = [assets.load_asset(p) for p in batch]
        assert all(loaded)
        assert assets.delete_loaded_assets(loaded)
        assert not any(disk(p).exists() for p in batch)
        pending.difference_update(batch)
    verify_hashes(receipt['protected'])
    verify_hashes(receipt['modified'])
    receipt['stage'] = 'pruned'
    write_receipt(receipt)
    ue.log(f'ER_MAP_DEPENDENCIES_PRUNED packages={len(RETIRED)} bytes={receipt["bytes"]}')


registry.search_all_assets(True)
registry.wait_for_completion()
mode = os.environ.get('ER_RETIRE_MAP_DEPENDENCIES', 'verify')
if mode == 'detach':
    detach()
elif mode in ('verify', 'prune'):
    verify(mode)
else:
    raise ValueError(mode)
