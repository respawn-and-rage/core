"""Rebind legacy editor previews and remove archived, unreferenced Paragon packages."""
from datetime import datetime
from hashlib import file_digest
import json
import os
from pathlib import Path
from zipfile import ZIP_DEFLATED, ZipFile

import unreal as u

root = Path(u.Paths.project_dir()).resolve()
content = root / 'Assets/characters/Content'
teams = '/Game/EclipseRecoil/Characters/Teams/'
old_rig = teams + 'Alpha/FirstPerson/SK_ER_Twinblast_Alpha_Officer_Forearms'
old_materials = teams + 'Alpha/Skins/BelicaArmor/'
operator = teams + 'FieldOperator/SK_FieldOperator_Forearms'
mode = os.environ.get('ER_PARAGON_MODE', 'audit')
registry = u.AssetRegistryHelpers.get_asset_registry()
registry.search_all_assets(True)
registry.wait_for_completion()
options = u.AssetRegistryDependencyOptions(
    include_hard_package_references=True, include_soft_package_references=True,
    include_searchable_names=False, include_soft_management_references=True,
    include_hard_management_references=True)
assets = u.EditorAssetLibrary
files = {('/Game/' + path.relative_to(content).with_suffix('').as_posix()): path
         for path in content.rglob('*') if path.suffix in ('.uasset', '.umap')}
batch = {name for name in files if name.startswith(('/Game/Paragon', teams+'Alpha/', teams+'Omega/'))
         or name == teams+'Gear/SM_ER_DrongoMask'}
refs = {name: set(map(str, registry.get_referencers(name, options))) for name in batch}
folder = root/'Saved/AssetAudit'
folder.mkdir(parents=True, exist_ok=True)


def archive_paths(paths, label):
    backup = root/'Saved/AssetBackups'/f'Paragon-{label}-{datetime.now():%Y%m%d-%H%M%S-%f}.zip'
    backup.parent.mkdir(parents=True, exist_ok=True)
    hashes = {}
    with ZipFile(backup, 'x', ZIP_DEFLATED, compresslevel=1) as archive:
        for path in sorted(paths):
            name = path.relative_to(root).as_posix()
            archive.write(path, name)
            with path.open('rb') as source:
                hashes[name] = file_digest(source, 'sha256').hexdigest()
    with ZipFile(backup) as archive:
        for name, digest in hashes.items():
            with archive.open(name) as entry:
                assert file_digest(entry, 'sha256').hexdigest() == digest, name
    return backup, hashes


if mode == 'detach':
    old_refs = refs.get(old_rig, set()) - batch
    materials = {name for name in batch if name.startswith(old_materials)
                 and any('/KnifeGripEditing/' in ref for ref in refs[name])}
    preview_refs = {ref for name in materials for ref in refs[name] - batch}
    targets = old_refs | preview_refs
    if targets:
        archive_paths([root/'Content'/(p.removeprefix('/Game/')+'.uasset') for p in targets], 'previews')
        replacement = assets.load_asset(operator)
        slots = {str(slot.material_slot_name): slot.material_interface for slot in replacement.materials}
        for package in sorted(targets):
            asset = assets.load_asset(package)
            assert asset, package
            if package in old_refs:
                source = assets.load_asset(old_rig)
                assert isinstance(asset, (u.Skeleton, u.AnimationAsset)), package
                assert source.skeleton == replacement.skeleton
                if isinstance(asset, u.Skeleton):
                    assert u.ERCharacter.set_first_person_skeleton_preview(asset, replacement)
                else:
                    asset.set_preview_skeletal_mesh(replacement)
                assert u.ERCharacter.replace_owned_asset_references(asset, [source], [replacement])
            if package in preview_refs:
                assert '/KnifeGripEditing/' in package and isinstance(asset, u.SkeletalMesh), package
                for material in sorted(materials):
                    if package not in refs[material]:
                        continue
                    name = material.rsplit('/', 1)[-1]
                    slot = 'RebuildHide' if 'arms' in name else 'RebuildShell' if 'facemask' in name else 'RebuildTextile'
                    assert u.ERCharacter.replace_owned_asset_references(
                        asset, [assets.load_asset(material)], [slots[slot]])
            assert assets.save_loaded_asset(asset, False), package
    u.log(f'ER_PARAGON_PREVIEWS rebound={len(targets)}')
else:
    assert mode in ('audit', 'prune'), mode
    removable = set(batch)
    while blocked := {name for name in removable if refs[name] - removable}:
        removable -= blocked
    plan = {'retained': {name: sorted(refs[name]-removable) for name in sorted(batch-removable)},
            'removed_packages': {name: files[name].relative_to(root).as_posix() for name in sorted(removable)},
            'bytes': sum(files[name].stat().st_size for name in removable), 'deleted': False}
    plan_path = folder/'paragon-retirement.json'
    plan_path.write_text(json.dumps(plan, indent=2)+'\n')
    u.log(f'ER_PARAGON_PLAN removable={len(removable)} retained={len(batch-removable)} bytes={plan["bytes"]}')
    if mode == 'prune' and removable:
        paths = [files[name] for name in removable]
        for path in paths:
            assert not any(path.with_suffix(ext).exists() for ext in ('.uexp', '.ubulk', '.uptnl')), path
        backup, hashes = archive_paths(paths, 'packages')
        receipt = {'verified': True, 'archive': str(backup), 'hashes': hashes}
        (folder/'paragon-backup-manifest.json').write_text(json.dumps(receipt, indent=2)+'\n')
        for name, digest in hashes.items():
            with (root/name).open('rb') as source:
                assert file_digest(source, 'sha256').hexdigest() == digest, name
        assert u.ERCharacter.delete_unloaded_paragon_packages(sorted(removable))
        assert all(not path.exists() for path in paths)
        plan.update(deleted=True, archive=str(backup))
        plan_path.write_text(json.dumps(plan, indent=2)+'\n')
        u.log(f'ER_PARAGON_REMOVED packages={len(removable)}')
