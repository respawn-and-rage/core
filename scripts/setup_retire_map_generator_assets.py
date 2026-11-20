"""Detach and retire audited legacy map packages through Unreal, in separate sessions."""
from datetime import datetime
from hashlib import file_digest
import json
import os
from pathlib import Path
from zipfile import ZipFile, ZIP_DEFLATED

import unreal as ue


root = Path(ue.Paths.project_dir()).resolve()
content = root / 'Assets/maps/Content'
art = '/Game/EclipseRecoil/Art/'
groups = json.loads(Path(__file__).with_name('retired_map_generator_assets.json').read_text())
retired = {art + name for names in groups.values() for name in names}
recipes = {
    'CentralBuilding': ('central_building', ('container_mesh', 'tank_mesh', 'barrel_mesh')),
    'FireTraining': ('fire_training', ()),
    'MiddleEasternAlleys': ('town', ()),
}
seeds = (0, 42, 7919)
assets = ue.EditorAssetLibrary
receipt_path = root / 'Saved/AssetAudit/retired-map-generator-assets.json'
mode = os.environ.get('ER_RETIRE_MAP_GENERATOR_ASSETS', 'verify')


def disk(package):
    return content / (package.removeprefix('/Game/') + '.uasset')


def digest(path):
    with path.open('rb') as stream:
        return file_digest(stream, 'sha256').hexdigest()


def snapshot(template, seed):
    preview = template.create_pcg_preview(seed)
    assert preview, (template.get_name(), seed)
    result = []
    for entry in preview.get_editor_property('data').get_editor_property('tagged_data'):
        data = entry.get_editor_property('data').get_editor_property('data')
        points = [data.get_transform(i).export_text() for i in range(data.get_num_points())]
        result.append((str(entry.get_editor_property('pin')), points))
    assert any(points for _, points in result), (template.get_name(), seed)
    return result


def name_of(asset):
    return asset.get_path_name().split('.')[0] if asset else None


def detach_recipe(template, field, mesh_fields):
    recipe = template.get_editor_property(field)
    if field == 'town':
        assert recipe.get_editor_property('procedural_houses')
        assert recipe.get_editor_property('destructible_architecture')
        old_meshes = list(recipe.get_editor_property('building_meshes'))
        assert all(name_of(mesh) in retired for mesh in old_meshes)
        old_structures = list(recipe.get_editor_property('building_structures'))
        structures = [item for item in old_structures if name_of(item) not in retired]
        arch = recipe.get_editor_property('arch_mesh')
        assert arch and any(item.get_editor_property('source') == arch for item in structures)
        if not old_meshes and old_structures == structures:
            return False
        recipe.set_editor_property('building_meshes', [])
        recipe.set_editor_property('building_structures', structures)
    else:
        library = template.get_editor_property('theme_library')
        assert library.get_editor_property('shared_surfaces')
        for theme in library.get_editor_property('themes'):
            assert theme.get_editor_property('cargo_steel') and not theme.get_editor_property('preserve_cargo_paint')
        palette = list(recipe.get_editor_property('container_surfaces'))
        meshes = [recipe.get_editor_property(name) for name in mesh_fields]
        assert all(name_of(obj) in retired for obj in palette + [mesh for mesh in meshes if mesh])
        if not palette and not any(meshes):
            return False
        for name in mesh_fields:
            recipe.set_editor_property(name, None)
        recipe.set_editor_property('container_surfaces', [])
    template.set_editor_property(field, recipe)
    return True


def archive_files(packages, recipe_paths):
    archive = root / 'Saved/AssetBackups' / f'Map-generators-{datetime.now():%Y%m%d-%H%M%S-%f}.zip'
    archive.parent.mkdir(parents=True, exist_ok=True)
    hashes = {}
    with ZipFile(archive, 'x', ZIP_DEFLATED, compresslevel=1) as backup:
        for path in sorted(disk(p) for p in packages | set(recipe_paths)):
            rel = path.relative_to(root).as_posix()
            hashes[rel] = digest(path)
            backup.write(path, rel)
    with ZipFile(archive) as backup:
        for rel, expected in hashes.items():
            with backup.open(rel) as stream:
                assert file_digest(stream, 'sha256').hexdigest() == expected, rel
    return archive, hashes


def save_receipt(receipt):
    receipt_path.parent.mkdir(parents=True, exist_ok=True)
    receipt_path.write_text(json.dumps(receipt, indent=2) + '\n')


def verify_protected(receipt):
    for rel, expected in receipt['protected'].items():
        assert digest(root / rel) == expected, rel


if mode == 'detach':
    present = {p for p in retired if disk(p).exists()}
    if present:
        recipe_paths = {key: art + 'MapTemplates/DA_' + key for key in recipes}
        templates = {key: assets.load_asset(path) for key, path in recipe_paths.items()}
        assert all(templates.values())
        before = {key: {seed: snapshot(template, seed) for seed in seeds}
                  for key, template in templates.items()}
        changed = [key for key, template in templates.items() if detach_recipe(template, *recipes[key])]
        for key, template in templates.items():
            for seed in seeds:
                assert template.validate_layout(seed) and snapshot(template, seed) == before[key][seed], (key, seed)
        changed_paths = [recipe_paths[key] for key in changed]
        archive, hashes = archive_files(present, changed_paths)
        touched = {disk(p) for p in present | set(changed_paths)}
        protected = {path.relative_to(root).as_posix(): digest(path)
                     for path in content.rglob('*') if path.suffix in ('.uasset', '.umap') and path not in touched}
        receipt = dict(archive=str(archive), hashes=hashes, protected=protected,
                       packages=sorted(present), recipes=changed_paths,
                       seeds=seeds, bytes=sum(disk(p).stat().st_size for p in present), stage='backup')
        save_receipt(receipt)
        for key in changed:
            assert assets.save_loaded_asset(templates[key], False), key
        verify_protected(receipt)
        receipt.update(stage='detached', detached={p: digest(disk(p)) for p in changed_paths})
        save_receipt(receipt)
        ue.log(f'ER_MAP_GENERATOR_ASSETS_DETACHED recipes={len(changed)} packages={len(present)}')
    else:
        ue.log('ER_MAP_GENERATOR_ASSETS_DETACHED recipes=0 packages=0')
elif mode in ('prune','verify'):
    registry = ue.AssetRegistryHelpers.get_asset_registry()
    registry.search_all_assets(True)
    registry.wait_for_completion()
    options = ue.AssetRegistryDependencyOptions(include_hard_package_references=True,
        include_soft_package_references=True, include_searchable_names=False,
        include_soft_management_references=True, include_hard_management_references=True)
    refs = {p: set(map(str, registry.get_referencers(p, options) or ())) for p in retired}
    if mode == 'prune' and any(disk(p).exists() for p in retired):
        receipt = json.loads(receipt_path.read_text())
        assert receipt['stage'] in ('detached','pruning') and Path(receipt['archive']).is_file()
        batch = {p for p in retired if disk(p).exists()}
        assert batch <= set(receipt['packages'])
        for p in batch:
            path = disk(p)
            assert digest(path) == receipt['hashes'][path.relative_to(root).as_posix()], p
            assert registry.get_assets_by_package_name(p), p
            assert not any(path.with_suffix(ext).exists() for ext in ('.uexp','.ubulk','.uptnl')), p
        blockers = {p: sorted(refs[p] - batch) for p in batch if refs[p] - batch}
        assert not blockers, blockers
        receipt['stage'] = 'pruning'
        save_receipt(receipt)
        while batch:
            leaves = {p for p in batch if not (refs[p] & batch) - {p}}
            for p in sorted(leaves or batch):
                assert assets.delete_asset(p) and not disk(p).exists(), p
                batch.remove(p)
        verify_protected(receipt)
        for p, expected in receipt['detached'].items():
            assert digest(disk(p)) == expected, p
        receipt['stage'] = 'pruned'
        save_receipt(receipt)
        ue.log(f'ER_MAP_GENERATOR_ASSETS_PRUNED packages={len(receipt["packages"])} bytes={receipt["bytes"]}')
    else:
        assert not any(disk(p).exists() for p in retired)
        assert not any(refs.values()), {p: sorted(v) for p,v in refs.items() if v}
        for key in (*recipes, 'Village', 'Rooms', 'Town', 'Rocky'):
            template = assets.load_asset(art + 'MapTemplates/DA_' + key)
            for seed in seeds:
                assert template.validate_layout(seed), (key, seed)
        ue.log(f'ER_MAP_GENERATOR_ASSETS_VERIFIED absent={len(retired)} incoming=0 recipes=7 seeds=3')
else:
    raise ValueError(mode)
