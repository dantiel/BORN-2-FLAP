"""Rebuild M_MorningMist as a soft WHITE ground fog.

The old material read dark (grey/blue emissive + dense opacity), so the
morning-mist banks read as dark round "ash" particles rising off the beach
instead of a luminous dawn haze. This rebuild is unlit + translucent with a
radial falloff that fades to transparent at the quad border, emissive = soft
white, opacity = radial falloff * MPC_Weather.MistAmount (the day/season gate
written per-tick by ABorn2FlapWeather).

Idempotent; marker 'B2F MorningMist v1'.
"""
import unreal as u

lib = u.MaterialEditingLibrary
ela = u.EditorAssetLibrary
tools = u.AssetToolsHelpers.get_asset_tools()

PATH = '/Game/Weather/M_MorningMist'
MARKER = 'B2F MorningMist v1'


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
        tools.create_asset('M_MorningMist', '/Game/Weather', u.Material, u.MaterialFactoryNew())
    # UE 5.8 DeleteAllMaterialExpressions iterates a live array while mutating it
    # (iterator invalidation) — loop until the expression list is actually empty.
    for _ in range(64):
        if not lib.get_material_expressions(m):
            break
        lib.delete_all_material_expressions(m)
    m.set_editor_property('shading_model', u.MaterialShadingModel.MSM_UNLIT)
    m.set_editor_property('blend_mode', u.BlendMode.BLEND_TRANSLUCENT)
    m.set_editor_property('two_sided', True)
    m.set_editor_property('used_with_niagara_sprites', True)

    uv = node(m, 'TextureCoordinate')

    # Soft white glow: radial falloff so each sprite is a luminous puff with no
    # hard disc edge.
    col = node(m, 'Constant3Vector', constant=u.LinearColor(0.88, 0.92, 1.0, 1))
    glow = node(m, 'Custom',
                code='float2 c = UV - 0.5;\n'
                     'float r = length(c) * 2.0;\n'
                     'return pow(saturate(1.0 - r), 2.0);',
                output_type=u.CustomMaterialOutputType.CMOT_FLOAT1,
                desc=MARKER + '_glow')
    inp = u.CustomInput()
    inp.set_editor_property('input_name', 'UV')
    glow.set_editor_property('inputs', [inp])
    connect(uv, glow, 'UV')

    # emissive = colour * glow
    mul = node(m, 'Multiply')
    connect(col, mul, 'A')
    connect(glow, mul, 'B')
    output(mul, 'EMISSIVE_COLOR')

    # opacity = glow * MPC_Weather.MistAmount (day/season fade)
    mpc = u.load_asset('/Game/Weather/MPC_Weather')
    mistamt = node(m, 'CollectionParameter', collection=mpc, parameter_name='MistAmount')
    op = node(m, 'Multiply')
    connect(glow, op, 'A')
    connect(mistamt, op, 'B')
    output(op, 'OPACITY')

    rc = lib.recompile_material(m)
    if len(rc) != 0:
        u.log_warning('B2F_MIST compile errors: %s' % ' | '.join(rc))
    assert ela.save_asset(PATH), 'Could not save M_MorningMist'
    u.log('B2F_MORNINGMIST_READY')


main()
