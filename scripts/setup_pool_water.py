"""Create the owned, translucent, collision-free pool surface finish in Unreal."""
from pathlib import Path
import hashlib
import shutil
import unreal as ue

folder = "/Game/EclipseRecoil/Art/OutdoorBackdrop"
path = f"{folder}/M_PoolWater"
assets = ue.EditorAssetLibrary
graph = ue.MaterialEditingLibrary
revision = "3"
material = assets.load_asset(path) if assets.does_asset_exist(path) else None
if not material or assets.get_metadata_tag(material, "ERPoolWaterRevision") != revision:
    if material:
        source = Path(ue.Paths.convert_relative_path_to_full(ue.Paths.project_content_dir())) / f"{path.removeprefix('/Game/')}.uasset"
        backup = Path(ue.Paths.convert_relative_path_to_full(ue.Paths.project_saved_dir())) / f"Backups/OutdoorBackdrop/M_PoolWater.before-v{revision}.uasset"
        if not backup.exists():
            backup.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(source, backup)
            if hashlib.sha256(source.read_bytes()).digest() != hashlib.sha256(backup.read_bytes()).digest():
                raise RuntimeError("Pool material backup did not verify")
        # The map class roots this material at startup. Rewire its outputs
        # below without destroying rooted v1 nodes in the commandlet.
    else:
        material = ue.AssetToolsHelpers.get_asset_tools().create_asset("M_PoolWater", folder, ue.Material, ue.MaterialFactoryNew())
    material.set_editor_property("blend_mode", ue.BlendMode.BLEND_TRANSLUCENT)
    material.set_editor_property("shading_model", ue.MaterialShadingModel.MSM_UNLIT)
    material.set_editor_property("two_sided", True)

    def node(kind, x, y, **properties):
        result = graph.create_material_expression(material, kind, x, y - 1900)
        for key, value in properties.items():
            result.set_editor_property(key, value)
        return result

    # Scroll the same mipmapped normal map twice, in world centimetres.
    # Rotate the second sample and its slopes together to break repetition.
    normal = ue.load_object(None, "/Engine/Functions/Engine_MaterialFunctions02/ExampleContent/Textures/water_n.water_n")
    if not normal or normal.get_editor_property("compression_settings") != ue.TextureCompressionSettings.TC_NORMALMAP:
        raise RuntimeError("Missing engine water normal")
    position = node(ue.MaterialExpressionWorldPosition, -1440, -180)
    time = node(ue.MaterialExpressionTime, -1440, 40)

    def custom(code, inputs, output_type, x, y):
        shader = node(ue.MaterialExpressionCustom, x, y, code=code, output_type=output_type)
        fields = []
        for name in inputs:
            field = ue.CustomInput()
            field.set_editor_property("input_name", name)
            fields.append(field)
        shader.set_editor_property("inputs", fields)
        for name, source_node in inputs.items():
            if not graph.connect_material_expressions(source_node, "", shader, name):
                raise RuntimeError(f"Could not connect water input {name}")
        return shader

    def ripple(code, y):
        uv = custom(code, {"P": position, "Seconds": time}, ue.CustomMaterialOutputType.CMOT_FLOAT2, -1160, y)
        sample = node(ue.MaterialExpressionTextureSample, -840, y, texture=normal,
                      sampler_type=ue.MaterialSamplerType.SAMPLERTYPE_NORMAL)
        if not graph.connect_material_expressions(uv, "", sample, ""):
            raise RuntimeError("Could not connect water UVs")
        return sample

    # Vary just the shading normal. The underlying collision and surface
    # never move. DepthFade samples opaque depth, including posts and banks.
    waves = """
float2 slope = .33*LongWave.xy + .21*float2(Chop.y,-Chop.x);
float facing = saturate(abs(ToEye.z + dot(slope,ToEye.xy)));
float rim = 1.0-facing;
float sky = rim*rim*rim;
float3 body = lerp(float3(.061,.21,.19),float3(.009,.058,.067),ThroughWater);
float3 tint = lerp(body,float3(.21,.32,.41),sky);
float shimmer = saturate((dot(slope,float2(.58,.82))-.087)*9.);
tint += (.15 + .32*rim)*shimmer*shimmer;
float opacity = saturate(ThroughWater*12.)*(.25+.42*ThroughWater+.14*sky);
return float4(tint,opacity);
"""
    inputs = {
        "LongWave": ripple("return P.xy/810.0 + Seconds*float2(.019,.011);", -420),
        "Chop": ripple("return float2(-P.y,P.x)/326.0 + Seconds*float2(.027,-.023);", -80),
        "ToEye": node(ue.MaterialExpressionCameraVectorWS, -840, 240),
        "ThroughWater": node(ue.MaterialExpressionDepthFade, -840, 410, fade_distance_default=130.0),
    }
    shader = custom(waves, inputs, ue.CustomMaterialOutputType.CMOT_FLOAT4, -490, 0)
    for color, output in [(True, ue.MaterialProperty.MP_EMISSIVE_COLOR), (False, ue.MaterialProperty.MP_OPACITY)]:
        mask = node(ue.MaterialExpressionComponentMask, -220, 0 if color else 240,
                    r=color, g=color, b=color, a=not color)
        if not graph.connect_material_expressions(shader, "", mask, "") or not graph.connect_material_property(mask, "", output):
            raise RuntimeError(f"Could not connect water output {output}")
    graph.recompile_material(material)
    assets.set_metadata_tag(material, "ERPoolWaterRevision", revision)
    if not assets.save_loaded_asset(material):
        raise RuntimeError("Could not save pool material")
ue.log("ER_POOL_WATER_SETUP_OK")
