"""Soft radial sprite material that samples Particles.Color.

Replaces the engine DefaultSpriteMaterial for Niagara sprites that need a soft
round dot instead of an additive SOLID square. DefaultSpriteMaterial is
BLEND_Additive with a constant opacity — additive ignores alpha, so every quad
draws as a hard bright square (the "square particles / pixelated rain" look).

M_SoftSprite is unlit + translucent with a radial ^2.5 opacity falloff, so the
quad border fades to fully transparent (no square silhouette). Emissive carries
Particles.Color, so the Niagara Color module still tints it (teal water spray,
white surf mist, white snow).

Idempotent; marker 'B2F SoftSprite v1' on the opacity node.
"""
import unreal as u

lib = u.MaterialEditingLibrary
ela = u.EditorAssetLibrary
tools = u.AssetToolsHelpers.get_asset_tools()

PATH = '/Game/Weather/M_SoftSprite'
MARKER = 'B2F SoftSprite v1'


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
        tools.create_asset('M_SoftSprite', '/Game/Weather', u.Material, u.MaterialFactoryNew())
    lib.delete_all_material_expressions(m)
    m.set_editor_property('shading_model', u.MaterialShadingModel.MSM_UNLIT)
    m.set_editor_property('blend_mode', u.BlendMode.BLEND_TRANSLUCENT)
    m.set_editor_property('two_sided', True)
    m.set_editor_property('used_with_niagara_sprites', True)
    m.set_editor_property('used_with_instanced_static_meshes', True)
    # Visible colour = the particle's own tint (Color module / Particles.Color).
    pc = node(m, 'ParticleColor')
    output(pc, 'EMISSIVE_COLOR')
    # Soft round silhouette: radial falloff to transparent at the quad border.
    uv = node(m, 'TextureCoordinate')
    soft = node(m, 'Custom',
                code='float2 c = UV - 0.5;\n'
                     'float r = length(c) * 2.0;\n'
                     'return pow(saturate(1.0 - r), 2.5);',
                output_type=u.CustomMaterialOutputType.CMOT_FLOAT1,
                desc=MARKER)
    inp = u.CustomInput()
    inp.set_editor_property('input_name', 'UV')
    soft.set_editor_property('inputs', [inp])
    connect(uv, soft, 'UV')
    output(soft, 'OPACITY')
    rc = lib.recompile_material(m)
    if len(rc) != 0:
        u.log_warning('B2F_SOFTSprite compile errors: %s' % ' | '.join(rc))
    assert ela.save_asset(PATH), 'Could not save M_SoftSprite'
    u.log('B2F_SOFTSprite_READY')


main()
