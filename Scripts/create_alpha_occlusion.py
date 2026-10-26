"""Create the small lit wall-fade material. Geometry and collision stay unchanged."""
import unreal

assets = unreal.EditorAssetLibrary
tools = unreal.AssetToolsHelpers.get_asset_tools()
mel = unreal.MaterialEditingLibrary
root = '/Game/AlphaLook'
name = 'M_AlphaOcclusion'
path = root + '/' + name
mat = assets.load_asset(path) if assets.does_asset_exist(path) else tools.create_asset(name, root, unreal.Material, unreal.MaterialFactoryNew())
mel.delete_all_material_expressions(mat)
mat.set_editor_property('blend_mode', unreal.BlendMode.BLEND_TRANSLUCENT)
mat.set_editor_property('shading_model', unreal.MaterialShadingModel.MSM_DEFAULT_LIT)
mat.set_editor_property('two_sided', True)
mat.set_editor_property('translucency_lighting_mode', unreal.TranslucencyLightingMode.TLM_SURFACE)

def node(cls, x=0, y=0):
    return mel.create_material_expression(mat, cls, x, y)

def scalar(name, value, x, y):
    n = node(unreal.MaterialExpressionScalarParameter, x, y)
    n.set_editor_property('parameter_name', name)
    n.set_editor_property('default_value', value)
    return n

color = node(unreal.MaterialExpressionVectorParameter, -600, -300)
color.set_editor_property('parameter_name', 'Color')
color.set_editor_property('default_value', unreal.LinearColor(.3, .36, .4, 1))
assert mel.connect_material_property(color, '', unreal.MaterialProperty.MP_BASE_COLOR)
rough = scalar('Roughness', .82, -350, -230)
assert mel.connect_material_property(rough, '', unreal.MaterialProperty.MP_ROUGHNESS)

# Preserve a short solid footing: above it, smoothly approach the requested
# translucency so the player remains readable without losing the wall's boundary.
position = node(unreal.MaterialExpressionWorldPosition, -1000, 150)
z = node(unreal.MaterialExpressionComponentMask, -800, 150)
z.set_editor_property('r', False)
z.set_editor_property('g', False)
z.set_editor_property('b', True)
z.set_editor_property('a', False)
assert mel.connect_material_expressions(position, '', z, '')
bottom = scalar('WorldBottom', 0., -800, 300)
relative = node(unreal.MaterialExpressionSubtract, -600, 150)
assert mel.connect_material_expressions(z, '', relative, 'A')
assert mel.connect_material_expressions(bottom, '', relative, 'B')
height = scalar('FadeHeight', 24., -600, 300)
divide = node(unreal.MaterialExpressionDivide, -400, 150)
assert mel.connect_material_expressions(relative, '', divide, 'A')
assert mel.connect_material_expressions(height, '', divide, 'B')
clamp = node(unreal.MaterialExpressionSaturate, -200, 150)
assert mel.connect_material_expressions(divide, '', clamp, '')
opacity = scalar('Opacity', 1., -200, 330)
blend = node(unreal.MaterialExpressionLinearInterpolate, 0, 150)
blend.set_editor_property('const_a', 1.)
assert mel.connect_material_expressions(opacity, '', blend, 'B')
assert mel.connect_material_expressions(clamp, '', blend, 'Alpha')
assert mel.connect_material_property(blend, '', unreal.MaterialProperty.MP_OPACITY)
mel.recompile_material(mat)
assets.save_loaded_asset(mat)
unreal.log('ALPHA_OCCLUSION_MATERIAL_READY')

