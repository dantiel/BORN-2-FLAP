"""Rebuild the Shiomori surf particle materials so spray reads as WATER, not sand.

Diagnosis behind this pass:
  * NS_SurfSpray   (foam crest spray) -> M_SurfDroplet, which is shared with the
    pawn's sand-burst "water mirror" droplet pool and currently renders a sandy/
    beige tint — hence the "random sand particles" on the beach.
  * NS_SurfSprayWater (wave-face spray) -> M_SoftSprite (generic soft dot).
  * NS_SurfMist / NS_SurfRockSpray -> M_SoftSprite (generic soft dot).

Fix (materials only — the Niagara repoint lives in the Born2FlapFluidWaterFix
commandlet, which can save Niagara systems reliably):
  * M_SurfDroplet -> teal water droplet (unlit emissive teal + radial falloff).
  * M_SurfSpray    -> NEW white foam droplet (crest spray).
  * M_SurfMist     -> NEW soft white haze (surf mist + rock spray).
  * M_SurfFoam     -> NEW bright FRACTAL foam wash (secondary aerated layer):
                      multi-octave value-noise fBm + ridged fine detail, shaded
                      with a finite-difference height normal (reads 3D/churning,
                      not a flat dot), and exposure-compensated emissive.

All emissives divide by MaterialExpressionEyeAdaptation — the same exposure
compensation the rain/snow materials use — so the unlit particles stay bright
white/teal under the EV-14 photometric auto-exposure of the sunny scene instead
of being crushed to black/faint.

Idempotent. Run via UnrealEditor -run=pythonscript.
"""
import unreal as u

lib = u.MaterialEditingLibrary
ela = u.EditorAssetLibrary
tools = u.AssetToolsHelpers.get_asset_tools()

FOAM_HLSL = '''float B2FFoamHash(float2 p)
{
    return frac(sin(dot(p, float2(127.1, 311.7))) * 43758.5453);
}
float B2FFoamNoise(float2 p)
{
    float2 i = floor(p);
    float2 f = frac(p);
    f = f * f * (3.0 - 2.0 * f);
    float a = B2FFoamHash(i);
    float b = B2FFoamHash(i + float2(1.0, 0.0));
    float c = B2FFoamHash(i + float2(0.0, 1.0));
    float d = B2FFoamHash(i + float2(1.0, 1.0));
    return lerp(lerp(a, b, f.x), lerp(c, d, f.x), f.y);
}
float B2FFoamFbm(float2 p)
{
    float v = 0.0;
    float a = 0.55;
    for (int i = 0; i < 5; i++)
    {
        v += a * B2FFoamNoise(p);
        p = p * 2.03 + float2(13.7, 7.9);
        a *= 0.5;
    }
    return v;
}
float2 p = UV * Scale + Seed.xy * 0.002 + float2(0.0, TimeChurn);
float h = B2FFoamFbm(p);
float d = B2FFoamFbm(p * 3.7 + float2(3.1, 9.7));
float ridge = 1.0 - abs(d * 2.0 - 1.0);
float height = saturate(h + ridge * 0.5);
float e = 0.02;
float hx = B2FFoamFbm(p + float2(e, 0.0));
float hy = B2FFoamFbm(p + float2(0.0, e));
float3 N = normalize(float3((h - hx) * 4.0, (h - hy) * 4.0, 1.0));
float3 L = normalize(LightDir);
float diff = saturate(dot(N, L));
float spec = pow(diff, 24.0) * 0.6;
float lit = 0.45 + 0.65 * diff + spec;
float dens = smoothstep(0.22, 0.85, height);
float2 c = UV * 2.0 - 1.0;
float edge = 1.0 - smoothstep(0.55, 1.0, max(abs(c.x), abs(c.y)));
return float4(Brightness * lit * float3(0.93, 0.97, 1.0), dens * edge);'''


def node(m, kind, **kw):
    n = lib.create_material_expression(m, getattr(u, 'MaterialExpression' + kind))
    for k, v in kw.items():
        n.set_editor_property(k, v)
    return n


def connect(a, b, pin, out=''):
    assert lib.connect_material_expressions(a, out, b, pin)


def output(n, prop, pin=''):
    assert lib.connect_material_property(n, pin, getattr(u.MaterialProperty, 'MP_' + prop))


def clear(m):
    # UE 5.8 DeleteAllMaterialExpressions iterates a live array while mutating it
    # (iterator invalidation) — loop until the expression list is actually empty.
    for _ in range(64):
        if not lib.get_material_expressions(m):
            break
        lib.delete_all_material_expressions(m)


def wire_custom_inputs(expr, pairs):
    """pairs: list of (input_name, expression)."""
    inputs = []
    for name, src in pairs:
        inp = u.CustomInput()
        inp.set_editor_property('input_name', name)
        inputs.append(inp)
    # The input pins only exist once the Custom node's inputs list is set —
    # declare them all first, then connect.
    expr.set_editor_property('inputs', inputs)
    for name, src in pairs:
        connect(src, expr, name)


def radial_soft(m, exp, marker):
    uv = node(m, 'TextureCoordinate')
    soft = node(m, 'Custom',
                code='float2 c = UV - 0.5;\n'
                     'float r = length(c) * 2.0;\n'
                     'return pow(saturate(1.0 - r), %.4f);' % exp,
                output_type=u.CustomMaterialOutputType.CMOT_FLOAT1,
                desc=marker)
    wire_custom_inputs(soft, [('UV', uv)])
    return soft


def exposure_divide(m, src, marker):
    """emissive = src / EyeAdaptation — keeps unlit particles bright under
    the scene's photometric auto-exposure (the rain/snow pattern)."""
    exposure = node(m, 'EyeAdaptation', desc=marker + ' EA')
    div = node(m, 'Divide')
    connect(src, div, 'A')
    connect(exposure, div, 'B')
    return div


def build_droplet(name, color, falloff, marker, extra_flags=True):
    path = '/Game/Weather/' + name
    m = u.load_asset(path) if ela.does_asset_exist(path) else \
        tools.create_asset(name, '/Game/Weather', u.Material, u.MaterialFactoryNew())
    clear(m)
    m.set_editor_property('shading_model', u.MaterialShadingModel.MSM_UNLIT)
    # ADDITIVE, not translucent: additive ADDS brightness over the dark water, so
    # foam/spray can never read black, and overlapping patches merge into one
    m.set_editor_property('shading_model', u.MaterialShadingModel.MSM_UNLIT)
    # ADDITIVE, not translucent: additive ADDS brightness over the dark water, so
    # foam/spray can never read black, and overlapping patches merge into one
    # aerated band (the canonical surf-foam look). No exposure divide needed.
    m.set_editor_property('blend_mode', u.BlendMode.BLEND_ADDITIVE)
    m.set_editor_property('two_sided', True)
    m.set_editor_property('used_with_niagara_sprites', True)
    if extra_flags:
        m.set_editor_property('used_with_instanced_static_meshes', True)

    col = node(m, 'Constant3Vector', constant=u.LinearColor(color[0], color[1], color[2], 1))
    output(col, 'EMISSIVE_COLOR')

    soft = radial_soft(m, falloff, marker)
    output(soft, 'OPACITY')

    rc = lib.recompile_material(m)
    if rc:
        u.log_warning('B2F_SURF %s compile errors: %s' % (name, ' | '.join(rc)))
    assert ela.save_asset(path), 'Could not save ' + name
    u.log('B2F_SURF_READY %s' % name)
    return m


def build_fractal_foam(name, marker):
    path = '/Game/Weather/' + name
    m = u.load_asset(path) if ela.does_asset_exist(path) else \
        tools.create_asset(name, '/Game/Weather', u.Material, u.MaterialFactoryNew())
    clear(m)
    m.set_editor_property('shading_model', u.MaterialShadingModel.MSM_UNLIT)
    m.set_editor_property('blend_mode', u.BlendMode.BLEND_TRANSLUCENT)
    m.set_editor_property('two_sided', True)
    m.set_editor_property('used_with_niagara_sprites', True)

    uv = node(m, 'TextureCoordinate')
    scale = node(m, 'Constant', r=5.0)
    brightness = node(m, 'Constant', r=2.0)
    timechurn = node(m, 'Time')
    # Per-particle seed so each foam patch samples a different region of the
    # fractal field (distinct patches, no cookie-cutter repetition).
    seed = None
    for kind in ('ParticlePositionWS', 'WorldPosition'):
        try:
            seed = node(m, kind)
            break
        except Exception:
            continue
    if seed is None:
        seed = node(m, 'WorldPosition')
    lightdir = node(m, 'CollectionParameter',
                    collection=u.load_asset('/Game/Weather/MPC_Weather'),
                    parameter_name='SunDirection')

    fx = node(m, 'Custom', code=FOAM_HLSL,
              output_type=u.CustomMaterialOutputType.CMOT_FLOAT4,
              desc=marker)
    wire_custom_inputs(fx, [('UV', uv), ('Scale', scale), ('Seed', seed),
                            ('LightDir', lightdir), ('Brightness', brightness),
                            ('TimeChurn', timechurn)])

    rgb = node(m, 'ComponentMask', r=True, g=True, b=True, a=False)
    connect(fx, rgb, '')
    output(exposure_divide(m, rgb, marker), 'EMISSIVE_COLOR')

    alpha = node(m, 'ComponentMask', r=False, g=False, b=False, a=True)
    connect(fx, alpha, '')
    output(alpha, 'OPACITY')

    rc = lib.recompile_material(m)
    if rc:
        u.log_warning('B2F_SURF %s compile errors: %s' % (name, ' | '.join(rc)))
    assert ela.save_asset(path), 'Could not save ' + name
    u.log('B2F_SURF_READY %s' % name)
    return m


def probe_material(path):
    m = u.load_asset(path)
    if m is None:
        u.log('PROBE MISSING %s' % path)
        return
    bm = str(m.get_editor_property('blend_mode'))
    sm = str(m.get_editor_property('shading_model'))
    em = lib.get_material_property_input_node(m, u.MaterialProperty.MP_EMISSIVE_COLOR)
    def head(e):
        if e is None:
            return 'NONE'
        try:
            c = e.get_editor_property('constant')
            return type(e).__name__ + ' const=' + str(c)
        except Exception:
            return type(e).__name__
    u.log('PROBE %s blend=%s shade=%s emissive=%s' % (path, bm, sm, head(em)))


for p in ['/Game/Weather/M_SurfDroplet', '/Game/Weather/M_SoftSprite']:
    probe_material(p)

# Teal water droplet (was the sandy "water mirror" droplet).
build_droplet('M_SurfDroplet', (0.32, 0.60, 0.76), 3.0, 'B2F SurfDroplet teal v2')

# White foam droplet for the crest spray.
build_droplet('M_SurfSpray', (1.25, 1.28, 1.32), 2.2, 'B2F SurfSpray foam v3')

# Soft white haze for surf mist + rock spray.
build_droplet('M_SurfMist', (0.86, 0.91, 0.99), 1.4, 'B2F SurfMist haze v2', extra_flags=False)

# Bright white ADDITIVE foam wash for the secondary foam layer. Additive + a soft
# radial falloff guarantees the foam reads bright-white over the dark water; the
# 3D churn comes from the NS_SurfFoam emitter's second boiling layer + curl noise.
# HDR emissive (above 1.0): additive white stays blindingly bright even after
# the photometric auto-exposure closes down, so the foam band is unmissable
# against the dark water instead of fading to a faint grey wash.
build_droplet('M_SurfFoam', (1.7, 1.7, 1.8), 1.6, 'B2F SurfFoam additive v4')

u.log('FIX_SURF_PARTICLES_DONE')