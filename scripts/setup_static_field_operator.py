"""Import the original static Field Operator and create its standalone Depot study.

Run in Unreal Python. Editable art and tiled maps live in the private character
bundle, under SourceAssets/FieldOperator. Only the study folder is written.
"""
import hashlib
import json
from datetime import datetime
from pathlib import Path
from zipfile import ZipFile, ZIP_DEFLATED

import unreal as ue

project = Path(ue.Paths.convert_relative_path_to_full(ue.Paths.project_dir()))
study = 'FieldOperatorRebuild' if ue.SystemLibrary.parse_param(ue.SystemLibrary.get_command_line(), 'ERFieldOperatorRebuild') else 'FieldOperator'
source = project / 'Assets/characters/SourceAssets' / study
folder = '/Game/EclipseRecoil/Characters/Studies/' + study
target = project / 'Content' / folder.removeprefix('/Game/')
depot = '/Game/EclipseRecoil/Maps/L_Depot'
depot_file = project / 'Content/EclipseRecoil/Maps/L_Depot.umap'
protected = [depot_file, *(project / 'Content/EclipseRecoil/Core').glob('*.uasset')]
def digest(file):
    return hashlib.sha256(file.read_bytes()).digest()
before = {file: digest(file) for file in protected}
if target.exists():
    backups = project / 'Saved/AssetBackups'
    backups.mkdir(parents=True, exist_ok=True)
    with ZipFile(backups / (study + '-' + datetime.now().strftime('%Y%m%d-%H%M%S-%f') + '.zip'), 'w', ZIP_DEFLATED) as backup:
        for file in target.rglob('*'):
            if file.is_file():
                backup.write(file, file.relative_to(target))

lib = ue.EditorAssetLibrary
edit = ue.MaterialEditingLibrary
tools = ue.AssetToolsHelpers.get_asset_tools()
lib.make_directory(folder)
def import_file(filename, options=None):
    task = ue.AssetImportTask()
    task.set_editor_property('filename', str(filename))
    task.set_editor_property('destination_path', folder)
    task.set_editor_property('automated', True)
    task.set_editor_property('replace_existing', True)
    if options:
        task.set_editor_property('options', options)
    tools.import_asset_tasks([task])
    asset = lib.load_asset(folder + '/' + filename.stem)
    assert asset, filename
    return asset

options = ue.FbxImportUI()
for prop, value in dict(automated_import_should_detect_type=False, import_as_skeletal=False,
                        mesh_type_to_import=ue.FBXImportType.FBXIT_STATIC_MESH, import_mesh=True,
                        import_materials=False, import_textures=False).items():
    options.set_editor_property(prop, value)
data = options.get_editor_property('static_mesh_import_data')
for prop, value in dict(combine_meshes=True, auto_generate_collision=False,
                        generate_lightmap_u_vs=False, import_mesh_lods=False,
                        vertex_color_import_option=ue.VertexColorImportOption.REPLACE).items():
    data.set_editor_property(prop, value)
mesh = import_file(source / ('SM_' + study + '.fbx'), options)
assert isinstance(mesh, ue.StaticMesh) and mesh.get_num_lods() == 1
assert 182 < 2 * mesh.get_bounds().box_extent.z < 187, mesh.get_bounds()
surfaces = json.loads((source / 'surfaces.json').read_text())
textures = {}
texture_names = {spec[key] for spec in surfaces.values() for key in ('color', 'normal') if spec[key]}
rough_maps={spec['roughness_texture'] for spec in surfaces.values() if 'roughness_texture' in spec}
for texture_name in sorted(texture_names | rough_maps):
    path = source / (texture_name + '.png')
    texture = import_file(path)
    if path.stem.endswith('_N'):
        texture.set_editor_property('compression_settings', ue.TextureCompressionSettings.TC_NORMALMAP)
        texture.set_editor_property('srgb', False)
        texture.set_editor_property('flip_green_channel', True)
    if texture_name in rough_maps:
        texture.set_editor_property('compression_settings', ue.TextureCompressionSettings.TC_MASKS)
        texture.set_editor_property('srgb', False)
    lib.save_loaded_asset(texture)
    textures[path.stem] = texture
def expression(material, cls, x, y):
    return edit.create_material_expression(material, cls, x, y)
# Unreal preserves slot indices on reimport, including slots from discarded accessories.
slots = mesh.get_editor_property('static_materials')
current = {str(slot.get_editor_property('imported_material_slot_name')): i for i, slot in enumerate(slots)}
assert set(surfaces).issubset(current) and mesh.get_num_sections(0) == len(surfaces)
for name, spec in surfaces.items():
    index = current[name]
    asset_name = 'M_OP_' + name
    path = folder + '/' + asset_name
    mat = lib.load_asset(path) if lib.does_asset_exist(path) else tools.create_asset(asset_name, folder, ue.Material, ue.MaterialFactoryNew())
    edit.delete_all_material_expressions(mat)
    use_finish = spec.get('vertex_finish', True)
    if use_finish:
        finish = expression(mat, ue.MaterialExpressionVertexColor, -750, -220)
        dust = expression(mat, ue.MaterialExpressionLinearInterpolate, -220, -150)
        tint = expression(mat, ue.MaterialExpressionConstant3Vector, -530, -380)
        tint.set_editor_property('constant', ue.LinearColor(.23, .206, .17, 1))
        assert edit.connect_material_expressions(tint, '', dust, 'B')
        assert edit.connect_material_expressions(finish, 'G', dust, 'Alpha')
        shade = expression(mat, ue.MaterialExpressionLinearInterpolate, -200, -420)
        shade.set_editor_property('const_a', .5)
        shade.set_editor_property('const_b', 1.)
        assert edit.connect_material_expressions(finish, 'R', shade, 'Alpha')
        shaded_color = expression(mat, ue.MaterialExpressionMultiply, 40, -170)
        assert edit.connect_material_expressions(dust, '', shaded_color, 'A')
        assert edit.connect_material_expressions(shade, '', shaded_color, 'B')
        assert edit.connect_material_property(shaded_color, '', ue.MaterialProperty.MP_BASE_COLOR)
        assert edit.connect_material_property(finish, 'R', ue.MaterialProperty.MP_AMBIENT_OCCLUSION)
    for i, (key, prop) in enumerate([('color',ue.MaterialProperty.MP_BASE_COLOR),('normal',ue.MaterialProperty.MP_NORMAL)]):
        if spec[key]:
            node = expression(mat, ue.MaterialExpressionTextureSample, -320, i * 250)
            node.set_editor_property('texture', textures[spec[key]])
            if key == 'normal':
                node.set_editor_property('sampler_type', ue.MaterialSamplerType.SAMPLERTYPE_NORMAL)
                assert edit.connect_material_property(node, 'RGB', prop)
            elif use_finish:
                assert edit.connect_material_expressions(node, 'RGB', dust, 'A')
            else:
                assert edit.connect_material_property(node, 'RGB', prop)
    for i,(key,prop) in enumerate([('roughness',ue.MaterialProperty.MP_ROUGHNESS),('metallic',ue.MaterialProperty.MP_METALLIC)]):
        if key=='roughness' and spec.get('roughness_texture'):
            node=expression(mat,ue.MaterialExpressionTextureSample,-320,500)
            node.set_editor_property('texture',textures[spec['roughness_texture']])
            node.set_editor_property('sampler_type',ue.MaterialSamplerType.SAMPLERTYPE_MASKS)
            assert edit.connect_material_property(node,'R',prop)
            continue
        node = expression(mat, ue.MaterialExpressionConstant, -320, 500+i*120)
        node.set_editor_property('r', spec[key])
        assert edit.connect_material_property(node, '', prop)
    edit.recompile_material(mat)
    assert lib.save_loaded_asset(mat)
    mesh.set_material(index, mat)
assert lib.save_loaded_asset(mesh)

# Save a new world from the untouched Depot source. Its default camera is the
# full-figure view. The other cameras are available for runtime captures.
level = ue.get_editor_subsystem(ue.LevelEditorSubsystem)
actors = ue.get_editor_subsystem(ue.EditorActorSubsystem)
assert level.load_level(depot)
world = ue.get_editor_subsystem(ue.UnrealEditorSubsystem).get_editor_world()
world.get_world_settings().set_editor_property('default_game_mode', ue.GameModeBase)
location = ue.Vector(-865,-315,0)
op = actors.spawn_actor_from_class(ue.StaticMeshActor, location)
op.static_mesh_component.set_static_mesh(mesh)
op.set_actor_label('Field Operator - A pose')
# The authored -Y front imports as +Y. Keep the study facing the same camera
# regardless of the stance or how far the heels extend behind the body.
op.set_actor_rotation(ue.Rotator(pitch=0, yaw=90, roll=0), False)
cameras = {}
views = [
    ('Figure', (-355, -100, 124), (0, 0, 95), 57),
    ('Mask', (-162, -76, 167), (0, 0, 157), 39),
    ('Distance', (-1485, -212, 162), (0, 0, 96), 78),
    ('Glove', (-94, 112, 102), (-4, 42, 91), 27),
    ('Boots', (-160, 68, 43), (7, 0, 18), 43),
]
if study == 'FieldOperatorRebuild':
    views.extend([
        ('Fronte', (-400, 0, 93), (0, 0, 93), 52),
        ('Lato', (0, 400, 93), (0, 0, 93), 52),
        ('Giubbotto', (-165, -28, 143), (0, 0, 135), 36),
    ])
for name, offset, aim, fov in views:
    pos = location + ue.Vector(*offset)
    look = ue.MathLibrary.find_look_at_rotation(pos, location + ue.Vector(*aim))
    cam = actors.spawn_actor_from_class(ue.CameraActor,pos,look)
    cam.set_actor_label('Field Operator - '+name)
    camera = cam.get_component_by_class(ue.CameraComponent)
    camera.set_editor_property('field_of_view',fov)
    camera.set_editor_property('constrain_aspect_ratio',False)
    if name == 'Figure':
        cam.set_editor_property('auto_activate_for_player',ue.AutoReceiveInput.PLAYER0)
    cameras[name] = cam.get_name()
preview = folder + '/L_' + study + '_Depot'
assert ue.EditorLoadingAndSavingUtils.save_map(world,preview)
assert all(digest(path)==val for path,val in before.items())
meta=project/'Saved/Testing'/study/'cameras.json'
meta.parent.mkdir(parents=True,exist_ok=True)
meta.write_text(json.dumps(cameras))
ue.log(f'FIELD_OPERATOR_READY bounds={mesh.get_bounds()} cameras={cameras} preview={preview}')
