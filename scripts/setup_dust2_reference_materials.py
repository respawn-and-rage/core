"""Create the local offline prototype finishes from prepare-dust2-reference.py output."""
from pathlib import Path
import unreal as ue

root = '/Game/LocalAlleysReference'
source = Path(ue.Paths.project_saved_dir())/'References/OfflineAlleys'
tools = ue.AssetToolsHelpers.get_asset_tools()
edit = ue.MaterialEditingLibrary
ue.EditorAssetLibrary.make_directory(root)
textures = []
for i in range(34):
    name = f'material_{i}'
    texture = ue.load_asset(f'{root}/{name}')
    if not texture:
        task = ue.AssetImportTask()
        task.filename = str((source / (name+'.png')).resolve())
        task.destination_path = root
        task.automated = True
        task.save = True
        tools.import_asset_tasks([task])
        texture = ue.load_asset(f'{root}/{name}')
    if not texture:
        raise RuntimeError(f'Missing texture {i}')
    textures.append(texture)
base = ue.load_asset(root+'/M_Reference')
if not base:
    base = tools.create_asset('M_Reference',root,ue.Material,ue.MaterialFactoryNew())
    sample = edit.create_material_expression(base,ue.MaterialExpressionTextureSampleParameter2D)
    sample.set_editor_property('parameter_name','Albedo')
    sample.set_editor_property('texture',textures[0])
    edit.connect_material_property(sample,'RGB',ue.MaterialProperty.MP_BASE_COLOR)
    edit.recompile_material(base)
    ue.EditorAssetLibrary.save_loaded_asset(base,False)
for i,texture in enumerate(textures):
    name = f'MI_Reference_{i}'
    instance = ue.load_asset(f'{root}/{name}') or tools.create_asset(name,root,ue.MaterialInstanceConstant,ue.MaterialInstanceConstantFactoryNew())
    edit.set_material_instance_parent(instance,base)
    edit.set_material_instance_texture_parameter_value(instance,'Albedo',texture)
    if not ue.EditorAssetLibrary.save_loaded_asset(instance,False):
        raise RuntimeError(f'Cannot save {name}')
ue.log('ER_REFERENCE_MATERIALS_READY count=34')
