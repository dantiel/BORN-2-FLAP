"""Six-armed crystalline snowflake sprite material (M_Snowflake).

M_SoftSprite is a soft round dot; real snow reads better as a soft-edged
6-fold star. This rebuild is unlit + translucent with a procedural six-armed
dendrite (polar 3-fold cosine), emissive = Particles.Color so the Niagara
Color module still tints it bright white. Opacity fades to transparent at the
quad border so there is no square silhouette.

Idempotent; marker 'B2F Snowflake v1' on the dendrite node.
"""
import unreal as u

lib = u.MaterialEditingLibrary
ela = u.EditorAssetLibrary
tools = u.AssetToolsHelpers.get_asset_tools()

PATH = '/Game/Weather/M_Snowflake'
MARKER = 'B2F Snowflake v1'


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
        tools.create_asset('M_Snowflake', '/Game/Weather', u.Material, u.MaterialFactoryNew())
    for _ in range(64):
        if not lib.get_material_expressions(m):
            break
        lib.delete_all_material_expressions(m)
    m.set_editor_property('shading_model', u.MaterialShadingModel.MSM_UNLIT)
    m.set_editor_property('blend_mode', u.BlendMode.BLEND_TRANSLUCENT)
    m.set_editor_property('two_sided', True)
    m.set_editor_property('used_with_niagara_sprites', True)
    m.set_editor_property('used_with_instanced_static_meshes', True)

    # Visible colour = the particle's own tint (Color module / Particles.Color).
    pc = node(m, 'ParticleColor')
    output(pc, 'EMISSIVE_COLOR')

    # Procedural six-armed dendrite: a sharp 3-fold cosine (6 arms) modulated by
    # a radial falloff, plus a bright core — soft-edged star, no hard disc.
    uv = node(m, 'TextureCoordinate')
    flake = node(m, 'Custom',
                 code='float2 c = UV - 0.5;\n'
                      'float r = length(c) * 2.0;\n'
                      'float a = atan2(c.y, c.x);\n'
                      'float arms = pow(abs(cos(a * 3.0)), 12.0);\n'
                      'float branch = pow(saturate(1.0 - r), 1.6);\n'
                      'float core = saturate(1.0 - r * 5.0);\n'
                      'return saturate(core + arms * branch * 0.85);',
                 output_type=u.CustomMaterialOutputType.CMOT_FLOAT1,
                 desc=MARKER)
    inp = u.CustomInput()
    inp.set_editor_property('input_name', 'UV')
    flake.set_editor_property('inputs', [inp])
    connect(uv, flake, 'UV')
    output(flake, 'OPACITY')

    rc = lib.recompile_material(m)
    if len(rc) != 0:
        u.log_warning('B2F_SNOWFLAKE compile errors: %s' % ' | '.join(rc))
    assert ela.save_asset(PATH), 'Could not save M_Snowflake'
    u.log('B2F_SNOWFLAKE_READY')


main()
