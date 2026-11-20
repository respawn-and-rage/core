"""Remove the old single-mesh recon case once the animated parts are installed."""
from datetime import datetime
from hashlib import file_digest
import os
from pathlib import Path
from zipfile import ZipFile

import unreal as ue


root = Path(ue.Paths.project_dir()).resolve()
content = root / 'Assets/maps/Content'
folder = '/Game/EclipseRecoil/Art/Recon/'
retired = folder + 'SM_ReconCase'
target = content / (retired.removeprefix('/Game/') + '.uasset')
assets = ue.EditorAssetLibrary


def digest(path):
    with path.open('rb') as stream:
        return file_digest(stream, 'sha256').hexdigest()


registry = ue.AssetRegistryHelpers.get_asset_registry()
registry.search_all_assets(True)
registry.wait_for_completion()
options = ue.AssetRegistryDependencyOptions(include_hard_package_references=True,
    include_soft_package_references=True, include_searchable_names=False,
    include_soft_management_references=True, include_hard_management_references=True)
referencers = list(registry.get_referencers(retired, options) or ())
assert not referencers, referencers

blueprint = assets.load_asset(folder + 'BP_ReconBase')
defaults = ue.get_default_object(blueprint.generated_class())
for property_name, part in (('case', 'Lower'), ('lid', 'Upper'), ('lock', 'Lock')):
    mesh = defaults.get_editor_property(property_name).get_editor_property('static_mesh')
    assert mesh and mesh.get_path_name().split('.')[0] == retired + part, property_name

if os.environ.get('ER_RETIRE_COMBINED_RECON_CASE') == 'prune' and target.is_file():
    assert registry.get_assets_by_package_name(retired)
    assert not any(target.with_suffix(ext).exists() for ext in ('.uexp', '.ubulk', '.uptnl'))
    protected = {path: digest(path) for path in content.rglob('*')
                 if path.suffix in ('.uasset', '.umap') and path != target}
    size = target.stat().st_size
    path_in_backup = target.relative_to(content).as_posix()
    expected = digest(target)
    backup = root.parent / 'asset-backups' / f'Combined-recon-case-{datetime.now():%Y%m%d-%H%M%S-%f}.zip'
    backup.parent.mkdir(parents=True, exist_ok=True)
    with ZipFile(backup, 'x') as archive:
        archive.write(target, path_in_backup)
    with ZipFile(backup) as archive, archive.open(path_in_backup) as stream:
        assert file_digest(stream, 'sha256').hexdigest() == expected
    assert assets.delete_asset(retired) and not target.exists()
    for path, expected in protected.items():
        assert digest(path) == expected, path
    ue.log(f'ER_COMBINED_RECON_CASE_PRUNED bytes={size} backup={backup}')
else:
    assert not target.exists() and not registry.get_assets_by_package_name(retired)
    ue.log('ER_COMBINED_RECON_CASE_VERIFIED absent=1 referencers=0 active_parts=3')
