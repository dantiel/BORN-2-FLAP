"""Rain-wetness response for grass-blade foliage materials, v1.

Run AFTER create_tree_wind.py via UnrealEditor-Cmd -ExecutePythonScript
(see .setup/wet-grass-blades.ps1). The wind WPO is chained, not replaced.

Driven by MPC_Weather.Wetness (0..1, written every tick by ABorn2FlapWeather
and already scaled by the player's visual-settings WetnessIntensity):
  * BASE_COLOR darkens 34% when soaked (surfaces use 36%),
  * ROUGHNESS falls to 0.42 (wet blades read as glossy streaks),
  * WPO droop: the top of the blade sags straight down with W^2 — the same
    quadratic soak the surfaces use — chained onto the existing TreeWind
    offset so wind lean and rain sag compose additively.
Materials that already carry the 'B2F Weather Surface v1' wrap (e.g.
M_DryGrass, treated as a surface by finish_weather_assets.py) keep their
color/roughness response and only gain the droop.

Idempotent: any node with desc 'B2F WetBlade v1' skips the material.
"""
import unreal as u

lib = u.MaterialEditingLibrary
ela = u.EditorAssetLibrary

MPC_PATH = '/Game/Weather/MPC_Weather'
MARKER = 'B2F WetBlade v1'
SURFACE_MARKER = 'B2F Weather Surface v1'

TARGETS = [
    '/Game/Nature/M_grass_medium_01_Foliage',
    '/Game/Ravenstonefield/Materials/M_DryGrass',
    '/Game/Ravenstonefield/Materials/M_ManagedGrass',
]


def node(m, kind, **kw):
    n = lib.create_material_expression(m, getattr(u, 'MaterialExpression' + kind))
    for k, v in kw.items():
        n.set_editor_property(k, v)
    return n


def connect(a, b, pin, out=''):
    assert lib.connect_material_expressions(a, out, b, pin)


def output(n, prop, out=''):
    assert lib.connect_material_property(n, out, getattr(u.MaterialProperty, 'MP_' + prop))


def custom(m, code, inputs, size=1):
    n = node(m, 'Custom', code=code,
             output_type=getattr(u.CustomMaterialOutputType, 'CMOT_FLOAT' + (str(size) if size > 1 else '1')))
    entries = []
    for name in inputs:
        e = u.CustomInput()
        e.set_editor_property('input_name', name)
        entries.append(e)
    n.set_editor_property('inputs', entries)
    for name, source in inputs.items():
        connect(source, n, name)
    return n


def existing_input(m, prop):
    n = lib.get_material_property_input_node(m, getattr(u.MaterialProperty, 'MP_' + prop))
    out = lib.get_material_property_input_node_output_name(m, getattr(u.MaterialProperty, 'MP_' + prop))
    return n, out or ''


def apply(path):
    if not ela.does_asset_exist(path):
        u.log_warning('B2F_WETBLADE missing material: ' + path)
        return 'missing'
    m = u.load_asset(path)
    if not isinstance(m, u.Material):
        u.log_warning('B2F_WETBLADE not a material: ' + path)
        return 'missing'
    if any(e.get_editor_property('desc') == MARKER for e in lib.get_material_expressions(m)):
        u.log('B2F_WETBLADE already wet: ' + path)
        return 'skip'
    wet = node(m, 'CollectionParameter', collection=u.load_asset(MPC_PATH), parameter_name='Wetness')
    base, base_out = existing_input(m, 'BASE_COLOR')
    surface_wrapped = base is not None and base.get_editor_property('desc') == SURFACE_MARKER
    if surface_wrapped:
        u.log('B2F_WETBLADE surface-wrapped, droop only: ' + path)
    else:
        if base is None:
            base = node(m, 'Constant3Vector', constant=u.LinearColor(.2, .25, .08))
            base_out = ''
        c = custom(m, 'return lerp(Base, Base*(1.0-0.34*W), W);', {'Base': base, 'W': wet}, 3)
        c.set_editor_property('desc', MARKER)
        connect(base, c, 'Base', base_out)
        output(c, 'BASE_COLOR')
        rough, rough_out = existing_input(m, 'ROUGHNESS')
        if rough is None:
            rough = node(m, 'Constant', r=0.8)
            rough_out = ''
        r = custom(m, 'return lerp(Base, 0.42, W);', {'Base': rough, 'W': wet}, 1)
        r.set_editor_property('desc', MARKER)
        connect(rough, r, 'Base', rough_out)
        output(r, 'ROUGHNESS')
    # Droop chained onto the existing WPO (TreeWind) so wind and rain compose.
    wpo_in, wpo_out = existing_input(m, 'WORLD_POSITION_OFFSET')
    if wpo_in is None:
        wpo_in = node(m, 'Constant3Vector', constant=u.LinearColor(0, 0, 0, 1))
        wpo_out = ''
    wp = node(m, 'WorldPosition')
    op = node(m, 'ObjectPositionWS')
    w = custom(m, 'float h = saturate((P.z - O.z) * 0.03);\nreturn WPO + float3(0.0, 0.0, -W*W*h*h*24.0);',
               {'P': wp, 'O': op, 'W': wet, 'WPO': wpo_in}, 3)
    w.set_editor_property('desc', MARKER)
    connect(wpo_in, w, 'WPO', wpo_out)
    output(w, 'WORLD_POSITION_OFFSET')
    rc = lib.recompile_material(m)
    if len(rc) != 0:
        u.log_warning('B2F_WETBLADE compile errors in %s: %s' % (path, ' | '.join(rc)))
        return 'error'
    if not ela.save_loaded_asset(m):
        u.log_warning('B2F_WETBLADE save failed (locked?): ' + path)
        return 'error'
    u.log('B2F_WETBLADE wet ' + path)
    return 'ok'


def main():
    total = 0
    for path in TARGETS:
        if apply(path) in ('ok', 'skip'):
            total += 1
    u.log('B2F_WETBLADE_READY %d/%d' % (total, len(TARGETS)))


main()
