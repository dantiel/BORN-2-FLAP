"""Soft rain-drop sprite material, v1. Rebuilds M_Rain (used by NS_Rain).

The old M_Rain used a constant 0.35 opacity on a square sprite, which read as
square raindrops. The rebuild keeps the unlit exposure-compensated shading but
replaces the constant opacity with a soft vertical streak: a Gaussian-ish
oval alpha (narrow in U, elongated in V) that fades to zero before the quad
edge, so no square silhouette is ever visible.

Idempotent: always rebuilds; marker 'B2F RainDrop v1' on the opacity node.
"""
import unreal as u

lib = u.MaterialEditingLibrary
ela = u.EditorAssetLibrary
tools = u.AssetToolsHelpers.get_asset_tools()

PATH = '/Game/Weather/M_Rain'
MARKER = 'B2F RainDrop v1'


def node(m, kind, **kw):
    n = lib.create_material_expression(m, getattr(u, 'MaterialExpression' + kind))
    for k, v in kw.items():
        n.set_editor_property(k, v)
    return n


def connect(a, b, pin, out=''):
    assert lib.connect_material_expressions(a, out, b, pin)


def output(n, prop, pin=''):
    assert lib.connect_material_property(n, pin, getattr(u.MaterialProperty, 'MP_' + prop))


def main():
    m = u.load_asset(PATH) if ela.does_asset_exist(PATH) else \
        tools.create_asset('M_Rain', '/Game/Weather', u.Material, u.MaterialFactoryNew())
    lib.delete_all_material_expressions(m)
    m.set_editor_property('shading_model', u.MaterialShadingModel.MSM_UNLIT)
    m.set_editor_property('blend_mode', u.BlendMode.BLEND_TRANSLUCENT)
    m.set_editor_property('two_sided', True)
    m.set_editor_property('used_with_niagara_sprites', True)
    m.set_editor_property('used_with_instanced_static_meshes', True)
    m.set_editor_property('used_with_nanite', True)
    color = node(m, 'Constant3Vector', constant=u.LinearColor(.55, .66, .75, 1))
    output(color, 'BASE_COLOR')
    # Unlit + translucent: emissive carries the visible colour; dividing by
    # eye adaptation keeps drops readable across the daylight exposure range.
    exposure = node(m, 'EyeAdaptation')
    light = node(m, 'Divide')
    connect(color, light, 'A')
    connect(exposure, light, 'B')
    output(light, 'EMISSIVE_COLOR')
    # Soft vertical streak: narrow in U, elongated in V, fully faded at the
    # quad border. Center alpha 0.55 keeps the rain a light wash, like before.
    uv = node(m, 'TextureCoordinate')
    streak = node(m, 'Custom',
                  code='float2 t = UV * 2.0 - 1.0;\n'
                       'float d = t.x * t.x * 3.2 + t.y * t.y * 0.85;\n'
                       'return 0.55 * exp(-d * 1.9);',
                  output_type=u.CustomMaterialOutputType.CMOT_FLOAT1,
                  desc=MARKER)
    inp = u.CustomInput()
    inp.set_editor_property('input_name', 'UV')
    streak.set_editor_property('inputs', [inp])
    connect(uv, streak, 'UV')
    output(streak, 'OPACITY')
    rc = lib.recompile_material(m)
    if len(rc) != 0:
        u.log_warning('B2F_RAINDROP compile errors: %s' % ' | '.join(rc))
    assert ela.save_asset(PATH), 'Could not save M_Rain'
    u.log('B2F_RAINDROP_READY')


main()
