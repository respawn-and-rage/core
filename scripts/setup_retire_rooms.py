"""Archive and remove the retired Rooms packages through Unreal Editor."""
from pathlib import Path
import hashlib
import shutil
import unreal

root = Path(unreal.Paths.convert_relative_path_to_full(unreal.Paths.project_dir()))
assets = unreal.EditorAssetLibrary
registry = unreal.AssetRegistryHelpers.get_asset_registry()
registry.search_all_assets(True)
packages = (
    '/Game/EclipseRecoil/Maps/L_Rooms',
    '/Game/EclipseRecoil/Art/MapTemplates/DA_Rooms',
    '/Game/EclipseRecoil/Art/MapTemplates/DA_Theme_Rooms',
    '/Game/EclipseRecoil/Art/MapTemplates/RoomsPCG/PCG_RoomsMacroGraph',
    '/Game/EclipseRecoil/Art/MapTemplates/RoomsPCG/DA_RoomsMacroInput',
    '/Game/EclipseRecoil/Art/MapTemplates/RoomsPCG/DA_RoomsMacroTable',
)
backup = root / 'Saved/Testing/RetiredRooms'
for package in packages:
    if not assets.does_asset_exist(package):
        continue
    external = set(assets.find_package_referencers_for_asset(package)) - set(packages)
    if external:
        raise RuntimeError(f'{package} is still referenced by {sorted(external)}')
for package in packages:
    for extension in ('.umap', '.uasset'):
        relative = Path(package.removeprefix('/Game/') + extension)
        source = root / 'Content' / relative
        if source.is_file():
            target = backup / relative
            target.parent.mkdir(parents=True, exist_ok=True)
            if not target.exists():
                shutil.copy2(source, target)
            if hashlib.sha256(source.read_bytes()).digest() != hashlib.sha256(target.read_bytes()).digest():
                raise RuntimeError(f'Backup differs for {source}')
for package in packages:
    if assets.does_asset_exist(package) and not assets.delete_asset(package):
        raise RuntimeError(f'Failed to retire {package}')
    # ObjectTools can delete the world object while retaining its empty map package.
    # Archive that file only after the registry preflight and backup verification.
    relative = Path(package.removeprefix('/Game/') + '.umap')
    source = root / 'Content' / relative
    if source.is_file():
        if source.read_bytes() != (backup / relative).read_bytes():
            raise RuntimeError(f'Map package changed during retirement: {source}')
        source.unlink()
remaining = [
    package for package in packages
    if any((root / 'Content' / (package.removeprefix('/Game/') + suffix)).is_file()
           for suffix in ('.umap', '.uasset'))
]
if remaining:
    raise RuntimeError(f'Packages remain on disk: {remaining}')
unreal.log('ER_ROOMS_RETIREMENT_PASS')
