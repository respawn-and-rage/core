"""Audit or remove superseded Sketchfab imports through the Unreal editor."""
from datetime import datetime
from hashlib import file_digest
import json
import os
from pathlib import Path
from zipfile import ZIP_DEFLATED, ZipFile

import unreal as ue

root = Path(ue.Paths.project_dir()).resolve()
content = root / 'Assets/weapons/Content'
prefix = '/Game/EclipseRecoil/Weapons/Sketchfab/'
revisions = {
    'Assault': ('V2', 'V3'), 'Carbine': ('V2',), 'HE': (),
    'Knife': ('V2',), 'Launcher': ('V2',), 'Pistol': ('V2',),
    'Shotgun': ('V2',), 'SMG': ('V2', 'V3'), 'Sniper': ('V2',),
}
launcher_stale = {'M_Launcher_Lens', 'M_Launcher_Parte05_2',
    'Textures/T_Launcher_Parte05_2_Diffuse', 'Textures/T_Launcher_Parte05_2_Glossiness',
    'Textures/T_Launcher_Parte05_2_Normal_DirectX'}
report_path = root / 'Saved/AssetAudit/retire-weapon-imports.json'
apply = os.environ.get('ER_RETIRE_WEAPON_IMPORTS') == '1'
registry = ue.AssetRegistryHelpers.get_asset_registry()
registry.search_all_assets(True)
registry.wait_for_completion()
options = ue.AssetRegistryDependencyOptions(
    include_hard_package_references=True, include_soft_package_references=True,
    include_searchable_names=False, include_soft_management_references=True,
    include_hard_management_references=True)
files = {'/Game/' + file.relative_to(content).with_suffix('').as_posix(): file
         for file in content.rglob('*.uasset')}


def superseded(package):
    if not package.startswith(prefix):
        return False
    weapon, name = package.removeprefix(prefix).split('/', 1)
    if weapon not in revisions:
        return False
    return (name.startswith(tuple(v + '/' for v in revisions[weapon]))
            or ('/' not in name and name.startswith('SK_' + weapon))
            or (weapon == 'Launcher' and name in launcher_stale))


def digest(path):
    with path.open('rb') as stream:
        return file_digest(stream, 'sha256').hexdigest()


eligible = {name for name in files if superseded(name)}
refs = {name: set(map(str, registry.get_referencers(name, options) or ())) for name in eligible}
batch = eligible.copy()
while blocked := {name for name in batch if refs[name] - batch}:
    batch -= blocked
report = {
    'packages': {name: files[name].relative_to(root).as_posix() for name in sorted(batch)},
    'retained': {name: sorted(refs[name] - batch) for name in sorted(eligible - batch)},
    'bytes': sum(files[name].stat().st_size for name in batch),
    'deleted': False,
}
report_path.parent.mkdir(parents=True, exist_ok=True)
report_path.write_text(json.dumps(report, indent=2) + '\n')
ue.log(f'ER_WEAPON_RETIRE_PLAN packages={len(batch)} bytes={report["bytes"]}')
if apply and batch:
    for name in batch:
        path = files[name]
        assert registry.get_assets_by_package_name(name), name
        assert not any(path.with_suffix(ext).exists() for ext in ('.uexp', '.ubulk', '.uptnl')), path
    archive = root / 'Saved/AssetBackups' / f'Weapon-imports-{datetime.now():%Y%m%d-%H%M%S-%f}.zip'
    archive.parent.mkdir(parents=True, exist_ok=True)
    hashes = {name: digest(file) for name, file in files.items()}
    with ZipFile(archive, 'x', ZIP_DEFLATED, compresslevel=1) as backup:
        for name, rel in report['packages'].items():
            backup.write(files[name], rel)
    with ZipFile(archive) as backup:
        for name, rel in report['packages'].items():
            with backup.open(rel) as stream:
                assert file_digest(stream, 'sha256').hexdigest() == hashes[name] == digest(files[name]), rel
    assets = ue.EditorAssetLibrary
    # Remove leaf referencers first, leaving mutually referenced orphaned
    # skeletal imports to Unreal's editor deletion API.
    remaining = batch.copy()
    while remaining:
        leaves = {name for name in remaining if not (refs[name] & remaining) - {name}}
        for name in sorted(leaves or remaining):
            assert assets.delete_asset(name), name
            remaining.remove(name)
    for name, file in files.items():
        if name in batch:
            assert not file.exists(), name
        else:
            assert digest(file) == hashes[name], name
    report.update(deleted=True, archive=str(archive))
    report_path.write_text(json.dumps(report, indent=2) + '\n')
    ue.log(f'ER_WEAPON_IMPORTS_REMOVED packages={len(batch)} bytes={report["bytes"]}')
