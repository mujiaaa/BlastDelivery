"""Create the small cooked UI compositor used by BDResults3D (run once in UE)."""
import unreal

assets = unreal.EditorAssetLibrary
tools = unreal.AssetToolsHelpers.get_asset_tools()
mel = unreal.MaterialEditingLibrary
root = '/Game/AlphaLook'
name = 'M_AlphaResults3D'
path = root + '/' + name
material = assets.load_asset(path) if assets.does_asset_exist(path) else tools.create_asset(name, root, unreal.Material, unreal.MaterialFactoryNew())
mel.delete_all_material_expressions(material)
material.set_editor_property('material_domain', unreal.MaterialDomain.MD_UI)
material.set_editor_property('blend_mode', unreal.BlendMode.BLEND_TRANSLUCENT)
default_path = root + '/RT_AlphaResultsDefault'
default_target = assets.load_asset(default_path) if assets.does_asset_exist(default_path) else tools.create_asset('RT_AlphaResultsDefault', root, unreal.TextureRenderTarget2D, unreal.TextureRenderTargetFactoryNew())
default_target.set_editor_property('size_x', 4)
default_target.set_editor_property('size_y', 4)
default_target.set_editor_property('render_target_format', unreal.TextureRenderTargetFormat.RTF_RGBA16F)
default_target.set_editor_property('clear_color', unreal.LinearColor(0, 0, 0, 1))
assets.save_loaded_asset(default_target)
texture = mel.create_material_expression(material, unreal.MaterialExpressionTextureSampleParameter2D, -400, 0)
texture.set_editor_property('parameter_name', 'SceneTexture')
texture.set_editor_property('texture', default_target)
texture.set_editor_property('sampler_type', unreal.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR)
inverse = mel.create_material_expression(material, unreal.MaterialExpressionOneMinus, -150, 180)
# SceneColor HDR stores inverse opacity (1 for the untouched background).
assert mel.connect_material_expressions(texture, 'RGB', material_output := mel.create_material_expression(material, unreal.MaterialExpressionMultiply, -150, -100), 'A')
material_output.set_editor_property('const_b', 0.82)
assert mel.connect_material_property(material_output, '', unreal.MaterialProperty.MP_EMISSIVE_COLOR)
# Unary expression inputs have an empty display name in MaterialEditingLibrary.
assert mel.connect_material_expressions(texture, 'A', inverse, '')
assert mel.connect_material_property(inverse, '', unreal.MaterialProperty.MP_OPACITY)
mel.recompile_material(material)
assets.save_loaded_asset(material)
unlit = assets.load_asset(root + '/M_AlphaUnlit')
if unlit:
    mel.set_material_usage(unlit, unreal.MaterialUsage.MATUSAGE_INSTANCED_STATIC_MESHES)
    mel.recompile_material(unlit)
    assets.save_loaded_asset(unlit)
unreal.log('ALPHA_RESULTS_3D_MATERIAL_READY')
