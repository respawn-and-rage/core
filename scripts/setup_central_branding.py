"""Install the game logo decal and bind both marks to BP_ReconDirector."""
from datetime import datetime
import hashlib
from pathlib import Path
import zipfile

import unreal as ue

root = Path(ue.Paths.project_dir())
source = root / 'Branding/logo.png'
folder = '/Game/EclipseRecoil/Art/TeamGraffiti'
texture_path = f'{folder}/T_CentralLogo'
material_path = f'{folder}/M_CentralLogo'
assets = ue.EditorAssetLibrary
tools = ue.AssetToolsHelpers.get_asset_tools()
materials = ue.MaterialEditingLibrary


def install():
    director = assets.load_asset('/Game/EclipseRecoil/Art/Recon/BP_ReconDirector')
    icon = assets.load_asset('/Game/EclipseRecoil/Art/Menu/M_MenuWallIcon')
    assert director and icon, 'Install the Recon and menu wall icon assets first'
    default = ue.get_default_object(director.generated_class())
    texture = assets.load_asset(texture_path) if assets.does_asset_exist(texture_path) else None
    logo = assets.load_asset(material_path) if assets.does_asset_exist(material_path) else None
    if texture and logo and default.get_editor_property('central_logo') == logo and (
            default.get_editor_property('central_icon') == icon):
        ue.log('ER_CENTRAL_BRANDING_ASSETS_READY')
        return

    art = root / 'Content/EclipseRecoil/Art'
    protected = (source, root / 'Branding/icon.png', art / 'Menu/M_MenuWallIcon.uasset',
                 art / 'Menu/T_MenuWallIcon.uasset')
    hashes = {path: hashlib.sha256(path.read_bytes()).digest() for path in protected}
    backup = root / 'Saved/AssetBackups' / f'CentralBranding-{datetime.now():%Y%m%d-%H%M%S-%f}.zip'
    backup.parent.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(backup, 'w', compression=zipfile.ZIP_DEFLATED) as archive:
        for relative in ('Recon/BP_ReconDirector.uasset', 'TeamGraffiti/T_CentralLogo.uasset',
                         'TeamGraffiti/M_CentralLogo.uasset'):
            package = art / relative
            if package.is_file():
                archive.write(package, package.relative_to(root))
                assert archive.read(str(package.relative_to(root))) == package.read_bytes()

    if not texture or not logo:
        task = ue.AssetImportTask()
        for key, value in dict(filename=str(source), destination_path=folder,
                               destination_name='T_CentralLogo', automated=True,
                               replace_existing=True, save=False).items():
            task.set_editor_property(key, value)
        tools.import_asset_tasks([task])
        texture = assets.load_asset(texture_path)
        logo = logo or tools.create_asset('M_CentralLogo', folder, ue.Material, ue.MaterialFactoryNew())
        assert texture and logo, 'Central logo import failed'
        logo.set_editor_property('material_domain', ue.MaterialDomain.MD_DEFERRED_DECAL)
        logo.set_editor_property('blend_mode', ue.BlendMode.BLEND_TRANSLUCENT)
        materials.delete_all_material_expressions(logo)
        sample = materials.create_material_expression(logo, ue.MaterialExpressionTextureSample, -320, 0)
        sample.set_editor_property('texture', texture)
        materials.connect_material_property(sample, 'RGB', ue.MaterialProperty.MP_BASE_COLOR)
        materials.connect_material_property(sample, 'A', ue.MaterialProperty.MP_OPACITY)
        materials.recompile_material(logo)
        for asset in (texture, logo):
            assert assets.save_loaded_asset(asset, False), asset.get_path_name()

    default.set_editor_property('central_logo', logo)
    default.set_editor_property('central_icon', icon)
    ue.BlueprintEditorLibrary.compile_blueprint(director)
    default = ue.get_default_object(director.generated_class())
    assert default.get_editor_property('central_logo') == logo
    assert default.get_editor_property('central_icon') == icon
    assert assets.save_loaded_asset(director, False)
    assert all(hashlib.sha256(path.read_bytes()).digest() == digest for path, digest in hashes.items())
    ue.log(f'ER_CENTRAL_BRANDING_ASSETS_READY backup={backup}')


install()
