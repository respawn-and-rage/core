"""Install the menu wall decal from Branding/icon.png through Unreal Python."""
from datetime import datetime
import hashlib
from pathlib import Path
import zipfile

import unreal as ue

root = Path(ue.Paths.project_dir())
source = root / 'Branding/icon.png'
folder = '/Game/EclipseRecoil/Art/Menu'
texture_name = 'T_MenuWallIcon'
material_name = 'M_MenuWallIcon'
assets = ue.EditorAssetLibrary
tools = ue.AssetToolsHelpers.get_asset_tools()
materials = ue.MaterialEditingLibrary


def install():
    texture_path = f'{folder}/{texture_name}'
    material_path = f'{folder}/{material_name}'
    if assets.does_asset_exist(texture_path) and assets.does_asset_exist(material_path):
        return

    protected = (source, root / 'Content/EclipseRecoil/Maps/L_MainMenu.umap')
    hashes = {path: hashlib.sha256(path.read_bytes()).digest() for path in protected}
    owned = root / 'Content/EclipseRecoil/Art/Menu'
    backup = root / 'Saved/AssetBackups' / f'MenuWallIcon-{datetime.now():%Y%m%d-%H%M%S-%f}.zip'
    backup.parent.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(backup, 'w', zipfile.ZIP_DEFLATED) as archive:
        for name in (texture_name, material_name):
            for package in owned.glob(f'{name}.*'):
                archive.write(package, package.relative_to(root))

    task = ue.AssetImportTask()
    for key, value in dict(filename=str(source), destination_path=folder,
                           destination_name=texture_name, automated=True,
                           replace_existing=True, save=False).items():
        task.set_editor_property(key, value)
    tools.import_asset_tasks([task])
    texture = assets.load_asset(texture_path)
    assert texture, 'Menu wall icon texture import failed'

    material = assets.load_asset(material_path) if assets.does_asset_exist(material_path) else (
        tools.create_asset(material_name, folder, ue.Material, ue.MaterialFactoryNew()))
    assert material, 'Menu wall icon material creation failed'
    material.set_editor_property('material_domain', ue.MaterialDomain.MD_DEFERRED_DECAL)
    material.set_editor_property('blend_mode', ue.BlendMode.BLEND_TRANSLUCENT)
    materials.delete_all_material_expressions(material)
    sample = materials.create_material_expression(material, ue.MaterialExpressionTextureSample, -320, 0)
    sample.set_editor_property('texture', texture)
    materials.connect_material_property(sample, 'RGB', ue.MaterialProperty.MP_BASE_COLOR)
    materials.connect_material_property(sample, 'A', ue.MaterialProperty.MP_OPACITY)
    materials.recompile_material(material)

    for asset in (texture, material):
        assert assets.save_loaded_asset(asset, False), asset.get_path_name()
    assert all(hashlib.sha256(path.read_bytes()).digest() == digest for path, digest in hashes.items())
    ue.log(f'ER_MENU_WALL_ICON_INSTALLED backup={backup}')


install()
