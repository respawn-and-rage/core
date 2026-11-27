"""Install the supplied team logos as Tactical Operator chest emblems."""
from datetime import datetime
from hashlib import sha256
from pathlib import Path
from zipfile import ZipFile, ZIP_DEFLATED

import unreal as ue

assets = ue.EditorAssetLibrary
edit = ue.MaterialEditingLibrary
tools = ue.AssetToolsHelpers.get_asset_tools()
root = Path(ue.Paths.project_dir()).resolve()
folder = '/Game/EclipseRecoil/Characters/Teams/TacticalOperator/Shared'
teams = ('Alpha', 'Omega')
textures = {team: '/Game/EclipseRecoil/Art/TeamGraffiti/T_Graffiti' + team for team in teams}
materials = {team: folder + '/M_ChestEmblem' + team for team in teams}
catalog = '/Game/EclipseRecoil/Core/BP_ERCharacter'


def package_file(path):
    return (root / 'Content' / path.removeprefix('/Game/')).with_suffix('.uasset')


def load(path):
    asset = assets.load_asset(path)
    assert asset, path
    return asset


def save(asset):
    assert assets.save_loaded_asset(asset, False), asset.get_path_name()


protected = [package_file(path) for path in (*textures.values(), folder.removesuffix('/Shared') + '/SK_TacticalOperator')]
hashes = {path: sha256(path.read_bytes()).hexdigest() for path in protected}
backup = root / 'Saved/AssetBackups' / ('VestEmblems-' + datetime.now().strftime('%Y%m%d-%H%M%S-%f') + '.zip')
backup.parent.mkdir(parents=True, exist_ok=True)
with ZipFile(backup, 'w', ZIP_DEFLATED) as archive:
    for path in (catalog, *materials.values()):
        filename = package_file(path)
        if filename.exists():
            archive.write(filename, filename.relative_to(root))

blueprint = load(catalog)
defaults = ue.get_default_object(blueprint.generated_class())
changed = False
for team in teams:
    path = materials[team]
    if assets.does_asset_exist(path):
        material = load(path)
    else:
        material = tools.create_asset(path.rsplit('/', 1)[1], folder, ue.Material, ue.MaterialFactoryNew())
        material.set_editor_property('blend_mode', ue.BlendMode.BLEND_MASKED)
        sample = edit.create_material_expression(material, ue.MaterialExpressionTextureSample, -300, 0)
        sample.set_editor_property('texture', load(textures[team]))
        assert edit.connect_material_property(sample, 'RGB', ue.MaterialProperty.MP_BASE_COLOR)
        assert edit.connect_material_property(sample, 'A', ue.MaterialProperty.MP_OPACITY_MASK)
        roughness = edit.create_material_expression(material, ue.MaterialExpressionConstant, -300, 180)
        roughness.set_editor_property('r', .9)
        assert edit.connect_material_property(roughness, '', ue.MaterialProperty.MP_ROUGHNESS)
        edit.recompile_material(material)
        save(material)
    prop = team.lower() + '_chest_emblem'
    if defaults.get_editor_property(prop) != material:
        defaults.set_editor_property(prop, material)
        changed = True

if changed:
    ue.BlueprintEditorLibrary.compile_blueprint(blueprint)
    save(blueprint)

defaults = ue.get_default_object(blueprint.generated_class())
assert all(defaults.get_editor_property(team.lower() + '_chest_emblem') == load(materials[team]) for team in teams)
assert all(sha256(path.read_bytes()).hexdigest() == digest for path, digest in hashes.items())
ue.log('ER_VEST_EMBLEMS_COMPLETE backup=' + str(backup))
