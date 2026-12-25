"""Reproducible Shiomori Bay: a quiet, near-future urban waterfront.

Sterile-white pass: bright, almost clinical architecture with cloud-like open
station canopies, a grey-yellowed industrial hinterland, and an animated sea
with long parallel swells rolling shoreward. Sand, concrete and rock are
layered PBR (CC0 + world-space tiling). Layout, tags, collision points and
actor counts that the ShiomoriTest in Born2FlapGameMode relies on are preserved.
"""
import math
import random
from pathlib import Path
import unreal as u

import sys
sys.path.insert(0, str(Path(__file__).resolve().parent))
from project_guard import require_project
require_project()

rng = random.Random(290928)
assets = u.AssetToolsHelpers.get_asset_tools()
lib = u.MaterialEditingLibrary
ela = u.EditorAssetLibrary
ROOT = Path(__file__).resolve().parents[1] / 'Saved/ShiomoriSource'

# --------------------------------------------------------------------------- #
# Material graph helpers (mirror the proven create_nature_assets.py patterns). #
# --------------------------------------------------------------------------- #

def node(m, kind, **props):
    n = lib.create_material_expression(m, getattr(u, 'MaterialExpression' + kind))
    for k, v in props.items():
        n.set_editor_property(k, v)
    return n


def wire(a, b, pin, output=''):
    if not output and isinstance(a, u.MaterialExpressionWorldPosition):
        output = 'XYZ'
    assert lib.connect_material_expressions(a, output, b, pin), 'Invalid material connection: %s -> %s.%s' % (type(a).__name__, type(b).__name__, pin)


def output(n, prop, pin=''):
    assert lib.connect_material_property(n, pin, getattr(u.MaterialProperty, 'MP_' + prop)), 'Invalid material output: ' + prop


def custom(m, code, inputs, size=3):
    """Custom HLSL node with named inputs (mirrors create_ravenstonefield_assets.py)."""
    n = node(m, 'Custom', code=code,
             output_type=getattr(u.CustomMaterialOutputType,
                                 'CMOT_FLOAT' + (str(size) if size > 1 else '1')))
    pins = []
    for k in inputs:
        pin = u.CustomInput()
        pin.set_editor_property('input_name', k)
        pins.append(pin)
    n.set_editor_property('inputs', pins)
    for k, v in inputs.items():
        wire(v, n, k)
    return n


def load_texture(subdir, stem, name, normal=False, srgb=True):
    path = '/Game/Shiomori/Textures/' + name
    if ela.does_asset_exist(path):
        return u.load_asset(path)
    src = ROOT / subdir / (stem + '.jpg')
    if not src.exists():
        raise RuntimeError('Missing imported asset %s and source texture %s; run git lfs pull.' % (path, src))
    ela.make_directory('/Game/Shiomori/Textures')
    task = u.AssetImportTask()
    task.filename = str(src)
    task.destination_path = '/Game/Shiomori/Textures'
    task.destination_name = name
    task.automated = True
    task.replace_existing = True
    task.save = True
    assets.import_asset_tasks([task])
    tex = u.load_asset(path)
    if not tex:
        raise RuntimeError('Failed to import texture ' + name)
    tex.set_editor_property('srgb', srgb)
    if normal:
        tex.set_editor_property('compression_settings', u.TextureCompressionSettings.TC_NORMALMAP)
    assert ela.save_asset(path), 'Failed to save ' + path
    return tex


def radio():
    """Import the two user-supplied beach songs as SoundWave assets."""
    import sys
    sys.path.insert(0, str(Path(__file__).resolve().parent))
    import mp3_cover
    ela.make_directory('/Game/Shiomori/Audio')
    for source_name, asset_name in [('Shiomori Bay I', 'SHIOMORI_BAY_I'),
                                    ('Shiomori Bay II', 'SHIOMORI_BAY_II')]:
        source = Path.home() / ('Downloads/' + source_name + '.mp3')
        path = '/Game/Shiomori/Audio/' + asset_name
        if not ela.does_asset_exist(path):
            if globals().get('B2F_GENERATION_BATCH') or not source.exists():
                raise RuntimeError('Missing radio asset: %s; run git lfs pull.' % path)
            task = u.AssetImportTask()
            task.filename = str(source)
            task.destination_path = '/Game/Shiomori/Audio'
            task.destination_name = asset_name
            task.automated = True
            task.replace_existing = True
            task.save = True
            assets.import_asset_tasks([task])
        wave = u.load_asset(path)
        if not isinstance(wave, u.SoundWave):
            u.log_warning('Shiomori radio track not a SoundWave: ' + asset_name)
            continue
        wave.set_editor_property('looping', False)
        wave.set_editor_property('volume', 0.55)
        assert ela.save_asset(path), 'Failed to save ' + path
        u.log('SHIOMORI_RADIO track=' + asset_name + ' duration=' + str(wave.duration))
        # Recover the song's embedded cover art (ID3 APIC) and import it next to
        # the track under the "<Track>_Cover" name the radio auto-detect finds.
        if source.exists() and not globals().get('B2F_GENERATION_BATCH'):
            mp3_cover.extract_mp3_cover(source, '/Game/Shiomori/Audio', asset_name + '_Cover')


def sample_tex(m, tex, tiling=None, normal=False):
    """TextureSample with optional tiling: ('world', cm) or ('uv', repeats)."""
    s = node(m, 'TextureSample', texture=tex)
    if normal:
        s.set_editor_property('sampler_type', u.MaterialSamplerType.SAMPLERTYPE_NORMAL)
    if tiling:
        mode, val = tiling
        sc = node(m, 'Multiply')
        if mode == 'world':
            sc.set_editor_property('const_b', 1.0 / val)
            wp = node(m, 'WorldPosition')
            mask = node(m, 'ComponentMask')
            mask.set_editor_property('r', True)
            mask.set_editor_property('g', True)
            mask.set_editor_property('b', False)
            wire(wp, mask, '')
            wire(mask, sc, 'A')
        else:
            sc.set_editor_property('const_b', val)
            uv = node(m, 'TextureCoordinate')
            wire(uv, sc, 'A')
        wire(sc, s, 'UVs')
    return s


def material_usage_flags(m):
    """Enable the usage flags UE5.8 demands for programmatically-built materials.

    Without 'used_with_nanite', a material applied to a Nanite-enabled mesh (or
    any mesh in a game build) logs 'missing usage flag Nanite' and silently
    falls back to the grey Default Material, which reads as washed-out empty
    space (this hit the basalt island and the Nature foliage)."""
    for prop in ('used_with_nanite', 'b_used_with_nanite'):
        try:
            m.set_editor_property(prop, True)
            break
        except Exception:
            pass
    # InstancedStaticMeshComponent usage (the east-shore rocks, shrubs and the
    # whole Eastern Station are ISMs). Without it the game logs "missing usage
    # flag InstancedStaticMeshes" and silently swaps in the grey Default
    # Material — the same checkerboard symptom as a missing Nanite flag.
    try:
        m.set_editor_property('used_with_instanced_static_meshes', True)
    except Exception:
        pass


def pbr_material(name, color=None, diffuse=None, normal=None, rough=0.8,
                 rough_tex=None, tiling=None, normal_strength=0.7, tint=None,
                 metallic=0.0, specular=0.5, noise_var=0.0):
    path = '/Game/Shiomori/Materials/M_' + name
    m = u.load_asset(path) if ela.does_asset_exist(path) else assets.create_asset(
        'M_' + name, '/Game/Shiomori/Materials', u.Material, u.MaterialFactoryNew())
    lib.delete_all_material_expressions(m)
    if diffuse is not None:
        bc = sample_tex(m, diffuse, tiling)
        if tint is not None:
            t = node(m, 'Constant3Vector', constant=u.LinearColor(*tint))
            mul = node(m, 'Multiply')
            wire(bc, mul, 'A')
            wire(t, mul, 'B')
            bc = mul
    else:
        bc = node(m, 'Constant3Vector', constant=u.LinearColor(*color))
    if noise_var > 0:
        wp = node(m, 'WorldPosition')
        sc = node(m, 'Multiply')
        sc.set_editor_property('const_b', noise_var)
        wire(wp, sc, 'A')
        nz = node(m, 'Noise', levels=2, output_min=0.85, output_max=1.0)
        wire(sc, nz, '')
        nm = node(m, 'Multiply')
        wire(bc, nm, 'A')
        wire(nz, nm, 'B')
        bc = nm
    output(bc, 'BASE_COLOR')
    if normal is not None:
        ns = sample_tex(m, normal, tiling, normal=True)
        flat = node(m, 'Constant3Vector', constant=u.LinearColor(0, 0, 1))
        blend = node(m, 'LinearInterpolate', const_alpha=normal_strength)
        wire(flat, blend, 'A')
        wire(ns, blend, 'B', 'RGB')
        output(blend, 'NORMAL')
    if rough_tex is not None:
        output(sample_tex(m, rough_tex, tiling), 'ROUGHNESS', 'R')
    else:
        output(node(m, 'Constant', r=rough), 'ROUGHNESS')
    if metallic > 0:
        output(node(m, 'Constant', r=metallic), 'METALLIC')
    output(node(m, 'Constant', r=specular), 'SPECULAR')
    material_usage_flags(m)
    lib.recompile_material(m)
    assert ela.save_asset(path), 'Failed to save ' + path
    return m


def concrete_material(name, diffuse, normal, rough_tex, scale_cm=300.0,
                      normal_strength=0.5):
    """Triplanar world-space concrete. The old X/Y world projection left the
    vertical riser faces sampling a single texel line (stretched); triplanar
    blends X/Y, X/Z and Y/Z projections by the world normal so both treads and
    risers wrap at true world scale. A pow(abs(N),4) blend hides the seams."""
    path = '/Game/Shiomori/Materials/M_' + name
    m = u.load_asset(path) if ela.does_asset_exist(path) else assets.create_asset(
        'M_' + name, '/Game/Shiomori/Materials', u.Material, u.MaterialFactoryNew())
    lib.delete_all_material_expressions(m)
    m.set_editor_property('tangent_space_normal', False)
    pos = node(m, 'WorldPosition')
    norm = node(m, 'VertexNormalWS')
    sc = node(m, 'Constant', r=scale_cm)
    weights = ('float3 w=pow(abs(N),4); w/=max(dot(w,1),0.001); float3 p=P/S; ')
    args = {'P': pos, 'N': norm, 'S': sc}

    dtex = node(m, 'TextureObject', texture=diffuse)
    dcode = (weights + 'float3 c=Texture2DSample(T,TSampler,p.yz).rgb*w.x'
             '+Texture2DSample(T,TSampler,p.xz).rgb*w.y'
             '+Texture2DSample(T,TSampler,p.xy).rgb*w.z; return c;')
    bc = custom(m, dcode, dict(args, T=dtex), 3)
    # Large, soft world-noise mottle breaks up the long-run repetition.
    wp2 = node(m, 'WorldPosition')
    sc2 = node(m, 'Multiply')
    sc2.set_editor_property('const_b', 0.004)
    wire(wp2, sc2, 'A')
    nz = node(m, 'Noise', levels=2, output_min=0.9, output_max=1.0)
    wire(sc2, nz, '')
    nm = node(m, 'Multiply')
    wire(bc, nm, 'A')
    wire(nz, nm, 'B')
    output(nm, 'BASE_COLOR')

    rtex = node(m, 'TextureObject', texture=rough_tex)
    rcode = (weights + 'float3 c=Texture2DSample(T,TSampler,p.yz).rgb*w.x'
             '+Texture2DSample(T,TSampler,p.xz).rgb*w.y'
             '+Texture2DSample(T,TSampler,p.xy).rgb*w.z; return c.r;')
    output(custom(m, rcode, dict(args, T=rtex), 1), 'ROUGHNESS')

    ntex = node(m, 'TextureObject', texture=normal)
    ncode = (weights + 'float3 a=Texture2DSample(T,TSampler,p.yz).rgb*2-1;'
             'float3 b=Texture2DSample(T,TSampler,p.xz).rgb*2-1;'
             'float3 c=Texture2DSample(T,TSampler,p.xy).rgb*2-1;'
             'float3 detail=float3(0,a.x,a.y)*w.x+float3(b.x,0,b.y)*w.y+float3(c.x,c.y,0)*w.z;'
             'return normalize(N+detail*%f);' % normal_strength)
    output(custom(m, ncode, dict(args, T=ntex), 3), 'NORMAL')

    output(node(m, 'Constant', r=0.5), 'SPECULAR')
    material_usage_flags(m)
    lib.recompile_material(m)
    assert ela.save_asset(path), 'Failed to save ' + path
    return m


def coastal_terrain_material(name, sand, grass, rock, scale_cm=240.0, normal_strength=0.55):
    """World-space coastal terrain for the enclosing headlands. The beach-facing
    sand is sampled exactly like the main M_Sand beach material (same world-XY
    tiling, same grain normal + wind/sea relief) so the east/west beach ends read
    as one continuous strand, not a foreign sand patch. Grass and basalt blend in
    smoothly on the inland slopes and steep seaward faces through wide, soft
    elevation/slope ramps -- no noisy, hard-edged patches."""
    path = '/Game/Shiomori/Materials/M_' + name
    m = u.load_asset(path) if ela.does_asset_exist(path) else assets.create_asset(
        'M_' + name, '/Game/Shiomori/Materials', u.Material, u.MaterialFactoryNew())
    lib.delete_all_material_expressions(m)
    m.set_editor_property('tangent_space_normal', False)
    m.set_editor_property('two_sided', True)
    pos = node(m, 'WorldPosition')
    norm = node(m, 'VertexNormalWS')
    sc = node(m, 'Constant', r=scale_cm)
    weights = 'float3 w=pow(abs(N),4); w/=max(dot(w,1),0.001); float3 p=P/S; '
    args = {'P': pos, 'N': norm, 'S': sc}

    sd, sn, sr = sand
    gd, gn, gr = grass
    rd, rn, rr = rock

    def tri_color(tex):
        t = node(m, 'TextureObject', texture=tex)
        code = (weights + 'float3 c=Texture2DSample(T,TSampler,p.yz).rgb*w.x'
                '+Texture2DSample(T,TSampler,p.xz).rgb*w.y'
                '+Texture2DSample(T,TSampler,p.xy).rgb*w.z; return c;')
        return custom(m, code, dict(args, T=t), 3)

    def tri_scalar(tex):
        t = node(m, 'TextureObject', texture=tex)
        code = (weights + 'float3 c=Texture2DSample(T,TSampler,p.yz).rgb*w.x'
                '+Texture2DSample(T,TSampler,p.xz).rgb*w.y'
                '+Texture2DSample(T,TSampler,p.xy).rgb*w.z; return c.r;')
        return custom(m, code, dict(args, T=t), 1)

    def tri_normal(tex):
        t = node(m, 'TextureObject', texture=tex)
        code = (weights + 'float3 a=Texture2DSample(T,TSampler,p.yz).rgb*2-1;'
                'float3 b=Texture2DSample(T,TSampler,p.xz).rgb*2-1;'
                'float3 c=Texture2DSample(T,TSampler,p.xy).rgb*2-1;'
                'float3 detail=float3(0,a.x,a.y)*w.x+float3(b.x,0,b.y)*w.y+float3(c.x,c.y,0)*w.z;'
                'return normalize(N+detail*%f);' % normal_strength)
        return custom(m, code, dict(args, T=t), 3)

    # Shared close-up sand shading keeps the beach/headland boundary seamless.
    from sand_surface import surface
    s_c, s_n, s_r = surface(m, sd, sn, sr, node, custom, mpc=make_water_mpc())
    if name == 'Headland':
        from east_strand_material import blend
        s_c, s_n, s_r = blend(m, pos, s_c, s_n, s_r, node, custom)

    # Grass and rock stay triplanar (they cover the sloped inland/seaward faces).
    g_c = tri_color(gd); g_n = tri_normal(gn); g_r = tri_scalar(gr)
    r_c = tri_color(rd); r_n = tri_normal(rn); r_r = tri_scalar(rr)

    # A gentle value-noise only softens the sand/grass line; it no longer swings
    # a whole elevation band (the old +-45..60 cm wander read as disconnected sand
    # patches across the headland toe).
    vpos = node(m, 'Multiply'); vpos.set_editor_property('const_b', 0.0006); wire(pos, vpos, 'A')
    vnz = node(m, 'Noise', levels=2, output_min=-1.0, output_max=1.0); wire(vpos, vnz, '')

    # Shared blend weights (s=sand, g=grass, r=rock). The sand band now reaches
    # the dune line before grass takes over, with a wide, soft ramp so the beach
    # strand flows onto the headland with no hard patch edge.
    wgts = custom(m, '''float east=smoothstep(40000,46000,P.x);
  float veg=smoothstep(lerp(140,80,east)+V*lerp(18,45,east), lerp(360,520,east)+V*lerp(30,65,east), P.z);
  float steep=1.0-N.z;
  float rock=smoothstep(0.30, 0.60, steep);
  float s=1.0-veg;
  float g=veg*(1.0-rock);
  float r=veg*rock;
  return float3(s,g,r);''', {'P': pos, 'N': norm, 'V': vnz}, 3)

    bc = custom(m, 'return SD.rgb*W.x+GD.rgb*W.y+RD.rgb*W.z;',
                {'SD': s_c, 'GD': g_c, 'RD': r_c, 'W': wgts}, 3)
    nb = custom(m, 'return normalize(SD*W.x+GD*W.y+RD*W.z);',
                {'SD': s_n, 'GD': g_n, 'RD': r_n, 'W': wgts}, 3)
    if name == 'Headland':
        from campus_ground_materials import localize
        bc, nb = localize(m, pos, bc, nb, node, custom)
    output(bc, 'BASE_COLOR')
    output(nb, 'NORMAL')
    rb = custom(m, 'return SR*W.x+GR*W.y+RR*W.z;',
                {'SR': s_r, 'GR': g_r, 'RR': r_r, 'W': wgts}, 1)
    output(rb, 'ROUGHNESS')
    output(node(m, 'Constant', r=0.5), 'SPECULAR')
    material_usage_flags(m)
    lib.recompile_material(m)
    assert ela.save_asset(path), 'Failed to save ' + path
    return m


def make_water_mpc():
    """Create/load the global ocean Material Parameter Collection.

    Scalar parameter names here MUST match Born2FlapWater.cpp (namespace
    Born2FlapWater) and the CollectionParameter nodes below, otherwise the
    director's runtime values will never reach the water material.
    """
    path = '/Game/Shiomori/Materials/MPC_WaterGlobal'
    ela.make_directory('/Game/Shiomori/Materials')
    if ela.does_asset_exist(path):
        mpc = u.load_asset(path)
    else:
        mpc = assets.create_asset('MPC_WaterGlobal', '/Game/Shiomori/Materials',
                                  u.MaterialParameterCollection, u.MaterialParameterCollectionFactoryNew())
    scalars = [
        ('OceanLevel', -50.0), ('PrimaryWaveDirection', 270.0), ('WindDirection', 270.0),
        ('WindSpeed', 6.0), ('SwellAmplitude', 34.0), ('SwellLength', 4000.0),
        ('SwellSpeed', 530.0), ('SeaState', 2.2), ('FoamAmount', 1.0),
        ('StormAmount', 0.0), ('ShoreBreakIntensity', 1.0), ('WaveTime', 0.0),
        ('QualityLevel', 2.0), ('WaterLOD', 0.0),
        ('SunMirror', 0.6),
    ]
    params = []
    existing = {str(p.get_editor_property('parameter_name')): p for p in mpc.get_editor_property('scalar_parameters')}
    for n, v in scalars:
        sp = existing.get(n, u.CollectionScalarParameter())
        sp.set_editor_property('parameter_name', n)
        sp.set_editor_property('default_value', v)
        params.append(sp)
    mpc.set_editor_property('scalar_parameters', params)
    assert ela.save_asset(path), 'Failed to save ' + path
    return mpc


def _assert_translucent_water(m, where):
    """Regression guard: Shiomori's ocean MUST stay a plain translucent surface.

    A MaterialExpressionSingleLayerWaterMaterialOutput node is bound to the SLW
    shading model and SURVIVES delete_all_material_expressions. We must NOT have
    it — SLW compiles only as opaque/masked, which is exactly why the bay lost
    its transparency (the SLW era read as a solid slab). Guard both the absence
    of the SLW node and the translucent blend mode, otherwise a stale bake
    silently brings the opaque look back."""
    slw = [type(e).__name__ for e in lib.get_material_expressions(m)
           if type(e).__name__ == 'MaterialExpressionSingleLayerWaterMaterialOutput']
    assert not slw, 'SingleLayerWaterMaterialOutput survived at %s (sea went SLW-opaque)' % where
    assert m.get_editor_property('blend_mode') == u.BlendMode.BLEND_TRANSLUCENT, \
        'Material is not BLEND_TRANSLUCENT at %s' % where


def water_material(name, color, rough=0.08, specular=0.6, shore_color=(0.03, 0.22, 0.25), waves=None):
    """Translucent ocean with depth-graded colour/opacity, Fresnel sky reflection,
    vertex-displaced Gerstner swells, and animated foam at the shoreline.

    Depth is SceneDepth - PixelDepth (the water-column thickness above the opaque
    seabed), so the shallow turquoise grades smoothly into deep ocean following the
    seabed slope — no hard distance banding. Shallow water is transparent (the sand
    shows through) and deep water is opaque. Single Layer Water compiles only as
    opaque/masked and cannot take WorldPositionOffset, so a standard translucent
    material is the only way to keep the bay see-through and wave-shaped — robust
    and clearly visible.
    """
    mpc = make_water_mpc()
    path = '/Game/Shiomori/Materials/M_' + name
    m = u.load_asset(path) if ela.does_asset_exist(path) else assets.create_asset(
        'M_' + name, '/Game/Shiomori/Materials', u.Material, u.MaterialFactoryNew())
    # UE 5.8 DeleteAllMaterialExpressions iterates a live TConstArrayView while
    # RemoveExpression mutates it (iterator invalidation) — it deletes only ~half
    # the expressions per call, silently accumulating stale nodes across re-runs.
    # Loop until the expression list is actually empty (same fix as the weather
    # materials), then strip any surviving SLW output node below.
    for _ in range(64):
        if not lib.get_material_expressions(m):
            break
        lib.delete_all_material_expressions(m)
    # A Single Layer Water output node survives delete_all_material_expressions
    # (it is bound to the shading model); remove it so this is a plain translucent
    # surface — SLW is opaque-only and cannot take WorldPositionOffset, which is
    # what killed the transparency and hid the sea.
    for e in list(lib.get_material_expressions(m)):
        if type(e).__name__ == 'MaterialExpressionSingleLayerWaterMaterialOutput':
            lib.delete_material_expression(m, e)
    try:
        m.set_editor_property('shading_model', u.MaterialShadingModel.MSM_DEFAULT_LIT)
    except Exception:
        pass
    m.set_editor_property('blend_mode', u.BlendMode.BLEND_TRANSLUCENT)
    m.set_editor_property('disable_depth_test', False)
    m.set_editor_property('translucency_pass', u.MaterialTranslucencyPass.MTP_BEFORE_DOF)
    m.set_editor_property('two_sided', True)
    m.set_editor_property('refraction_method', u.RefractionMode.RM_NONE)
    # The travelling/Gerstner normals below are WORLD-space (built from P.xy and
    # the analytic wave gradient) — the default tangent-space interpretation
    # re-rotates them by the displaced wave slope, which flips NdotL on the
    # lee faces of every swell and shades the wave ribs black. World-space.
    m.set_editor_property('tangent_space_normal', False)
    # Screen-space refraction can displace foreground wings through the ocean.
    output(node(m, 'Constant', r=1.33), 'REFRACTION')
    p = node(m, 'WorldPosition')
    t = node(m, 'Time')
    sd = node(m, 'SceneDepth')
    pd = node(m, 'PixelDepth')
    fn = node(m, 'Fresnel')
    # Live sky-mirror grade: the water director writes SunMirror from the
    # level's weather sunlight every frame (cloudy -> dim sheen, full sun ->
    # hard mirror). The fresnel sky term below reads it, so the ocean surface
    # follows the brightness of the sky.
    sun = node(m, 'CollectionParameter', collection=mpc, parameter_name='SunMirror')
    # v12: the open water body is PURE water — no foam, no crest caps. The
    # wave field below only drives displacement and normals; foam lives solely
    # in M_BreakingSurf (the breaking-surf strip) and M_Foam.
    from gerstner_hlsl import SHORE_EDGE, HEIGHT_INLINE, HEIGHT_GRAD
    def _mpc(name_):
        return node(m, 'CollectionParameter', collection=mpc, parameter_name=name_)
    wave_inputs = {'P': p, 'Amp': _mpc('SwellAmplitude'), 'WL': _mpc('SwellLength'),
                   'CS': _mpc('SwellSpeed'), 'Sea': _mpc('SeaState'),
                   'Dir': _mpc('PrimaryWaveDirection'), 'WT': _mpc('WaveTime')}
    # Base colour: Beer-Lambert depth absorption + Fresnel sky + surf/crest foam.
    # Tuned for the shallow lagoon (floor -300 cm): near shore the turquoise is
    # bright and sand shows through; at 3 m it settles into a rich teal rather
    # than a navy abyss. The deep colour MUST stay in the wave family — a
    # near-black "deep" paints the thick-water crest faces black, which makes
    # the wave ribs read as hard dark bands instead of water. Fresnel reflection
    # is stronger so the sky dominates at grazing angles like real water.
    bc = custom(m, '''float d=max(SceneDepth-PixelDepth,0.0);
  float3 shallow=float3(%.6g,%.6g,%.6g);
  float3 deep=float3(%.6g,%.6g,%.6g);
  // Soft Beer-Lambert: /900 keeps the lagoon luminous instead of dropping to a
  // dark abyss by ~3 m. Bright teal, never near-black.
  float3 water=deep+(shallow-deep)*exp(-d/650.0);
  float3 sky=float3(0.15,0.62,1.12)*lerp(0.95,1.55,Sun);
  // Schlick water fresnel (F0=0.04): mirrors the sky at grazing angles and keeps
  // a visible sheen straight down (floor 0.25 instead of 0.05 — the old floor
  // let the water read as a black slab from above). Sun grades the mirror
  // (SunMirror from the weather sunlight), so the ocean follows the sky's
  // brightness: dim soft sheen under cloud, bright hard mirror in full sun.
  float refl=saturate(0.25+(1.6+0.9*Sun)*Fresnel);
  float3 col=lerp(water, sky, refl);
  // v12: pure water — the sky mirror over Beer-Lambert depth colour, and
  // nothing else. All foam lives in M_BreakingSurf/M_Foam; the open water
  // must never carry foam streaks.
  return col;''' % (
      shore_color[0], shore_color[1], shore_color[2], color[0], color[1], color[2]),
      {'SceneDepth': sd, 'PixelDepth': pd, 'Fresnel': fn, 'Sun': sun})
    output(bc, 'BASE_COLOR')
    # Sky-mirror emissive core: the fresnel sky reflection and a blue body glow
    # are EMITTED (unlit, independent of the sun), so wave slopes and troughs can
    # never shade to black — the old 16%-of-lit-colour floor was far too dim
    # (~0.01..0.07) and the hard black wave faces survived every colour tweak.
    # Steep faces now mirror the sky even where the sun cannot reach them; in
    # full sun the lit diffuse adds sparkle on top of this glow. v12: pure water
    # body — no foam in the emissive (all foam lives in M_BreakingSurf/M_Foam).
    em = custom(m, '''float3 water=float3(%.6g,%.6g,%.6g);
  float3 sky=float3(0.15,0.62,1.12)*lerp(0.95,1.55,Sun);
  float refl=saturate(0.25+(1.6+0.9*Sun)*Fresnel);
  // Body glow floor: water*2.4 — the water is SELF-LUMINOUS HDR blue that
  // survives the EV-14 auto-exposure of a sunny scene (water*0.95 tonemapped
  // down to near-black against sunlit land); the sky mirror rides on top.
  float3 body=lerp(water*2.4, sky*1.05, refl);
  return body;''' % (
        color[0], color[1], color[2]),
        {'Fresnel': fn, 'Sun': sun})
    output(em, 'EMISSIVE_COLOR')
    output(node(m, 'Constant', r=rough), 'ROUGHNESS')
    output(node(m, 'Constant', r=specular), 'SPECULAR')
    # Depth-only opacity with a 0.45 floor: the old 1-exp(-d/110) went ~0.05 at
    # the thin shoreline and ~0.3 in the mid lagoon, so the dark seabed read
    # straight through the "transparent" water and the whole bay went near-black.
    # The floor keeps the water reading as water. v12: no foam term — opacity is
    # pure depth grading (all foam lives in M_BreakingSurf/M_Foam).
    op = custom(m, '''float d=max(SceneDepth-PixelDepth,0.0);
 return saturate(0.45+0.55*(1.0-exp(-d/110.0)));''',
                {'SceneDepth': sd, 'PixelDepth': pd}, 1)
    output(op, 'OPACITY')
    # Travelling normal: long swell, chop, and fine glitter ripple.
    n = custom(m, '''float2 q=P.xy*0.004;
  float2 n=float2(sin(q.x*0.7+q.y*1.1+T*1.0),cos(q.y*1.3-q.x*0.4-T*0.8))*0.62;
  n+=float2(sin(q.x*2.6+q.y*3.1-T*1.8),cos(q.y*2.9-q.x*2.3+T*1.5))*0.30;
 float2 r=P.xy*0.03;
 n+=float2(sin(r.x*1.7+r.y*1.1+T*3.8),cos(r.y*2.1-r.x*0.8-T*3.3))*0.14;
 float2 s=P.xy*0.12;
 n+=float2(sin(s.x*2.3+s.y*1.7-T*6.5),cos(s.y*2.9-s.x*1.3+T*5.4))*0.07;
 float2 f=P.xy*0.5;
 n+=float2(sin(f.x*3.1+f.y*2.3-T*9.0),cos(f.y*3.7-f.x*2.1+T*8.0))*0.03;
 // Kanagawa chop: two fine glitter octaves that GROW toward the shore — the
 // surface turns increasingly fractal as the swells shoal toward the breaking
 // front, echoing the surf strip's build-up. Far out they fade to nothing, so
 // the deep sea stays broad and glassy.
 float edge=10000.0+520.0*sin(P.x*0.00030+1.7)+300.0*sin(P.x*0.00105+4.2)+160.0*sin(P.x*0.0024+0.6)+85.0*sin(P.x*0.0056+2.3)+45.0*sin(P.x*0.013+5.1);
 float chop=saturate(1.0-(P.y-edge)/2800.0);
 chop=chop*chop;
 float2 g=P.xy*1.9;
 n+=float2(sin(g.x*4.7+g.y*3.3+T*13.0),cos(g.y*5.1-g.x*3.9-T*11.0))*0.016*chop;
 float2 h=P.xy*7.5;
 n+=float2(sin(h.x*7.1+h.y*5.3-T*21.0),cos(h.y*7.9-h.x*6.1+T*17.0))*0.006*chop;
 return normalize(float3(n,1.0));''', {'P': p, 'T': t})
    if waves is not None:
        uv = node(m, 'TextureCoordinate')
        rep = node(m, 'Multiply'); rep.set_editor_property('const_b', 300.0); wire(uv, rep, 'A')
        pw = node(m, 'Panner', speed_x=0.0, speed_y=-0.06); wire(rep, pw, 'Coordinate')
        sw = node(m, 'TextureSample', texture=waves)
        sw.set_editor_property('sampler_type', u.MaterialSamplerType.SAMPLERTYPE_NORMAL)
        wire(pw, sw, 'UVs')
        bw = node(m, 'LinearInterpolate', const_alpha=0.45); wire(n, bw, 'A'); wire(sw, bw, 'B', 'RGB')
        n = bw
    # Gerstner displacement + surface slope from the shared spectrum, so the
    # rendered waves stay in lock-step with AShiomoriWaterDirector /
    # Born2FlapWater.cpp SampleWaveHeight. The slope-derived normal shades the
    # 3D wave shape; the travelling swell normal above adds the shimmer at 30%.
    gerst = custom(m, SHORE_EDGE + '''
    float shore=smoothstep(100.0,3000.0,P.y-edge);
''' + HEIGHT_INLINE + '''
    // Choppy Gerstner: displace horizontally toward each crest so swells sharpen
    // into peaked, leaning crests (the classic UE5 "choppy ocean" look) instead
    // of soft round bumps. Choppiness = 30% of amplitude, aligned with the wave.
    float Qx=0.0; float Qy=0.0;
    for(int j=0;j<16;j++)
    {
        float L=Wl*lenF[j];
        float A=Amp*ampF[j]*ampScale;
        float ang=(Dir+dirOff[j])*d2r;
        float K=6.28318530718/L;
        float Om=6.28318530718*Cs/(Wl*sqrt(lenF[j]));
        // Horizontal Gerstner displacement Q*A*sin(theta) — Q=0.5 steepens each
        // crest into a leaning peak. Amplitude, not A*K (the A*K form is ~2 cm
        // and invisible; Q*A is ~12 cm and visibly sharpens the swells).
        float s=A*0.72*sin(K*(P.x*cos(ang)+P.y*sin(ang))-Om*WT+phase[j]);
        Qx-=cos(ang)*s; Qy-=sin(ang)*s;
    }
    Qx*=shore; Qy*=shore; H*=shore;
    return float3(Qx,Qy,H);''',
        wave_inputs, 3)
    output(gerst, 'WORLD_POSITION_OFFSET')
    gerst_normal = custom(m, SHORE_EDGE + '''
    float shore=smoothstep(100.0,3000.0,P.y-edge);
''' + HEIGHT_INLINE + '''
    // Analytic Gerstner gradient (exact slope, not finite difference): the crest
    // faces sharpen into a crisp specular line and the troughs stay broad and
    // bright — the signature "real ocean" shading. Strength 0.8 makes the long
    // swells read clearly (the old finite-difference damped the fine ripple);
    // the brightened deep colour keeps the troughs from ever going near-black.
    float dHdx=0.0; float dHdy=0.0;
    for(int j=0;j<16;j++)
    {
        float L=Wl*lenF[j];
        float A=Amp*ampF[j]*ampScale;
        float ang=(Dir+dirOff[j])*d2r;
        float K=6.28318530718/L;
        float Om=6.28318530718*Cs/(Wl*sqrt(lenF[j]));
        float s=A*K*sin(K*(P.x*cos(ang)+P.y*sin(ang))-Om*WT+phase[j]);
        dHdx-=cos(ang)*s; dHdy-=sin(ang)*s;
    }
    dHdx*=shore; dHdy*=shore;
    return normalize(float3(-dHdx*1.05,-dHdy*1.05,1.0));''',
        wave_inputs, 3)
    wave_normal = custom(m, 'return normalize(A + float3(B.xy*0.30,0.0));',
                         {'A': gerst_normal, 'B': n}, 3)
    output(wave_normal, 'NORMAL')
    material_usage_flags(m)
    lib.recompile_material(m)
    assert ela.save_asset(path), 'Failed to save ' + path
    _assert_translucent_water(m, 'after bake/save')
    return m


def sand_material(name, diffuse, normal, rough=0.8, rough_tex=None, tiling_cm=300.0,
                  relief_scale=0.02, relief_strength=0.6, normal_strength=0.6,
                  pebble=None):
    """Beach sand: macro albedo + authored normal, an aperiodic height field
    (parallax + fake AO + gradient normal), and a fine grain — shared verbatim
    with the headlands so the strand reads as one continuous surface. Wetness
    (darkening, gloss, caustics) now lives inside sand_surface.surface(), driven
    by world height, so the dry/wet hand-off across the beach, seabed and
    headland has no hard material seam.

    `relief_scale` is retained for map-generator callers but superseded: the
    grain/undulation scales now live together in sand_surface.surface().
    """
    path = '/Game/Shiomori/Materials/M_' + name
    m = u.load_asset(path) if ela.does_asset_exist(path) else assets.create_asset(
        'M_' + name, '/Game/Shiomori/Materials', u.Material, u.MaterialFactoryNew())
    lib.delete_all_material_expressions(m)
    m.set_editor_property('tangent_space_normal', False)
    from sand_surface import surface
    bc, sand_normal, sand_rough = surface(
        m, diffuse, normal, rough_tex, node, custom, mpc=make_water_mpc(),
        macro_cm=tiling_cm, relief_strength=relief_strength,
        normal_strength=normal_strength)
    # Stone/pebble strand: a value-noise-wobbled ramp on |x| grades the fine sand
    # into coarser, darker stone pebbles toward the beach ends, so the sand hands
    # off to the headland rock with no hard straight seam.
    pebble_blend = None
    pebble_n = None
    if pebble is not None:
        from shore_antitiling import HLSL
        pd, pn, _, peb_tint, peb_start, peb_end = pebble
        ppos = node(m, 'WorldPosition')
        # Stochastic (rotated + jittered) basalt sampling, same ShoreSampling
        # lattice fold as the eastern headland strand: a bare photo tile at a
        # fixed world scale reads as a loud repeating pattern on the beach ends
        # (fully visible at the island-beach POI where the pebble blend saturates).
        # The fold destroys the tiling, so the strand reads as continuous pebble.
        peb_scale = 140.0
        peb_code = 'float3 t=shore.sampleSurface(T,TSampler,P.xy/%g,false);\n' % peb_scale
        if peb_tint is not None:
            peb_code += 'return t*float3(%g,%g,%g);' % peb_tint
        else:
            peb_code += 'return t;'
        pc = custom(m, HLSL + peb_code, {'T': node(m, 'TextureObject', texture=pd), 'P': ppos}, 3)
        pebble_n = custom(m, HLSL + 'float3 t=shore.sampleSurface(T,TSampler,P.xy/%g,true);\n'
                             'return normalize(float3(t.xy*.8,max(.2,t.z)));' % peb_scale,
                          {'T': node(m, 'TextureObject', texture=pn), 'P': ppos}, 3)
        pnx = node(m, 'Multiply'); wire(ppos, pnx, 'A'); pnx.set_editor_property('const_b', 0.00009)
        pnz = node(m, 'Noise', levels=2, output_min=-1.0, output_max=1.0); wire(pnx, pnz, '')
        pebble_blend = custom(m, 'return (1-smoothstep(30000,34000,P.x))*smoothstep(%g + N*%g, %g, abs(P.x));'
                              % (peb_start, (peb_end - peb_start) * 0.16, peb_end),
                              {'P': ppos, 'N': pnz}, 1)
        bc = custom(m, 'return lerp(A.rgb, B.rgb, W);',
                    {'A': bc, 'B': pc, 'W': pebble_blend}, 3)
    output(bc, 'BASE_COLOR')
    output(sand_rough, 'ROUGHNESS')
    p = node(m, 'WorldPosition')
    n = sand_normal
    if pebble is not None:
        n = custom(m, 'return normalize(lerp(A, B, W));',
                   {'A': n, 'B': pebble_n, 'W': pebble_blend}, 3)
    output(n, 'NORMAL')
    if name == 'Sand':
        from east_strand_material import blend
        rb = lib.get_material_property_input_node(m, u.MaterialProperty.MP_ROUGHNESS)
        # Existing roughness samples use the R output; make it explicit before
        # passing the expression into a custom float input.
        rb = custom(m, 'return R.r;', {'R': rb}, 1)
        bc, n, rb = blend(m, p, bc, n, rb, node, custom)
        output(bc, 'BASE_COLOR'); output(n, 'NORMAL'); output(rb, 'ROUGHNESS')
    material_usage_flags(m)
    lib.recompile_material(m)
    assert ela.save_asset(path), 'Failed to save ' + path
    return m


# --------------------------------------------------------------------------- #
# Parhelion weather staging: a realistic sky does NOT show every halo at once. #
# The apparition is strongly rarity-staged — a normal event is just the sun +  #
# a thin cirrostratus veil + 1-2 sun dogs + a weak 22-degree halo. Tangent    #
# arcs, the sun pillar and the circumzenithal arc are rare add-ons, and the   #
# full simultaneous display is a ~1% sliver, not a debug-menu checkbox.       #
# --------------------------------------------------------------------------- #
PARHELION_WEATHER = [
    # weight, name,                 halo, dogL, dogR, pillar, columns, cza, cloud
    (50, 'CLEAR',              dict(halo=0.0,  dog_l=0.0, dog_r=0.0, pillar=0.0, columns=0.0, cza=0.0, cloud=0.0)),
    (20, 'CIRROSTRATUS',       dict(halo=0.6,  dog_l=1.0, dog_r=1.0, pillar=0.0, columns=0.0, cza=0.0, cloud=0.5)),
    (12, 'CIRROSTRATUS_1DOG',  dict(halo=0.45, dog_l=1.0, dog_r=0.0, pillar=0.0, columns=0.0, cza=0.0, cloud=0.45)),
    (8,  'CIRROSTRATUS_FAINT', dict(halo=0.35, dog_l=0.8, dog_r=0.8, pillar=0.0, columns=0.0, cza=0.0, cloud=0.3)),
    (5,  'BRIGHT_DOGS',        dict(halo=0.8,  dog_l=1.0, dog_r=1.0, pillar=0.6, columns=0.0, cza=0.0, cloud=0.25)),
    (3,  'TANGENT_ARCS',       dict(halo=0.7,  dog_l=1.0, dog_r=1.0, pillar=0.0, columns=1.0, cza=0.0, cloud=0.35)),
    (1,  'FULL_DISPLAY',       dict(halo=1.0,  dog_l=1.0, dog_r=1.0, pillar=1.0, columns=1.0, cza=0.9, cloud=0.6)),
]
PARHELION_BY_NAME = {name: gates for _, name, gates in PARHELION_WEATHER}
# Art direction uses a persistent full display; the weighted presets above
# remain available only when PARHELION_FORCE_WEATHER is explicitly set to None.
PARHELION_DEFAULT = dict(PARHELION_BY_NAME['FULL_DISPLAY'])
# Force a state name for a deterministic sky, or None to roll the weighted table.
PARHELION_FORCE_WEATHER = 'FULL_DISPLAY'
WEATHER_SEED = 42

def pick_parhelion_weather(seed):
    """Deterministic weighted pick so a regeneration reproduces the same sky."""
    rng = random.Random(seed)
    roll = rng.uniform(0.0, sum(w for w, _, _ in PARHELION_WEATHER))
    acc = 0.0
    for weight, name, gates in PARHELION_WEATHER:
        acc += weight
        if roll <= acc:
            return name, dict(gates)
    return PARHELION_WEATHER[-1][1], dict(PARHELION_WEATHER[-1][2])


def sun_parhelion_material(sun_dir, weather=None):
    """Screen-space parhelion post-process: the ~22-degree halo, two parhelia
    (sun dogs) with spectral dispersion, and the faint parhelic circle around
    the existing atmosphere sun. The sun disc itself is NOT re-drawn here (the
    DirectionalLight + SkyAtmosphere already render it); this material only adds
    the halo/dogs additively. The static sun direction is baked in and projected
    against CameraVectorWS each frame, so the apparition tracks the real sun at
    any camera orientation. Preserve the input scene and add bounded light
    after tonemapping, with scene-depth occlusion."""
    w = dict(weather) if weather else dict(PARHELION_DEFAULT)
    path = '/Game/Shiomori/Materials/M_SunParhelion'
    m = u.load_asset(path) if ela.does_asset_exist(path) else assets.create_asset(
        'M_SunParhelion', '/Game/Shiomori/Materials', u.Material, u.MaterialFactoryNew())
    lib.delete_all_material_expressions(m)
    m.set_editor_property('material_domain', u.MaterialDomain.MD_POST_PROCESS)
    # Post-process emissive replaces scene color; surface additive blending
    # does not preserve the input frame. Composite PostProcessInput0 explicitly.
    m.set_editor_property('blend_mode', u.BlendMode.BLEND_OPAQUE)
    m.set_editor_property('blendable_location', u.BlendableLocation.BL_SCENE_COLOR_AFTER_TONEMAPPING)
    m.set_editor_property('shading_model', u.MaterialShadingModel.MSM_UNLIT)
    m.set_editor_property('two_sided', True)
    sd = node(m, 'VectorParameter', parameter_name='SunDirection', default_value=u.LinearColor(sun_dir[0], sun_dir[1], sun_dir[2], 0.0))
    view = node(m, 'CameraVectorWS')
    scene = node(m, 'SceneTexture', scene_texture_id=u.SceneTextureId.PPI_POST_PROCESS_INPUT0)
    depth = node(m, 'SceneTexture', scene_texture_id=u.SceneTextureId.PPI_SCENE_DEPTH)
    code = f'''float3 R = normalize(-ViewToCamera);
    float3 S = normalize(SunDir);
  
    // True angular separation between the view ray and the sun (FOV-independent).
    float ang = acos(clamp(dot(R, S), -1.0, 1.0));
    float elS = asin(clamp(S.z, -1.0, 1.0));
    float elR = asin(clamp(R.z, -1.0, 1.0));
    float dEl = elR - elS;
    float dAz = atan2(R.y, R.x) - atan2(S.y, S.x);
    dAz = atan2(sin(dAz), cos(dAz));
  
    // Above-horizon mask so the halo's lower arc is occluded by the sea instead
    // of being painted over it.
    float skyMask = smoothstep(0.0, 0.025, R.z) * step(10000000.0, SceneDepth.r);
  
    float R22 = 0.38397; // 22 degrees: the halo minimum-deviation angle (fixed ring)
    // Physical parhelion geometry — the sun dogs are NOT pinned to the halo. For a
    // horizontal ice plate the in-plane effective index is n/cos(h), so the dog's
    // minimum deviation grows with solar altitude and the pair drifts OUTSIDE the
    // 22 deg halo, turning taller and more diffuse as the sun climbs. At h=0 they
    // coincide at 22 deg and vanish beyond ~49 deg.
    float nIce = 1.31;
    float dev = 2.0 * asin(clamp(nIce / (2.0 * max(cos(elS), 1e-3)), -1.0, 1.0)) - 1.0471976;
    float phi = acos(clamp((cos(dev) - sin(elS) * sin(elS)) / (cos(elS) * cos(elS) + 1e-5), -1.0, 1.0));

    // Sun-altitude driver: parhelia are characteristically compact and intense
    // at a low sun (0-10 deg above the horizon) and diffuse/weak higher up.
    float sunDeg = elS * 57.2958;
    float lowSun = 1.0 - smoothstep(8.0, 20.0, sunDeg);
    float compact = lerp(1.0, 1.5, lowSun);
  
    // The sun disc itself is rendered by the DirectionalLight + SkyAtmosphere
    // (atmosphere_sun_light=True); this material only adds the halo, the two
    // parhelia and the parhelic circle around it. Re-drawing the disc here
    // produced a blown-out double sun.
  
    // (2) 22-degree halo: weak and azimuthally broken into bright/dim arcs, not
    // a perfect bright ring. Sharp reddish inner edge, soft bluish outer falloff.
    float haloEdge = ang - R22;
    float frag = 0.55 + 0.45 * (0.5 + 0.5 * sin(dAz * 2.0 + 1.3))
                          * (0.5 + 0.5 * sin(dAz * 5.0 + 0.4));
    float halo = smoothstep(-0.010, 0.0015, haloEdge) * exp(-haloEdge * 20.0) * frag;
    float3 haloCol = lerp(float3(1.0, 0.56, 0.36), float3(0.80, 0.90, 1.0), saturate(haloEdge * 18.0));
  
    // Sun dogs: altitude-dependent position (see phi above). Vertically-stretched
    // diffuse rectangular-oval (superellipse), red on the sun-facing inner edge.
    // t = 1 -> sun side (red inner edge), t = 0 -> outward tail. As the sun climbs they drift
    // outside the halo, stretch taller and soften.
    float tallness = lerp(1.0, 2.2, 1.0 - lowSun);
    float softness = lerp(1.4, 2.0, 1.0 - lowSun);
    float dogW = 60.0 * compact;
    float tL = saturate((dAz + phi) * dogW + 0.5);
    float tR = saturate(-(dAz - phi) * dogW + 0.5);

    float sxL = abs(dAz + phi) * (60.0 * compact);
    float syL = abs(dEl) * (40.0 * compact / tallness);
    float dogL = exp(-pow(pow(pow(sxL, softness) + pow(syL, softness), 1.0 / softness), 2.0));
    float sxR = abs(dAz - phi) * (60.0 * compact);
    float syR = abs(dEl) * (40.0 * compact / tallness);
    float dogR = exp(-pow(pow(pow(sxR, softness) + pow(syR, softness), 1.0 / softness), 2.0));
  
    // Spectral dispersion across each parhelion: red on the sun-facing inner
    // edge (t=1) running through orange/yellow to a pale blue-white tail on the
    // outer edge (t=0). Mostly saturated so the rainbow reads clearly.
    float3 dogColL = float3(0.92, 0.93, 0.97);
    dogColL = lerp(dogColL, float3(0.45, 0.62, 0.95), smoothstep(0.00, 0.28, tL));
    dogColL = lerp(dogColL, float3(0.95, 0.90, 0.55), smoothstep(0.28, 0.55, tL));
    dogColL = lerp(dogColL, float3(1.00, 0.55, 0.20), smoothstep(0.55, 0.80, tL));
    dogColL = lerp(dogColL, float3(1.00, 0.12, 0.08), smoothstep(0.80, 1.00, tL));
    float lumL = dot(dogColL, float3(0.299, 0.587, 0.114));
    dogColL = lerp(float3(lumL, lumL, lumL), dogColL, 0.65);
  
    float3 dogColR = float3(0.92, 0.93, 0.97);
    dogColR = lerp(dogColR, float3(0.45, 0.62, 0.95), smoothstep(0.00, 0.28, tR));
    dogColR = lerp(dogColR, float3(0.95, 0.90, 0.55), smoothstep(0.28, 0.55, tR));
    dogColR = lerp(dogColR, float3(1.00, 0.55, 0.20), smoothstep(0.55, 0.80, tR));
    dogColR = lerp(dogColR, float3(1.00, 0.12, 0.08), smoothstep(0.80, 1.00, tR));
    float lumR = dot(dogColR, float3(0.299, 0.587, 0.114));
    dogColR = lerp(float3(lumR, lumR, lumR), dogColR, 0.65);
  
    // (7) Ice-crystal quality gate: near-spectral (ghostly) by default, and
    // prominent only under excellent plate conditions. This is the master gain
    // for the whole apparition; the sun itself is the real sun and stays bright
    // regardless. Raise iceQuality toward 1.0 to make the apparition distinct.
    // Independent crystal populations let a field light only one mechanism
    // (plates = sun dogs/CZA/pillar, columns = tangent arcs, random = halo).
    float iceQuality = 1.0;
    float iceGain = lerp(0.08, 1.0, iceQuality);
    // Staggered rarity: each crystal population is gated independently so a
    // normal event is just sun + thin cirrostratus + 1-2 sun dogs + a weak
    // halo. Tangent arcs, the pillar and the CZA are strongly staged rarities.
    float gHalo   = iceGain * {w['halo']};
    float gDogL   = iceGain * {w['dog_l']};
    float gDogR   = iceGain * {w['dog_r']};
    float gPillar = iceGain * {w['pillar']};
    float gColumn = iceGain * {w['columns']};
    float gCza    = iceGain * {w['cza']};
  
    // (9) Long whitish tail running outward along the parhelic circle.
    float tailL = exp(-pow(dEl * 90.0, 2.0))
                * smoothstep(phi - 0.12, phi + 0.08, -dAz)
                * exp(-max(0.0, -dAz - phi) * 0.55);
    float tailR = exp(-pow(dEl * 90.0, 2.0))
                * smoothstep(phi - 0.12, phi + 0.08, dAz)
                * exp(-max(0.0, dAz - phi) * 0.55);
    float3 tailCol = float3(0.93, 0.91, 0.87);
  
    // Parhelic circle: a very weak horizontal whitish light band at sun
    // altitude, running through the sun and both sun dogs. Not a complete
    // circle — it fades with azimuth and is faintly reinforced at the dogs.
    float pcBand = exp(-pow(dEl * 14.0, 2.0));
    float pcFade = exp(-abs(dAz) * 0.22);
    float pcDog  = 1.0 + 0.8 * (exp(-pow((dAz + phi) * 7.0, 2.0))
                              + exp(-pow((dAz - phi) * 7.0, 2.0)));
    float circle = pcBand * pcFade * pcDog * 0.07;
  
    // Sun-visibility gate removed: `ang` (view-vs-sun angle) already suppresses
    // the sun disc when the sun is behind the camera (R never aligns with S),
    // and the clip-space projection of a DIRECTION was fragile under LWC.
  
    // (10) Sun pillar: a vertical golden/white streak above (and reflected
    // below) the sun from reflection off falling plates. No refraction, hence
    // no spectral colour — just a warm column, golder at a low sun.
    float pillar = exp(-pow(dAz * 160.0, 2.0)) * exp(-pow(dEl * 9.0, 2.0));
    float3 pillarCol = lerp(float3(1.0, 0.98, 0.92), float3(1.0, 0.82, 0.55), lowSun);

    // (11) Tangent arcs (horizontal columns): an upper V-bow touching the halo
    // top and a lower inverted V-bow touching the halo bottom at a low sun. As
    // the sun climbs the bows broaden and merge into a circumscribed halo (an
    // oval tangent to the ring at top and bottom). Red on the sun-facing edge.
    float merge = smoothstep(20.0, 55.0, sunDeg);
    float arcAz = abs(dAz);
    float arcExtent = lerp(0.20, 1.5708, merge);
    float arcEnd = 1.0 - smoothstep(arcExtent * 0.55, arcExtent, arcAz);
    float vEl = R22 - R22 * 0.32 * pow(arcAz, 1.8);
    float oEl = R22 * cos(clamp(arcAz, 0.0, 1.5708));
    float arcElUp = lerp(vEl, oEl, merge);
    float arcElLo = -arcElUp;
    float arcUp = exp(-pow((dEl - arcElUp) * 150.0, 2.0)) * arcEnd;
    float arcLo = exp(-pow((dEl - arcElLo) * 150.0, 2.0)) * arcEnd;
    float arcT = saturate((ang - R22) * 20.0 + 0.5);
    float3 arcCol = float3(1.00, 0.45, 0.30);
    arcCol = lerp(arcCol, float3(1.00, 0.75, 0.45), smoothstep(0.0, 0.35, arcT));
    arcCol = lerp(arcCol, float3(0.85, 0.90, 0.92), smoothstep(0.35, 0.75, arcT));
    arcCol = lerp(arcCol, float3(0.92, 0.94, 0.97), smoothstep(0.75, 1.0, arcT));
    float arcLum = dot(arcCol, float3(0.299, 0.587, 0.114));
    arcCol = lerp(float3(arcLum, arcLum, arcLum), arcCol, 0.45);

    // (12) Circumzenithal arc (CZA): the most colourful halo, an inverted
    // rainbow high above the sun on a circle around the ZENITH (not the sun),
    // at zenith distance 46deg - h. Red on the lower (sun-facing) side, blue up.
    // Fully saturated and gated as a rare event.
    float zenAng = acos(clamp(R.z, -1.0, 1.0));
    float czaZen = 0.80285 - elS;
    float czaVisible = step(0.0, czaZen) * step(sunDeg, 32.0);
    float czaArc = exp(-pow((zenAng - czaZen) * 100.0, 2.0));
    float czaAz = exp(-pow(abs(dAz) * 9.0, 2.0));
    float cza = czaArc * czaAz * czaVisible;
    float czaT = saturate(-(zenAng - czaZen) * 60.0 + 0.5);
    float3 czaCol = float3(1.0, 0.15, 0.10);
    czaCol = lerp(czaCol, float3(1.0, 0.55, 0.15), smoothstep(0.0, 0.3, czaT));
    czaCol = lerp(czaCol, float3(1.0, 0.9, 0.2), smoothstep(0.3, 0.5, czaT));
    czaCol = lerp(czaCol, float3(0.3, 0.9, 0.4), smoothstep(0.5, 0.7, czaT));
    czaCol = lerp(czaCol, float3(0.2, 0.5, 1.0), smoothstep(0.7, 1.0, czaT));
    // (cirrus veil removed: its full-sky sine field read as screen artifacts)

    float3 contrib = float3(0.0, 0.0, 0.0);
    contrib += haloCol * halo * (1.20 * gHalo * lerp(0.7, 1.0, lowSun)) * skyMask;
    contrib += dogColL * dogL * (2.00 * gDogL * lerp(1.2, 2.5, lowSun)) * skyMask;
    contrib += dogColR * dogR * (2.00 * gDogR * lerp(1.2, 2.5, lowSun)) * skyMask;
    contrib += tailCol * tailL * (0.20 * gDogL * lerp(0.7, 1.0, lowSun)) * skyMask;
    contrib += tailCol * tailR * (0.20 * gDogR * lerp(0.7, 1.0, lowSun)) * skyMask;
    contrib += float3(0.96, 0.95, 0.92) * circle * gHalo * skyMask;
    contrib += pillarCol * pillar * (0.45 * gPillar * lerp(0.5, 1.2, lowSun)) * skyMask;
    contrib += arcCol * (arcUp + arcLo) * (0.16 * gColumn * lerp(0.8, 1.0, lowSun)) * skyMask;
    contrib += czaCol * cza * (0.6 * gCza) * skyMask;

    // A double rainbow opposite the sun, with reversed secondary spectrum.
    float antiAngle = acos(clamp(dot(R, -S), -1.0, 1.0));
    float bowT = saturate((antiAngle - 0.69813) / 0.03491);
    float3 bowColor = saturate(1.5 - abs(4.0 * bowT - float3(3.0, 2.0, 1.0)));
    float bow = smoothstep(0.695, 0.700, antiAngle) * (1.0 - smoothstep(0.730, 0.736, antiAngle));
    float secondT = 1.0 - saturate((antiAngle - 0.87266) / 0.05236);
    float3 secondColor = saturate(1.5 - abs(4.0 * secondT - float3(3.0, 2.0, 1.0)));
    float secondBow = smoothstep(0.869, 0.875, antiAngle) * (1.0 - smoothstep(0.922, 0.929, antiAngle));
    contrib += (0.45 * bowColor * bow + 0.18 * secondColor * secondBow) * gHalo * skyMask;
    // Bounded display-space light preserves color instead of clipping broad
    // HDR-era lobes to white after tonemapping.
    return SceneColor.rgb + (1.0 - saturate(SceneColor.rgb)) * (1.0 - exp(-0.7 * contrib));'''
    h = node(m, 'Custom', code=code, output_type=u.CustomMaterialOutputType.CMOT_FLOAT3)
    pins = []
    for nm in ('SunDir', 'ViewToCamera', 'SceneColor', 'SceneDepth'):
        pin = u.CustomInput()
        pin.set_editor_property('input_name', nm)
        pins.append(pin)
    h.set_editor_property('inputs', pins)
    wire(sd, h, 'SunDir')
    wire(view, h, 'ViewToCamera')
    wire(scene, h, 'SceneColor', 'Color')
    wire(depth, h, 'SceneDepth', 'Color')
    output(h, 'EMISSIVE_COLOR')
    material_usage_flags(m)
    lib.recompile_material(m)
    assert ela.save_asset(path), 'Failed to save ' + path
    return m


def apply_post_process():
    """Unbound post-process volume: camera-side optics only — gentle bloom for
    specular glitter and screen-space reflections for wet sand/water. The
    parhelion is a separate post-process blendable (M_SunParhelion) attached by
    the pawn to the camera. Property names are UE5.8."""
    vol = u.EditorLevelLibrary.spawn_actor_from_class(u.PostProcessVolume, u.Vector(0, 0, 0))
    vol.set_actor_label('Shiomori PostProcess')
    vol.set_editor_property('unbound', True)
    s = vol.settings
    for k, v in (('bloom_intensity', 1.15),
                 ('bloom_threshold', 0.85),
                 ('screen_space_reflection_intensity', 90.0),
                 ('screen_space_reflection_quality', 80.0),
                 ('screen_space_reflection_max_roughness', 0.6),
                 ('auto_exposure_min_brightness', 0.5),
                 ('auto_exposure_max_brightness', 0.5)):
        try:
            s.set_editor_property(k, v)
        except Exception:
            pass
    try:
        s.set_editor_property('reflection_method', u.ReflectionMethod.RM_LUMEN)
    except Exception:
        pass
    try:
        vol.set_editor_property('settings', s)
    except Exception as e:
        u.log_warning('Shiomori post-process settings failed: ' + str(e))


def fpv_fisheye_material():
    """Fullscreen barrel-distortion (fisheye) post-process material for the FPV
    onboard camera. Samples the scene colour (PostProcessInput0) through a
    radial barrel remap so the FPV lens reads as a wide fisheye rather than a
    flat perspective. Applied by the flight pawn to FpvCamera only."""
    path = '/Game/UI/M_FpvFisheye'
    u.EditorAssetLibrary.make_directory('/Game/UI')
    m = u.load_asset(path) if ela.does_asset_exist(path) else assets.create_asset(
        'M_FpvFisheye', '/Game/UI', u.Material, u.MaterialFactoryNew())
    lib.delete_all_material_expressions(m)
    m.set_editor_property('material_domain', u.MaterialDomain.MD_POST_PROCESS)
    m.set_editor_property('blend_mode', u.BlendMode.BLEND_OPAQUE)
    m.set_editor_property('shading_model', u.MaterialShadingModel.MSM_UNLIT)
    sp = node(m, 'ScreenPosition')
    barrel = node(m, 'Constant', r=0.30)
    aspect = node(m, 'Constant', r=1.7778)
    # Let the SceneTexture expression declare and sample the scene input.
    # A function prototype inside a Custom expression does not implement it.
    code = '''float2 uv = ScreenUV - 0.5;
    uv.x *= Aspect;
    float r2 = dot(uv, uv);
    uv *= (1.0 + Barrel * r2);
    uv.x /= Aspect;
    float2 suv = uv + 0.5;
    return saturate(suv);'''
    h = custom(m, code, {'ScreenUV': sp, 'Barrel': barrel, 'Aspect': aspect}, 2)
    scene = node(m, 'SceneTexture', scene_texture_id=u.SceneTextureId.PPI_POST_PROCESS_INPUT0)
    wire(h, scene, 'UVs')
    output(scene, 'EMISSIVE_COLOR', 'Color')
    lib.recompile_material(m)
    assert ela.save_asset(path), 'Failed to save ' + path
    return m


# --------------------------------------------------------------------------- #
# Import the CC0 surface set (downloaded by fetch_shiomori_assets.py).        #
# --------------------------------------------------------------------------- #
sand_d = load_texture('sand_02', 'Diffuse', 'T_Sand_Diffuse')
sand_n = load_texture('sand_02', 'nor_dx', 'T_Sand_Normal', normal=True, srgb=False)
sand_r = load_texture('sand_02', 'Rough', 'T_Sand_Rough', srgb=False)
concrete_d = load_texture('concrete_floor_02', 'Diffuse', 'T_Concrete_Diffuse')
concrete_n = load_texture('concrete_floor_02', 'nor_dx', 'T_Concrete_Normal', normal=True, srgb=False)
concrete_r = load_texture('concrete_floor_02', 'Rough', 'T_Concrete_Rough', srgb=False)
worn_d = load_texture('concrete_worn', 'Diffuse', 'T_ConcreteWorn_Diffuse')
worn_n = load_texture('concrete_worn', 'nor_dx', 'T_ConcreteWorn_Normal', normal=True, srgb=False)
worn_r = load_texture('concrete_worn', 'Rough', 'T_ConcreteWorn_Rough', srgb=False)
basalt_d = load_texture('aerial_rocks_02', 'Diffuse', 'T_Basalt_Diffuse')
basalt_n = load_texture('aerial_rocks_02', 'nor_dx', 'T_Basalt_Normal', normal=True, srgb=False)
basalt_r = load_texture('aerial_rocks_02', 'Rough', 'T_Basalt_Rough', srgb=False)


def opt_texture(subdir, stem, name, normal=False, srgb=True):
    """Load an optional, user-supplied texture; returns None when absent."""
    if ela.does_asset_exist('/Game/Shiomori/Textures/' + name):
        return u.load_asset('/Game/Shiomori/Textures/' + name)
    if not (ROOT / subdir / (stem + '.jpg')).exists():
        return None
    return load_texture(subdir, stem, name, normal=normal, srgb=srgb)


# Optional, user-generated textures (drop into Saved/ShiomoriSource). Each is
# a seamless square .jpg; normals are linear, color maps are sRGB.
wave_n = opt_texture('ocean_waves', 'nor', 'T_Waves_Normal', normal=True, srgb=False)
white_d = opt_texture('white_panel', 'Diffuse', 'T_White_Diffuse')
white_n = opt_texture('white_panel', 'nor', 'T_White_Normal', normal=True, srgb=False)
white_r = opt_texture('white_panel', 'Rough', 'T_White_Rough', srgb=False)
sand_d2 = opt_texture('sand_beach', 'Diffuse', 'T_SandBeach_Diffuse')
sand_n2 = opt_texture('sand_beach', 'nor', 'T_SandBeach_Normal', normal=True, srgb=False)
sand_r2 = opt_texture('sand_beach', 'Rough', 'T_SandBeach_Rough', srgb=False)
if sand_d2:
    sand_d, sand_n, sand_r = sand_d2, sand_n2 or sand_n, sand_r2 or sand_r

# --------------------------------------------------------------------------- #
# Build the PBR material palette.                                             #
# --------------------------------------------------------------------------- #
mats = {}
mats['Sand'] = sand_material('Sand', sand_d, sand_n, rough_tex=sand_r, tiling_cm=300.0,
                             normal_strength=0.65,
                             pebble=(basalt_d, basalt_n, basalt_r, (0.55, 0.55, 0.56), 36000.0, 44800.0))
mats['WetSand'] = sand_material('WetSand', sand_d, sand_n, rough_tex=sand_r, tiling_cm=300.0,
                                normal_strength=0.65)
mats['Concrete'] = concrete_material('Concrete', worn_d, worn_n, worn_r,
                                     scale_cm=300.0, normal_strength=0.5)
mats['Basalt'] = pbr_material('Basalt', diffuse=basalt_d, normal=basalt_n, rough=0.92,
                              tiling=('uv', 2.0), normal_strength=0.9,
                              tint=(0.52, 0.52, 0.55))
mats['Industry'] = pbr_material('Industry', diffuse=concrete_d, normal=concrete_n,
                                rough=0.7, tiling=('uv', 10.0), normal_strength=0.5,
                                tint=(0.68, 0.66, 0.58))
mats['Road'] = pbr_material('Road', diffuse=concrete_d, normal=concrete_n, rough=0.88,
                            tiling=('world', 200.0), normal_strength=0.5,
                            tint=(0.12, 0.13, 0.15))
mats['Wood'] = pbr_material('Wood', color=(0.3, 0.17, 0.085), rough=0.62,
                            specular=0.4, noise_var=0.05)
mats['Ivory'] = pbr_material('Ivory', diffuse=concrete_d, normal=concrete_n, rough=0.5,
                             tiling=('world', 60.0), normal_strength=0.3,
                             tint=(0.86, 0.87, 0.83))
mats['Sterile'] = pbr_material('Sterile', diffuse=white_d or concrete_d, normal=white_n or concrete_n,
                               rough_tex=white_r or concrete_r, tiling=('world', 150.0),
                               normal_strength=0.3, tint=(0.93, 0.94, 0.93))
mats['Teal'] = pbr_material('Teal', color=(0.03, 0.3, 0.32), rough=0.42, specular=0.6,
                            metallic=0.15, noise_var=0.02)
mats['Orange'] = pbr_material('Orange', color=(0.8, 0.25, 0.075), rough=0.45,
                              specular=0.55, noise_var=0.02)
mats['Window'] = pbr_material('Window', color=(0.04, 0.1, 0.13), rough=0.12,
                              metallic=0.85, specular=1.0)
mats['Bush'] = pbr_material('Bush', color=(0.09, 0.24, 0.13), rough=0.85, specular=0.4)
mats['Crop'] = pbr_material('Crop', color=(0.16, 0.40, 0.13), rough=0.9, specular=0.3, noise_var=0.06)
# Sweet potato canopy: the sprawling, tilted heart-leaves must shade on both
# sides (two-sided foliage) so no leaf ever reads as a black backface from above.
crop = mats['Crop']
crop.set_editor_property('two_sided', True)
crop.set_editor_property('shading_model', u.MaterialShadingModel.MSM_TWO_SIDED_FOLIAGE)
output(node(crop, 'Constant3Vector', constant=u.LinearColor(0.09, 0.16, 0.05)), 'SUBSURFACE_COLOR')
lib.recompile_material(crop)
assert ela.save_asset('/Game/Shiomori/Materials/M_Crop')
mats['Earth'] = pbr_material('Earth', diffuse=sand_d, normal=sand_n, rough_tex=sand_r,
                             tiling=('world', 260.0), normal_strength=0.6,
                             tint=(0.44, 0.46, 0.37))
# Coastal headland terrain: world-space sand/grass/basalt blend that replaces
# the coarse vertex-coloured valley material on the enclosing land tongues. It
# transitions naturally into the beach sand at the waterline and breaks the
# flat, repetitive look with value-noise-wandered seams.
grass_d = u.load_asset('/Game/Nature/Textures/T_aerial_grass_rock_Diffuse')
grass_n = u.load_asset('/Game/Nature/Textures/T_aerial_grass_rock_nor_dx')
grass_r = u.load_asset('/Game/Nature/Textures/T_aerial_grass_rock_Rough')
mats['Headland'] = (coastal_terrain_material(
    'Headland', (sand_d, sand_n, sand_r), (grass_d, grass_n, grass_r),
    (basalt_d, basalt_n, basalt_r), scale_cm=240.0)
    if grass_d and grass_n and grass_r else mats['Earth'])
mats['Water'] = water_material('Water', (0.04, 0.55, 0.72), rough=0.02, specular=1.0,
                              shore_color=(0.05, 0.64, 0.72), waves=wave_n)
def foam_material():
    """Translucent shoreline foam (M_Foam): soft noisy edges, always-white base,
    and a SunAmount-driven emissive so full sun makes it gleam while overcast/
    night keeps it flat white."""
    foam = u.load_asset('/Game/Shiomori/Materials/M_Foam') if ela.does_asset_exist('/Game/Shiomori/Materials/M_Foam') else pbr_material('Foam', color=(0.9, 0.94, 0.93), rough=0.35, specular=0.3)
    foam.set_editor_property('blend_mode', u.BlendMode.BLEND_TRANSLUCENT)
    foam.set_editor_property('two_sided', True)
    lib.delete_all_material_expressions(foam)
    output(node(foam, 'Constant3Vector', constant=u.LinearColor(0.92, 0.95, 0.95)), 'BASE_COLOR')
    output(node(foam, 'Constant', r=0.35), 'ROUGHNESS')
    wp = node(foam, 'WorldPosition')
    sc = node(foam, 'Multiply')
    sc.set_editor_property('const_b', 0.02)
    wire(wp, sc, 'A')
    # Drift the foam edge over time so the surf line subtly breathes and rolls.
    tm = node(foam, 'Time')
    spd = node(foam, 'Multiply')
    spd.set_editor_property('const_b', 14.0)
    wire(tm, spd, 'A')
    z0 = node(foam, 'Constant', r=0.0)
    t2 = node(foam, 'AppendVector')
    wire(spd, t2, 'A')
    wire(z0, t2, 'B')
    t3 = node(foam, 'AppendVector')
    wire(t2, t3, 'A')
    wire(z0, t3, 'B')
    add = node(foam, 'Add')
    wire(sc, add, 'A')
    wire(t3, add, 'B')
    nz = node(foam, 'Noise', levels=3, output_min=0.0, output_max=1.0)
    wire(add, nz, '')
    op = node(foam, 'Multiply')
    op.set_editor_property('const_b', 0.5)
    wire(nz, op, 'A')
    output(op, 'OPACITY')
    # Sun glow: always-white foam that gleams in full sun (SunAmount 0..1).
    wmpc = u.load_asset('/Game/Weather/MPC_Weather') if ela.does_asset_exist('/Game/Weather/MPC_Weather') else None
    sunamt = node(foam, 'CollectionParameter', collection=wmpc, parameter_name='SunAmount') if wmpc else node(foam, 'Constant', r=1.0)
    emb = node(foam, 'Multiply')
    emb.set_editor_property('const_b', 1.6)
    wire(sunamt, emb, 'A')
    emf = node(foam, 'Constant', r=0.35)
    eml = node(foam, 'Add')
    wire(emf, eml, 'A')
    wire(emb, eml, 'B')
    emc = node(foam, 'Constant3Vector', constant=u.LinearColor(1.0, 1.0, 1.0))
    em = node(foam, 'Multiply')
    wire(emc, em, 'A')
    wire(eml, em, 'B')
    output(em, 'EMISSIVE_COLOR')
    lib.recompile_material(foam)
    ela.save_asset('/Game/Shiomori/Materials/M_Foam')
    return foam

mats['Foam'] = foam_material()

# Cloud canopy: translucent white with soft, puffy noise edges — the open,
# art-object roof over each station. Mirrors the proven foam material graph.
cloud = u.load_asset('/Game/Shiomori/Materials/M_Cloud') if ela.does_asset_exist('/Game/Shiomori/Materials/M_Cloud') else assets.create_asset(
    'M_Cloud', '/Game/Shiomori/Materials', u.Material, u.MaterialFactoryNew())
cloud.set_editor_property('blend_mode', u.BlendMode.BLEND_TRANSLUCENT)
cloud.set_editor_property('two_sided', True)
lib.delete_all_material_expressions(cloud)
output(node(cloud, 'Constant3Vector', constant=u.LinearColor(0.96, 0.97, 0.97)), 'BASE_COLOR')
output(node(cloud, 'Constant', r=0.6), 'ROUGHNESS')
wp = node(cloud, 'WorldPosition')
sc = node(cloud, 'Multiply')
sc.set_editor_property('const_b', 0.004)
wire(wp, sc, 'A')
nz = node(cloud, 'Noise', levels=4, output_min=0.2, output_max=1.0)
wire(sc, nz, '')
op = node(cloud, 'Multiply')
op.set_editor_property('const_b', 0.85)
wire(nz, op, 'A')
output(op, 'OPACITY')
lib.recompile_material(cloud)
ela.save_asset('/Game/Shiomori/Materials/M_Cloud')
mats['Cloud'] = cloud

# Milky cloud-glass canopy: a smooth, frosted glass roof. Two facts drive the
# tuning, both verified against UE5.8's DistortionRendering.cpp / DistortionCommon.ush:
#   1. A REAL refraction offset is REQUIRED — DistortionCommon.ush computes
#      ViewportUVDistortion = ViewNormal.xy * (IOR - 1.0), then clips any pixel
#      whose offset is sub-pixel. An IOR of exactly 1.0 therefore produces a
#      ZERO offset and the pane is never written to the distortion buffer — no
#      refraction, no blur. The IOR below is pinned to a real glass value (1.33)
#      so the offset registers; the smooth, low-amplitude normal keeps that
#      offset gentle (frosted smear, not a lens warp).
#   2. Roughness-driven background BLUR ("rough refraction") is a Substrate-only
#      feature in 5.8 (GetSubstrateEnabledUseRoughRefraction() == Substrate on &&
#      r.Refraction.Blur > 0). Without it the high roughness only softens the
#      specular. See .setup/regen-shiomori.ps1 + DefaultEngine.ini.
# Surface forward-shading (TLM_SurfacePerPixelLighting) is what lets the pane
# actually light per-pixel (Fresnel sheen) AND cast a soft opacity-weighted
# translucent shadow via the sun's cast_translucent_shadows flag.
glass = u.load_asset('/Game/Shiomori/Materials/M_Glass') if ela.does_asset_exist('/Game/Shiomori/Materials/M_Glass') else assets.create_asset(
    'M_Glass', '/Game/Shiomori/Materials', u.Material, u.MaterialFactoryNew())
glass.set_editor_property('blend_mode', u.BlendMode.BLEND_TRANSLUCENT)
glass.set_editor_property('two_sided', True)
try:
    glass.set_editor_property('translucency_pass', u.MaterialTranslucencyPass.MTP_BEFORE_DOF)
except Exception:
    pass
try:
    glass.set_editor_property('refraction_method', u.RefractionMode.RM_INDEX_OF_REFRACTION)
except Exception:
    pass
# Surface forward-shading: per-pixel lighting (so the Fresnel/specular actually
# shows) AND the only translucency lighting mode that casts a translucent shadow.
# The default TLM_VolumetricNonDirectional is lit from a volume and casts nothing.
try:
    glass.set_editor_property('translucency_lighting_mode', u.TranslucencyLightingMode.TLM_SURFACE_PER_PIXEL_LIGHTING)
except Exception:
    pass
# Cast a soft, opacity-weighted translucent shadow (via the sun's
# cast_translucent_shadows flag) rather than a hard masked one.
for prop in ('b_cast_dynamic_shadow_as_masked', 'cast_dynamic_shadow_as_masked'):
    try:
        glass.set_editor_property(prop, False)
        break
    except Exception:
        pass
lib.delete_all_material_expressions(glass)
wp = node(glass, 'WorldPosition')
n = custom(glass, '''struct GlassNoise { float vnoise(float2 p){
    float2 i = floor(p);
    float2 f = frac(p);
    float2 u = f * f * (3.0 - 2.0 * f);
    float a = frac(sin(dot(i,                float2(127.1, 311.7))) * 43758.5453);
    float b = frac(sin(dot(i + float2(1, 0), float2(127.1, 311.7))) * 43758.5453);
    float c = frac(sin(dot(i + float2(0, 1), float2(127.1, 311.7))) * 43758.5453);
    float d = frac(sin(dot(i + float2(1, 1), float2(127.1, 311.7))) * 43758.5453);
    return lerp(lerp(a, b, u.x), lerp(c, d, u.x), u.y);
}
}; GlassNoise noise;
float n = noise.vnoise(P.xy * 0.05) * 0.50
        + noise.vnoise(P.xy * 0.15) * 0.30
        + noise.vnoise(P.xy * 0.40) * 0.20;
float g = (n - 0.5) * 0.10;
return normalize(float3(-g, 0.0, 1.0));''', {'P': wp}, 3)
output(n, 'NORMAL')
output(node(glass, 'Constant3Vector', constant=u.LinearColor(0.94, 0.95, 0.96)), 'BASE_COLOR')
# Real glass IOR: a value above 1.0 is what makes the refraction offset non-zero
# (DistortionCommon.ush uses ViewNormal.xy * (IOR - 1.0)). Pinned at 1.0 the
# pane was clipped out of the distortion buffer entirely. 1.33 + the gentle
# normal above reads as frosted blur, not a sharp lens warp.
output(node(glass, 'Constant', r=1.33), 'REFRACTION')
# Frosted/milky body (not clear, not a ghost): translucent but visibly dense,
# so the pane reads as smooth frosted glass rather than clear sheet glass.
output(node(glass, 'Constant', r=0.70), 'OPACITY')
# High roughness = the actual "glass blur": it widens the gaussian kernel that
# smears the background behind the pane. Smooth (uniform), not wavy.
output(node(glass, 'Constant', r=0.90), 'ROUGHNESS')
# Fresnel edge sheen -> specular: matte on-axis, mirror-like at grazing angles.
fres = node(glass, 'Fresnel')
fres.set_editor_property('exponent', 3.0)
fres.set_editor_property('base_reflect_fraction', 0.04)
spec_base = node(glass, 'Constant', r=0.2)
spec_boost = node(glass, 'Multiply')
spec_boost.set_editor_property('const_b', 0.8)
wire(fres, spec_boost, 'A')
spec = node(glass, 'Add')
wire(spec_base, spec, 'A')
wire(spec_boost, spec, 'B')
output(spec, 'SPECULAR')
for prop, val in (('translucency_shadow_density_scale', 0.45), ('translucency_self_shadow_density_scale', 0.3)):
    try:
        glass.set_editor_property(prop, val)
    except Exception:
        pass
material_usage_flags(glass)
lib.recompile_material(glass)
ela.save_asset('/Game/Shiomori/Materials/M_Glass')
mats['Glass'] = glass

# Distant mountains: hazy blue-grey rock, two-sided so the folded ridge mesh
# renders its far slopes without a winding fight. Flat color + high roughness
# reads as an atmospheric silhouette through the height fog.
mountain = u.load_asset('/Game/Shiomori/Materials/M_Mountain') if ela.does_asset_exist('/Game/Shiomori/Materials/M_Mountain') else assets.create_asset(
    'M_Mountain', '/Game/Shiomori/Materials', u.Material, u.MaterialFactoryNew())
mountain.set_editor_property('two_sided', True)
lib.delete_all_material_expressions(mountain)
output(node(mountain, 'Constant3Vector', constant=u.LinearColor(0.30, 0.34, 0.40)), 'BASE_COLOR')
output(node(mountain, 'Constant', r=0.9), 'ROUGHNESS')
lib.recompile_material(mountain)
ela.save_asset('/Game/Shiomori/Materials/M_Mountain')
mats['Mountain'] = mountain

# --------------------------------------------------------------------------- #
# World / meshes.                                                             #
# --------------------------------------------------------------------------- #
world = u.EditorLoadingAndSavingUtils.new_blank_map(False)
world.get_world_settings().set_editor_property('force_no_precomputed_lighting', True)
# A fresh -nullrhi commandlet can start with a cold asset registry: the CC0
# /Game/Nature meshes exist on disk but are not yet indexed, so load_asset
# returns None ("could not be found in the Asset Registry") and foliage()
# crashes. Scan the project asset paths synchronously before the first load.
u.AssetRegistryHelpers.get_asset_registry().scan_paths_synchronous(['/Game/Nature'])
def _load_mesh(path):
    return ela.load_asset(path) or u.load_asset(path)

def _pick_mesh(pool, rng):
    return rng.choice(pool) if pool else None

meshes = {n: _load_mesh('/Engine/BasicShapes/' + n) for n in ('Cube', 'Sphere', 'Cylinder', 'Cone', 'Plane')}
meshes.update({'Rock' + str(i): _load_mesh('/Game/Nature/SM_Rock' + str(i)) for i in range(4)})
foliage_meshes = {
    'Grass': [m for m in (_load_mesh('/Game/Nature/SM_Grass%d' % i) for i in range(3)) if m],
    'Fir': [m for m in (_load_mesh('/Game/Nature/SM_Fir%d' % i) for i in range(3)) if m],
    'Rock': [m for m in (_load_mesh('/Game/Nature/SM_Rock%d' % i) for i in range(4)) if m],
    'Tree': [m for m in (_load_mesh('/Game/Nature/SM_Tree%d' % i) for i in range(2)) if m],
    'Leaf': [m for m in (_load_mesh('/Game/Nature/SM_Leaf%d' % i) for i in range(2)) if m],
    'Fern': [m for m in (_load_mesh('/Game/Nature/SM_Fern%d' % i) for i in range(1)) if m],
}
count = 0


# --------------------------------------------------------------------------- #
# Procedural mesh helpers: a subdivided ocean plane for real vertex-displaced  #
# swells, and smooth shoreline ribbons that replace the old rectangular strips. #
# --------------------------------------------------------------------------- #
def build_mesh(name, verts, tris, uvs=None):
    """Create/rebuild /Game/Shiomori/Meshes/SM_<name> from a triangle soup.

    verts are (x, y, z) world-centimetre triples; tris are (i0, i1, i2) index
    triples wound counter-clockwise (+Z normal, faces up); uvs is an optional
    parallel list of (u, v) pairs for UV0. World-space materials ignore UVs, so
    the channel is optional, but it keeps the mesh build well-formed.

    UE5's front-face convention is clockwise (left-handed Z-up); the grid
    generators emit counter-clockwise windings, so we reverse each triangle
    here to make the normals face +Z (up). Without this, one-sided opaque
    materials (sand, seabed) are back-face culled and render as invisible.
    """
    path = '/Game/Shiomori/Meshes/SM_' + name
    if ela.does_asset_exist(path):
        sm = u.load_asset(path)
    else:
        ela.make_directory('/Game/Shiomori/Meshes')
        sm = assets.create_asset('SM_' + name, '/Game/Shiomori/Meshes', u.StaticMesh, None)
    md = sm.create_static_mesh_description()
    md.reserve_new_vertices(len(verts))
    md.reserve_new_vertex_instances(len(verts))
    md.reserve_new_polygons(len(tris))
    pg = md.create_polygon_group()
    md.set_polygon_group_material_slot_name(pg, 'Surface')
    sm.set_editor_property('static_materials', [u.StaticMaterial(material_slot_name='Surface')])
    vids = []
    for (x, y, z) in verts:
        v = md.create_vertex()
        md.set_vertex_position(v, u.Vector(x, y, z))
        vids.append(v)
    insts = []
    for v in vids:
        insts.append(md.create_vertex_instance(v))
    if uvs is not None:
        for k, inst in enumerate(insts):
            md.set_vertex_instance_uv(inst, u.Vector2D(uvs[k][0], uvs[k][1]), 0)
    for (a, b, c) in tris:
        md.create_triangle(pg, [insts[a], insts[c], insts[b]])
    # Keep the CPU copy of the render mesh (bAllowCPUAccess), otherwise the
    # commandlet build drops the triMesh and the mesh has no complex collision.
    try:
        sm.set_editor_property('allow_cpu_access', True)
    except Exception:
        pass
    sm.build_from_static_mesh_descriptions([md], False, False)
    assert ela.save_asset(path), 'Failed to save ' + path
    return sm


def place_mesh(label, p, mesh, mat, rot=(0, 0, 0), collision=False):
    """Spawn a pre-built (world-sized) mesh actor; no scaling applied."""
    global count
    # UE5 Python's Rotator positional args are (roll, pitch, yaw); our rot tuples
    # are (pitch, yaw, roll). Named args keep the mapping unambiguous.
    a = u.EditorLevelLibrary.spawn_actor_from_class(u.StaticMeshActor, u.Vector(*p),
                                                    u.Rotator(pitch=rot[0], yaw=rot[1], roll=rot[2]))
    a.set_actor_label(label)
    a.set_editor_property('tags', [label])
    c = a.static_mesh_component
    c.set_static_mesh(mesh)
    c.set_material(0, mat)
    c.set_collision_profile_name('BlockAll' if collision else 'NoCollision')
    count += 1
    return a


def collision_box(label, cx, cy, top_z, sx, sy, thick=600.0, rot=None):
    """Invisible BlockAll box whose top face sits at top_z. The commandlet build
    drops complex (triMesh) collision for procedural meshes, so the smooth beach
    gets a stepped ramp of these primitive boxes (proven to collide). `rot` is a
    (pitch, yaw, roll) tuple that slope-aligns the box to the local beach
    gradient so the flat top face hugs the dune ramp instead of staircasing it."""
    global count
    a = u.EditorLevelLibrary.spawn_actor_from_class(
        u.StaticMeshActor, u.Vector(cx, cy, top_z - thick / 2.0),
        u.Rotator(pitch=rot[0], yaw=rot[1], roll=rot[2]) if rot else u.Rotator())
    a.set_actor_label(label)
    a.set_editor_property('tags', ['BeachCollision'])
    c = a.static_mesh_component
    c.set_static_mesh(meshes['Cube'])
    c.set_collision_profile_name('BlockAll')
    c.set_visibility(False)
    c.set_cast_shadow(False)
    b = meshes['Cube'].get_bounds().box_extent
    a.set_actor_scale3d(u.Vector(sx / (2.0 * b.x), sy / (2.0 * b.y), thick / (2.0 * b.z)))
    count += 1
    return a


def waterline(x):
    # Rugged shoreline: layered sine octaves carve gentle headlands and coves
    # instead of a ruler-straight shore. Kept in sync with GroundHeight.cpp.
    return (10000 + 520 * math.sin(x * 0.00030 + 1.7) + 300 * math.sin(x * 0.00105 + 4.2)
            + 160 * math.sin(x * 0.0024 + 0.6) + 85 * math.sin(x * 0.0056 + 2.3)
            + 45 * math.sin(x * 0.013 + 5.1))


def make_ocean_grid():
    # The sea plane now hugs the rugged waterline on its shoreward edge and only
    # steps seaward from there. The old grid reached far inland (y down to
    # -145000) and read as "water everywhere above the sand".
    xs = [-200000, -100000, -60000] + list(range(-50000, 50001, 250)) + [60000, 100000, 200000]
    near = [waterline(x) - 60.0 for x in xs]
    off = [11500] + list(range(12000, 45001, 200)) + [55000, 75000, 120000, 255000]
    rows = [[(x, near[i], -50.0) for i, x in enumerate(xs)]]
    rows += [[(x, y, -50.0) for x in xs] for y in off]
    verts = [v for row in rows for v in row]
    uvs = [(x / 150.0, y / 150.0) for (x, y, _) in verts]
    tris = []
    stride = len(xs)
    for j in range(len(rows) - 1):
        for i in range(stride - 1):
            a = j * stride + i
            tris.extend([(a, a + 1, a + stride + 1), (a, a + stride + 1, a + stride)])
    return verts, tris, uvs


def beach_height(x, y):
    # Keep in sync with GroundHeight in Born2FlapGameMode.cpp.
    d = y - waterline(x)
    # Natural, X-only dune crests (non-negative berms) that fade to zero at the
    # waterline. X-only keeps the offshore drop monotonic in Y for the coast test.
    dune = max(20.0, 40.0 + 50 * math.sin(x * 0.00029 + 1.2) + 30 * math.sin(x * 0.00091 + 4.1)
               + 15 * math.sin(x * 0.0023 + 0.7) + 8 * math.sin(x * 0.0047 + 2.9))
    if d <= -2500:
        return dune
    if d < 0:
        return dune * (-d / 2500.0) - 50.0 * ((d + 2500.0) / 2500.0) ** 2
    return max(-300.0, -50.0 - 0.04 * d)


def sand_ripple(x, y):
    # Parallel ripple marks on the permanently submerged foreshore. The swash
    # zone (where waves land) stays flat; seaward of it the wave-worked sand
    # carries gentle parallel ridges that fade out toward the deeper bay floor.
    # Visual only — beach_height() stays smooth for collision and the coast test.
    d = y - waterline(x)
    if d < 900.0:
        return 0.0
    grow = min(1.0, (d - 900.0) / 500.0)
    fade = 1.0 - min(1.0, max(0.0, d - 2000.0) / 500.0)
    env = grow * fade
    # Crests run parallel to shore: cross-shore wavelength ~2.5 m with a slow
    # along-shore phase drift so the ridges meander like real wave ripples.
    return env * 15.0 * math.sin(d * 0.025 + x * 0.00035 + 0.4)


def beach_visual_height(x, y):
    # Cosmetic only: ramp the dry sand's inland edge down to the first tidewalk
    # tread top (Z=50) and butt it against that tread's seaward face (y=-1200) so
    # the sand connects to the stairs with no gap and no floating cut-off edge.
    # beach_height() remains the collision and ground source of truth.
    z = beach_height(x, y)
    blend = 600.0
    d_inland = y + 1200.0
    if d_inland < blend:
        t = max(0.0, d_inland) / blend
        z = 50.0 + (z - 50.0) * t
    return z + sand_ripple(x, y)


def _smoothstep(a, b, x):
    t = max(0.0, min(1.0, (x - a) / (b - a)))
    return t * t * (3.0 - 2.0 * t)


def _west_ridge(x, y):
    # Low "clifflet" ridge on the west headland — mirror of Born2FlapBay::WestRidge
    # in Born2FlapBayTerrain.cpp (up to ~3 m crests, X in [-61500,-45200]). Kept
    # in sync so any future build-time foliage on that land tongue roots on the
    # same ground the runtime terrain raises; the campus (X~-71500) is east-west
    # clear of it, so campus foliage is unaffected.
    if x > -45200.0 or x < -61500.0:
        return 0.0
    mx = _smoothstep(-60500.0, -57500.0, x) * (1.0 - _smoothstep(-47500.0, -45200.0, x))
    my = _smoothstep(3000.0, 4200.0, y) * (1.0 - _smoothstep(15800.0, 17600.0, y))
    if mx <= 0.0 or my <= 0.0:
        return 0.0
    crest = math.sin(x * 0.00033 + 1.4) + 0.55 * math.sin(x * 0.00085 + 4.3)
    cross = math.exp(-((y - 9200.0) / 2600.0) ** 2)
    amp = 0.5 + 0.5 * max(0.0, crest)
    return 300.0 * mx * my * cross * amp


def headland_height(x, y):
    # Runtime enclosing headlands (Born2FlapBayTerrain.cpp Height). The baked
    # beach mesh stops at |x|=45000; beyond it the C++ actor raises these low
    # land tongues. Keep in sync so build-time foliage roots on the runtime
    # ground. (Only the Y>=-3000 coastal branch is needed here.)
    shore = 10000 + 520 * math.sin(x * 0.00030 + 1.7) + 300 * math.sin(x * 0.00105 + 4.2) \
        + 160 * math.sin(x * 0.0024 + 0.6) + 85 * math.sin(x * 0.0056 + 2.3) \
        + 45 * math.sin(x * 0.013 + 5.1)
    dune = max(20.0, 40.0 + 50 * math.sin(x * 0.00029 + 1.2) + 30 * math.sin(x * 0.00091 + 4.1)
               + 15 * math.sin(x * 0.0023 + 0.7) + 8 * math.sin(x * 0.0047 + 2.9))
    d = y - shore
    if d <= -2500:
        base = dune
    elif d < 0:
        base = dune * (-d / 2500.0) - 50.0 * ((d + 2500.0) / 2500.0) ** 2
    else:
        base = max(-1750.0, -50.0 - 0.04 * d)
    if y < -1200:
        base = max(0.0, min(300.0, math.ceil((-y - 1200.0) / 100.0) * 50.0))
    inner = (54000.0 if x < 0 else 50750.0) - 3500.0 * math.exp(-((y - 26000.0) / 14000.0) ** 2)
    rise = _smoothstep(inner - 5000.0, inner + 14000.0, abs(x))
    tip = 1.0 - _smoothstep(40000.0, 68000.0, y)
    inland = _smoothstep(-3000.0, 5000.0, y)
    hill_amp = 700.0 if x < 0 else 900.0
    headland_top = -50.0 + hill_amp + 220.0 * math.sin(x * 0.000065 + y * 0.00011)
    hill = base + (headland_top - base) * (rise * tip)
    return max(base - 6.0, (base - 6.0) + (hill - (base - 6.0)) * inland) + _west_ridge(x, y)


def make_beach():
    xs = list(range(-45000, 45001, 250))
    # Sand hugs the mainland shore and stops ~25 m offshore (d=2500). The old
    # grid ran 400 m out to sea (d=40000, Y≈50000) and its floor dropped to
    # Z=-1750, so a bright sand bed read as a slab deep under the island. The
    # volcanic island ellipsoid's nearest point is Y=12500 (at X=-37000); cap the
    # sand there so headlands (where waterline(x)+2500 reaches ~13600) never push
    # bright sand under the island's submerged slope.
    #
    # The inland edge is a FIXED y=-1200 — the seaward face of the first tidewalk
    # tread — morphing into the waterline-relative foreshore. Butting the sand flush
    # against that tread face makes the two overlap with no gap (the dunes were
    # previously cut off in mid-air just short of the stairs).
    rows = []
    INLAND = 20
    for k in range(INLAND + 1):
        t = k / INLAND
        row = []
        for x in xs:
            y = -1200.0 + (waterline(x) - 1200.0) * t
            row.append((x, y, beach_visual_height(x, y)))
        rows.append(row)
    for d in range(-2400, 2501, 100):
        row = []
        for x in xs:
            y = min(waterline(x) + d, 12500.0)
            row.append((x, y, beach_visual_height(x, y)))
        rows.append(row)
    verts, uvs, tris = [], [], []
    for row in rows:
        for (x, y, z) in row:
            verts.append((x, y, z))
            uvs.append((x / 150.0, y / 150.0))
    stride = len(xs)
    for j in range(len(rows) - 1):
        for i in range(stride - 1):
            a = j * stride + i
            tris.extend([(a, a + 1, a + stride + 1), (a, a + stride + 1, a + stride)])
    return verts, tris, uvs


def seabed_z(x, y):
    # Shallow bay floor matching GroundHeight's offshore branch in Born2FlapGameMode.cpp:
    # within the 900 m beach (|x|<=45000) it is the -50 - 0.04*D foreshore slope
    # clamped at -300 (a ~2.5 m lagoon); beyond it the open sea sits at the same floor.
    if abs(x) > 45000:
        return -300.0
    return max(-300.0, -50.0 - 0.04 * (y - waterline(x)))


def make_seabed():
    # The bay floor slopes down from the wet sand's seaward edge (d=2500, Z=-150)
    # to the shallow analytic GroundHeight floor (Z=-300) at d=6250, then runs flat
    # to the far sea. The first row hugs the sand's capped edge so sand and seabed
    # share one seamless boundary (no gap, no z-fight).
    xs = [-200000, -100000, -60000] + list(range(-45000, 45001, 250)) + [60000, 100000, 200000]
    near = [min(waterline(x) + 2500.0, 12500.0) for x in xs]
    off = list(range(13000, 53001, 500)) + [55000, 75000, 120000, 255000]
    rows = [[(x, near[i], seabed_z(x, near[i])) for i, x in enumerate(xs)]]
    rows += [[(x, y, seabed_z(x, y)) for x in xs] for y in off]
    verts = [v for row in rows for v in row]
    uvs = [(x / 150.0, y / 150.0) for (x, y, _) in verts]
    tris = []
    stride = len(xs)
    for j in range(len(rows) - 1):
        for i in range(stride - 1):
            a = j * stride + i
            tris.extend([(a, a + 1, a + stride + 1), (a, a + stride + 1, a + stride)])
    return verts, tris, uvs


def make_ridge(name, a, b, peak, base_z, width, seed):
    # A distant mountain range: a smooth, rolling skyline (summed low-frequency
    # sines, not jagged spikes) extruded with a rounded flank cross-section, so it
    # reads as natural weathered peaks instead of freshly-dumped rubble. The
    # two-sided M_Mountain material renders both faces, so winding is irrelevant.
    rng = random.Random(seed)
    ax, ay = a
    bx, by = b
    length = math.hypot(bx - ax, by - ay)
    ux, uy = (bx - ax) / length, (by - ay) / length
    px, py = -uy, ux
    n = 160
    crest = []
    for i in range(n + 1):
        s = i / n
        env = 0.5 + 0.5 * math.sin(s * math.pi)          # 0 at ends, 1 mid-span
        h = 0.55 + 0.45 * math.sin(s * 2.0 * math.pi + seed)
        h += 0.30 * math.sin(s * 4.5 * math.pi + seed * 0.9) * env
        h += 0.15 * math.sin(s * 9.0 * math.pi + seed * 1.7) * env
        h *= 0.35 + 0.65 * env                            # gentle end taper
        crest.append(peak * max(0.06, h))
    # Rounded flank profile: concave near the summit, easing to the foot.
    m = 8
    prof = [(1.0 - (j / m) ** 1.45) for j in range(m + 1)]
    rows = []
    for j in range(m, -1, -1):      # front base -> crest
        off = width * (j / m)
        zf = prof[j]
        rows.append([(ax + (bx - ax) * i / n + px * off,
                      ay + (by - ay) * i / n + py * off,
                      base_z + crest[i] * zf) for i in range(n + 1)])
    for j in range(1, m + 1):       # crest -> back base
        off = -width * (j / m)
        zf = prof[j]
        rows.append([(ax + (bx - ax) * i / n + px * off,
                      ay + (by - ay) * i / n + py * off,
                      base_z + crest[i] * zf) for i in range(n + 1)])
    verts = [v for row in rows for v in row]
    stride = n + 1
    tris = []
    for j in range(len(rows) - 1):
        for i in range(n):
            a0 = j * stride + i
            tris.append((a0, a0 + 1, (j + 1) * stride + i + 1))
            tris.append((a0, (j + 1) * stride + i + 1, (j + 1) * stride + i))
    return build_mesh(name, verts, tris, [(v[0] / 600.0, v[1] / 600.0) for v in verts])


def make_furrow(name, length, width, height, seed):
    # A long low raised furrow (sweet-potato ridge) along X: a half-ellipse
    # cross-section with rounded, tapered ends, so rows of these read as
    # cultivated field rather than geometric blobs or ornamental houseplants.
    rng = random.Random(seed)
    nx = 120
    ny = 8
    rows = []
    for j in range(ny + 1):
        t = j / ny
        yy = -width / 2.0 + width * t
        zf = math.sqrt(max(0.0, 1.0 - (2 * t - 1) ** 2))
        row = []
        for i in range(nx + 1):
            s = i / nx
            x = -length / 2.0 + length * s
            taper = min(1.0, 5.0 * s, 5.0 * (1.0 - s))
            wtaper = 0.55 + 0.45 * taper
            row.append((x, yy * wtaper, height * zf * taper))
        rows.append(row)
    verts = [v for row in rows for v in row]
    stride = nx + 1
    tris = []
    for j in range(len(rows) - 1):
        for i in range(nx):
            a = j * stride + i
            tris.append((a, a + 1, a + stride + 1))
            tris.append((a, a + stride + 1, a + stride))
    return build_mesh(name, verts, tris, None)


def _heart_outline(n=48, length=50.0, width=42.0):
    """CCW heart-shaped leaf outline: pointed tip at -Y, cleft notch at +Y.

    The classic heart trace (x=16 sin^3 t, y=13 cos t - 5 cos 2t - 2 cos 3t -
    cos 4t) runs clockwise, so it is reversed here to match the counter-clockwise
    winding the other generators emit (build_mesh flips it to +Z normals).  The
    leaf spans `length` cm tip-to-notch and `width` cm across the lobes.
    """
    pts = []
    for i in range(n):
        t = 2.0 * math.pi * i / n
        x = 16.0 * math.sin(t) ** 3
        y = 13.0 * math.cos(t) - 5.0 * math.cos(2 * t) - 2.0 * math.cos(3 * t) - math.cos(4 * t)
        pts.append((x, y))
    pts = pts[::-1]
    ymin = min(p[1] for p in pts)
    yspan = max(p[1] for p in pts) - ymin
    return [(x * width / 32.0, (y - ymin) * length / yspan - length / 2.0) for (x, y) in pts]


def make_sweet_potato_plant(name, seed):
    """A low sprawling sweet-potato (satsumaimo) plant: a ring of cupped
    heart-shaped leaves radiating from a central crown, baked into one mesh so a
    whole field is many cheap instances rather than thousands of tiny leaves."""
    rng = random.Random(seed)
    verts = []
    tris = []
    leaves = 10
    for li in range(leaves):
        a = 2.0 * math.pi * li / leaves + rng.uniform(-0.16, 0.16)
        rad = rng.uniform(52.0, 96.0)
        length = rng.uniform(40.0, 58.0)
        width = rng.uniform(32.0, 48.0)
        lift = rng.uniform(8.0, 18.0)
        roll = math.radians(rng.uniform(-14.0, 14.0))
        yaw = a + math.pi / 2.0
        cy, sy = math.cos(yaw), math.sin(yaw)
        cr, sr = math.cos(roll), math.sin(roll)
        ox, oy = rad * math.cos(a), rad * math.sin(a)
        outline = _heart_outline(length=length, width=width)
        n_pts = len(outline)
        base = len(verts)
        for (x, y) in outline:
            z = lift * (0.5 - y / length)
            xr = x * cr - z * sr
            zr = x * sr + z * cr
            verts.append((ox + xr * cy - y * sy, oy + xr * sy + y * cy, zr))
        seg = verts[base:base + n_pts]
        cx = sum(v[0] for v in seg) / n_pts
        cyc = sum(v[1] for v in seg) / n_pts
        cz = sum(v[2] for v in seg) / n_pts
        ci = len(verts)
        verts.append((cx, cyc, cz))
        for i in range(n_pts):
            tris.append((ci, base + i, base + (i + 1) % n_pts))
    return build_mesh(name, verts, tris, None)


ocean_mesh = build_mesh('OceanGrid', *make_ocean_grid())
beach_mesh = build_mesh('ContinuousBeach', *make_beach())
seabed_mesh = build_mesh('Seabed', *make_seabed())
mountains_behind = make_ridge('MountainsBehind', (-85000, -62000), (85000, -62000), 11000, -300, 26000, 991011)
mountains_east = make_ridge('MountainsEast', (62000, -50000), (74000, 30000), 8500, -300, 14000, 991012)
mountains_west = make_ridge('MountainsWest', (-62000, -50000), (-74000, 30000), 8500, -300, 14000, 991013)
sweet_potato_plant = make_sweet_potato_plant('SweetPotatoPlant', 414141)
sweet_potato_plant.set_material(0, mats['Crop'])
ela.save_asset('/Game/Shiomori/Meshes/SM_SweetPotatoPlant')
sp_ridge = make_furrow('SweetPotatoRidge', 84000.0, 240.0, 42.0, 11)
beach_mesh.get_editor_property('body_setup').set_editor_property('collision_trace_flag', u.CollisionTraceFlag.CTF_USE_COMPLEX_AS_SIMPLE)
ela.save_loaded_asset(beach_mesh)


def part(label, p, size, mat='Concrete', shape='Cube', rot=(0, 0, 0), collision=True):
    global count
    a = u.EditorLevelLibrary.spawn_actor_from_class(u.StaticMeshActor, u.Vector(*p),
                                                    u.Rotator(pitch=rot[0], yaw=rot[1], roll=rot[2]))
    a.set_actor_label(label)
    a.set_editor_property('tags', [label])
    c = a.static_mesh_component
    c.set_static_mesh(meshes[shape])
    c.set_material(0, mats[mat])
    c.set_collision_profile_name('BlockAll' if collision else 'NoCollision')
    bounds = meshes[shape].get_bounds().box_extent
    a.set_actor_scale3d(u.Vector(size[0] / (2 * bounds.x), size[1] / (2 * bounds.y),
                                 size[2] / (2 * bounds.z) if bounds.z > .001 else 1))
    count += 1
    if shape.startswith('Rock'):
        origin, extent = a.get_actor_bounds(False)
        location = a.get_actor_location()
        a.set_actor_location(u.Vector(location.x + p[0] - origin.x, location.y + p[1] - origin.y,
                                      location.z + p[2] - origin.z), False, False)
    scale = a.get_actor_scale3d()
    assert max(abs(scale.x), abs(scale.y), abs(scale.z)) < 10000, 'Invalid mesh scale: ' + label
    return a


def invisible_block(label, p, size):
    # A pure collision volume: BlockAll so the ornithopter body (PhysicsActor)
    # and the wing leading-edge sweeps (ECC_WorldStatic) both stop against it,
    # but with no visible mesh. The volleyball net uses one so it blocks the
    # upper band while the space under it stays clear for gliding through.
    global count
    a = u.EditorLevelLibrary.spawn_actor_from_class(u.StaticMeshActor, u.Vector(*p),
                                                    u.Rotator(pitch=0, yaw=0, roll=0))
    a.set_actor_label(label)
    a.set_editor_property('tags', [label])
    c = a.static_mesh_component
    c.set_static_mesh(meshes['Cube'])
    c.set_collision_profile_name('BlockAll')
    c.set_visibility(False)
    a.set_actor_hidden_in_game(True)
    bounds = meshes['Cube'].get_bounds().box_extent
    a.set_actor_scale3d(u.Vector(size[0] / (2 * bounds.x), size[1] / (2 * bounds.y),
                                 size[2] / (2 * bounds.z) if bounds.z > .001 else 1))
    count += 1
    return a


def foliage(label, p, mesh, height, rot=(0, 0, 0), ground_z=None):
    global count
    if mesh is None:
        return None
    a = u.EditorLevelLibrary.spawn_actor_from_class(u.StaticMeshActor, u.Vector(*p),
                                                    u.Rotator(pitch=rot[0], yaw=rot[1], roll=rot[2]))
    a.set_actor_label(label)
    a.set_editor_property('tags', [label])
    c = a.static_mesh_component
    c.set_static_mesh(mesh)
    c.set_collision_profile_name('NoCollision')
    b = mesh.get_bounds()
    s = height / max(2.0 * b.box_extent.z, 0.001)
    a.set_actor_scale3d(u.Vector(s, s, s))
    # Deterministic planting from the LOCAL bounds (pivot-relative) instead of
    # get_actor_bounds (stale/unscaled under -nullrhi). The imported glTF meshes
    # carry a large XY pivot offset (up to ~80 cm on grass tufts), so recentre the
    # foliage onto the planted point; on sloped dunes that offset otherwise leaves
    # grass floating ~90 cm above the terrain it was sampled for.
    z = p[2] if ground_z is None else ground_z
    yaw = math.radians(rot[1])
    ox, oy = s * b.origin.x, s * b.origin.y
    wx = ox * math.cos(yaw) - oy * math.sin(yaw)
    wy = ox * math.sin(yaw) + oy * math.cos(yaw)
    bottom = s * (b.origin.z - b.box_extent.z)
    a.set_actor_location(u.Vector(p[0] - wx, p[1] - wy, z - bottom), False, False)
    count += 1
    return a


# Coordinates: sea to +Y, promenade to -Y, 900 m beach running east-west.
place_mesh('Long beach / clear flight sand', (0, 0, 0), beach_mesh, mats['Sand'], collision=False)
# The commandlet drops complex collision for procedural meshes, so the bird would
# fall straight through the smooth beach. Lay an invisible stepped ramp of BlockAll
# boxes over the same beach_height surface so the bird lands on the dry sand.
# The dunes vary with X (13-216 m crests); a 50 m X step staircases them by up to
# ~50 cm, so the bird hovers above the sand. Denser X cells hug the dune surface.
# The columns must reach the beach mesh edge (|x|=45000): the island-beach POI
# (-44800, 9500) sits beyond the old |x|<=42500 grid, where the bird fell through
# the NoCollision sand (the avatar rides the analytic GroundHeight, the bird is a
# real physics body and needs these boxes).
# Flat 2000 cm Y cells left up to ~66 cm of dune above the cell-centre box top
# where the foreshore ramp climbs (~130 cm per cell at the POI): the bird sank
# into the visible sand. Slope-aligned tops sampled on beach_visual_height (the
# actual mesh surface, ripple included) keep the feet within a few cm everywhere.
for cx in range(-44750, 44751, 500):
    for cy in range(-200, 15801, 1000):
        gx = (beach_visual_height(cx + 250.0, cy) - beach_visual_height(cx - 250.0, cy)) / 500.0
        gy = (beach_visual_height(cx, cy + 500.0) - beach_visual_height(cx, cy - 500.0)) / 1000.0
        rot = (math.degrees(math.atan(-gx)), 0.0, math.degrees(math.atan(gy)))
        collision_box('Beach collision', cx, cy, beach_visual_height(cx, cy), 500, 1000, rot=rot)
place_mesh('Seabed', (0, 0, 0), seabed_mesh, mats['WetSand'])
# The bay surface is the translucent M_Water grid again: the native UE5 Water
# system (AWaterBodyOcean, spawned by AShiomoriWaterDirector) rendered the
# shallow bay opaque in the plugin default deep-navy — "black and not
# transparent" at the island-beach POI. The director now defaults to
# bUseNativeOcean=false, so the grid (Beer-Lambert transparency, teal deep
# colour, MPC-driven Gerstner waves) is the visible water again.
place_mesh('Open bay', (0, 0, 0), ocean_mesh, mats['Water'])
# Distant mountain ranges: a hazy blue-grey skyline far behind the hinterland
# and closing off both ends of the beach.
place_mesh('Distant mountains behind', (0, 0, 0), mountains_behind, mats['Mountain'], collision=False)
place_mesh('Distant mountains east', (0, 0, 0), mountains_east, mats['Mountain'], collision=False)
place_mesh('Distant mountains west', (0, 0, 0), mountains_west, mats['Mountain'], collision=False)
part('Raised promenade', (0, -2400, 150), (90000, 1200, 300), 'Sterile')
part('Industrial hinterland', (0, -27000, 150), (150000, 48000, 300), 'Industry')
# Six continuous, shallow stair treads run the entire beach edge.
for i in range(6):
    h = (i + 1) * 50
    part('Tidewalk stair %02d' % i, (0, -1250 - i * 100, h / 2), (90000, 100, h), 'Concrete')
part('Promenade edge', (0, -1880, 303), (90000, 24, 6), 'Concrete', collision=False)
# A gently curving service road: the promenade and buildings stay straight, but
# the road weaves like a real coastal drive (a chain of rotated asphalt slabs).
def road_y(x):
    return -4400 + 260 * math.sin(x * 0.00012 + 2.2) + 120 * math.sin(x * 0.00030 + 5.0)


road_xs = list(range(-44000, 44001, 500))
for i in range(len(road_xs) - 1):
    x0, x1 = road_xs[i], road_xs[i + 1]
    y0, y1 = road_y(x0), road_y(x1)
    dx, dy = x1 - x0, y1 - y0
    seg = math.hypot(dx, dy)
    yaw = math.degrees(math.atan2(dy, dx))
    part('Service road', ((x0 + x1) / 2.0, (y0 + y1) / 2.0, 299), (seg + 60, 1400, 18), 'Road', rot=(0, yaw, 0))
    if i % 3 == 0:
        part('Road dash', ((x0 + x1) / 2.0, (y0 + y1) / 2.0, 310), (520, 16, 2), 'Ivory', rot=(0, yaw, 0), collision=False)
# Open, cloud-like art shelters: slim white piers beneath a cluster of soft,
# translucent white puffs. One puff keeps the counted "Shelter floating roof" tag.
for j, x in enumerate(range(-40000, 41000, 10000)):
    for dx in (-360, 360):
        part('Shelter swept pier', (x + dx, -2920, 485), (24, 40, 370), 'Sterile', rot=(0, 0, -8 if dx < 0 else 8))
    puffs = [(0, 0, 62), (-290, -130, 44), (290, -130, 44), (-170, 130, 36),
             (170, 130, 36), (0, -210, 30), (0, 210, 28)]
    for i, (dx, dy, r) in enumerate(puffs):
        # Hammered-glass canopy: restore the ORIGINAL soft puff ellipsoid (same
        # shape and thickness as before) carrying the glass material, plus a
        # hidden BlockAll cube pad for landing. The basic Sphere's simple
        # collision does not survive the non-uniform puff scale in the commandlet,
        # so the cube (proven to collide) sits invisibly inside the puff. The
        # central puff keeps the counted "Shelter floating roof" tag.
        part('Shelter floating roof' if i == 0 else 'Shelter glass panel',
             (x + dx, -2750 + dy, 690), (r * 6, r * 4.4, r * 1.2), 'Glass', 'Sphere',
             collision=False)
        pad = u.EditorLevelLibrary.spawn_actor_from_class(
            u.StaticMeshActor, u.Vector(x + dx, -2750 + dy, 690), u.Rotator())
        pad.set_actor_label('Shelter landing pad')
        pad.set_actor_hidden_in_game(True)
        pc = pad.static_mesh_component
        pc.set_static_mesh(meshes['Cube'])
        pc.set_collision_profile_name('BlockAll')
        pb = meshes['Cube'].get_bounds().box_extent
        pad.set_actor_scale3d(u.Vector((r * 6) / (2 * pb.x), (r * 4.4) / (2 * pb.y),
                                       (r * 1.2) / (2 * pb.z)))
        count += 1
    part('Picnic table', (x, -2740, 385), (320, 100, 12), 'Wood')
    for dx in (-115, 115):
        part('Table trestle', (x + dx, -2740, 346), (18, 85, 80), 'Sterile')
    for dy in (-115, 115):
        part('Picnic bench', (x, -2740 + dy, 352), (360, 36, 12), 'Wood')
        for dx in (-135, 135):
            part('Bench leg', (x + dx, -2740 + dy, 326), (14, 28, 45), 'Sterile')
    part('Wayfinding kiosk', (x + 480, -2900, 420), (55, 45, 240), 'Sterile')
    part('Kiosk face', (x + 480, -2875, 444), (44, 4, 135), 'Cloud', collision=False)
# Modular apartment blocks replace the sterile warehouses behind the promenade.
# The BlenderKit block's parts are welded into one mesh (its columns and facade
# run the full height), so each plot is composed from 1-2 whole blocks at varied
# scale, rotation and facade tint instead of de-welding it — a lived-in mid-rise
# neighbourhood of distinctly coloured buildings rather than one repeated 18 m
# stamp. The campus (repurposed hotel + hangar) band stays clear.
_apartment_mesh = u.load_asset('/Game/Shiomori/Meshes/SM_ApartmentBlock')
if _apartment_mesh:
    _apt_b = _apartment_mesh.get_bounds()
    _apt_base = _apt_b.origin.z - _apt_b.box_extent.z   # local z of lowest point
    _apt_foot = 2.0 * max(_apt_b.box_extent.x, _apt_b.box_extent.y)

    # Facade tints — flat PBR wall colours so each plot reads as a distinct
    # building (and the street regains the colour it was missing).
    _tint_specs = [
        ('Cream', (0.88, 0.82, 0.68)),
        ('Terra', (0.72, 0.45, 0.34)),
        ('Sage',  (0.62, 0.70, 0.58)),
        ('Slate', (0.55, 0.60, 0.68)),
        ('Sand',  (0.76, 0.70, 0.58)),
        ('Brick', (0.62, 0.36, 0.28)),
    ]
    _tints = [pbr_material('Apt_' + n, color=c, rough=0.6) for n, c in _tint_specs]

    def _tint_facade(c, tint):
        n = c.get_num_materials()
        for i in range(n):
            m = c.get_material(i)
            if m and ('AptWall' in m.get_name() or 'AptConcrete' in m.get_name()):
                c.set_material(i, tint)

    def place_apartment(label, x, y, ground_z, yaw, scale, tint):
        global count
        a = u.EditorLevelLibrary.spawn_actor_from_class(
            u.StaticMeshActor, u.Vector(x, y, ground_z - _apt_base * scale),
            u.Rotator(pitch=0.0, yaw=yaw, roll=0.0))
        a.set_actor_label(label)
        a.set_editor_property('tags', [label])
        c = a.static_mesh_component
        c.set_static_mesh(_apartment_mesh)
        c.set_collision_profile_name('BlockAll')
        a.set_actor_scale3d(u.Vector(scale, scale, scale))
        _tint_facade(c, tint)
        count += 1
        return a

    slot = 0
    for x in range(-44000, 44000, 7600):
        # The campus (repurposed hotel + hangar) replaces the west-side blocks;
        # skip that band so the bulky hotel stands clear of the apartments.
        if -37500 < x < -26500:
            continue
        y = -8500 - rng.uniform(0, 2000)
        # Three height tiers keep the roofline from reading as one repeated row.
        scale = rng.choice([rng.uniform(0.45, 0.55), rng.uniform(0.58, 0.68),
                            rng.uniform(0.70, 0.78)])
        yaw = 180.0 if slot % 2 == 0 else 0.0
        tint = _tints[slot % len(_tints)]
        place_apartment('Modular apartment %02d' % slot, x, y, 295.0, yaw, scale, tint)
        # Every third plot widens into a pair of shoulder-to-shoulder blocks.
        if slot % 3 == 0:
            place_apartment('Modular apartment %02d annex' % slot,
                            x + _apt_foot * scale, y - 2400 * scale, 295.0,
                            yaw, scale * rng.uniform(0.75, 0.9),
                            _tints[(slot + 1) % len(_tints)])
        slot += 1
else:
    u.log_warning('SHIOMORI_APARTMENTS: SM_ApartmentBlock missing; skipping apartment row')
# Natural woodland hinterland between the fields and the distant mountains: a
# soft meadow-to-forest gradient that fills the flat ground instead of the old
# green hill "blobs". Broadleaf and fir stand in loose groves with grass between.
wrng = random.Random(440177)
for i in range(700):
    x = wrng.uniform(-48000, 48000)
    y = wrng.uniform(-34000, -19600)
    kind = wrng.choice(('Grass', 'Grass', 'Grass', 'Fir', 'Fir', 'Tree'))
    mesh = _pick_mesh(foliage_meshes[kind], wrng)
    h = wrng.uniform(80, 220) if kind == 'Grass' else wrng.uniform(120, 340) if kind == 'Fir' else wrng.uniform(500, 1100)
    foliage('Hinterland woodland', (x, y, 300), mesh, h, rot=(0, wrng.uniform(0, 360), 0), ground_z=300)
# Backshore scrub: real coastal vegetation instead of green spheres.
for i in range(180):
    x = rng.uniform(-44500, 44500)
    y = rng.uniform(-6500, -5400)
    kind = rng.choice(('Grass', 'Grass', 'Grass', 'Fir', 'Rock'))
    mesh = _pick_mesh(foliage_meshes[kind], rng)
    h = rng.uniform(60, 260) if kind == 'Grass' else rng.uniform(120, 320) if kind == 'Fir' else rng.uniform(50, 160)
    foliage('Backshore scrub', (x, y, 300), mesh, h, rot=(0, rng.uniform(0, 360), 0), ground_z=300)
# Lush satsumaimo (sweet potato) fields behind the warehouses: tilled-earth
# ridges running east-west, each crested with sprawling heart-leafed vines so the
# plots read as a real cultivated field from above. The old smooth white furrows
# read as plastic sheeting; the ridges now carry the tilled Earth material and are
# densely planted with procedural sweet potato plants. Seeded RNG keeps landmark
# placement stable.
srng = random.Random(909071)
FIELD_ROWS = 10
FIELD_Y0 = -13300.0
FIELD_SPACING = 620.0
for row in range(FIELD_ROWS):
    y = FIELD_Y0 - row * FIELD_SPACING
    place_mesh('Sweet potato ridge %02d' % row, (0, y, 300), sp_ridge, mats['Earth'], collision=False)
for i in range(3000):
    row = srng.randint(0, FIELD_ROWS - 1)
    y = FIELD_Y0 - row * FIELD_SPACING + srng.uniform(-110, 110)
    x = srng.uniform(-44000, 44000)
    foliage('Sweet potato plant', (x, y, 342),
            sweet_potato_plant, srng.uniform(14, 24),
            rot=(0, srng.uniform(0, 360), 0), ground_z=342)
for i in range(160):
    fx = srng.uniform(-44500, 44500)
    fy = srng.choice((-12750, -19450)) + srng.uniform(-400, 400)
    foliage('Field fern', (fx, fy, 300),
            _pick_mesh(foliage_meshes['Fern'], srng), srng.uniform(120, 300),
            rot=(0, srng.uniform(0, 360), 0), ground_z=300)
for i in range(130):
    tx = srng.uniform(-44000, 44000)
    ty = srng.choice((-12900, -19150)) + srng.uniform(-500, 500)
    foliage('Field hedgerow', (tx, ty, 300),
            _pick_mesh(foliage_meshes['Tree'], srng), srng.uniform(700, 1300),
            rot=(0, srng.uniform(0, 360), 0), ground_z=300)
# Layered coastal thickets: a soft gradient from marram grass through low bushes
# and saplings into a full treeline, so each far end of the beach closes into a
# lush wood instead of a sparse scatter. Mossy boulders break up the understory.
# Separate seeded RNG keeps other landmark placements stable as density changes.
vrng = random.Random(301026)
for side in (-1, 1):
    for i in range(900):
        x = side*vrng.uniform(40000, 44850)
        y = vrng.uniform(-850, 7600)
        # Irregular edge and openings, rather than a rectangular plantation.
        if abs(x) < 40900+500*math.sin(y*.0014) and vrng.random()<.5:
            continue
        foliage('Coastal grass west' if side<0 else 'Coastal grass east',
                (x,y,0), _pick_mesh(foliage_meshes['Grass'], vrng), vrng.uniform(55,140),
                rot=(0,vrng.uniform(0,360),0), ground_z=beach_height(x,y))
    for i in range(140):
        x = side*vrng.uniform(40900,44750)
        y = vrng.uniform(-700,7300)
        foliage('Coastal bush west' if side<0 else 'Coastal bush east',
                (x,y,0), _pick_mesh(foliage_meshes['Fir'], vrng), vrng.uniform(90,210),
                rot=(0,vrng.uniform(0,360),0), ground_z=beach_height(x,y))
    for i in range(120):
        x = side*vrng.uniform(40400,44900)
        y = vrng.uniform(-700,7200)
        foliage('Coastal boulder west' if side<0 else 'Coastal boulder east',
                (x,y,0), _pick_mesh(foliage_meshes['Rock'], vrng), vrng.uniform(40,150),
                rot=(0,vrng.uniform(0,360),0), ground_z=beach_height(x,y))
    for i in range(90):
        x = side*vrng.uniform(41600,44850)
        y = vrng.uniform(-650,6900)
        foliage('Coastal sapling west' if side<0 else 'Coastal sapling east',
                (x,y,0), _pick_mesh(foliage_meshes['Fir'], vrng), vrng.uniform(240,480),
                rot=(0,vrng.uniform(0,360),0), ground_z=beach_height(x,y))
    for i in range(70):
        x = side*vrng.uniform(42600,44900)
        y = vrng.uniform(-700,6800)
        foliage('Coastal forest west' if side<0 else 'Coastal forest east',
                (x,y,0), _pick_mesh(foliage_meshes['Fir'], vrng), vrng.uniform(500,820),
                rot=(0,vrng.uniform(0,360),0), ground_z=beach_height(x,y))
# Island-beach scrub: the strand before the western islet is the closest
# walkable ground to the volcano, so it grows thick — a dense, wind-combed wall
# of bushes, dune grass and mossy boulders that covers the pebbly foreshore and
# leaves only a narrow strip of beach free to walk between the scrub edge and
# the waterline. The island-beach POI spawn (-44800, 9500) sits on that strip.
ibrng = random.Random(907741)
def _islet_scrub_edge(x):
    # Seaward (north) edge of the scrub: wobbles around y=9320 so the spawn
    # point stays on the free walking strip and the edge reads wind-combed.
    return 9320.0 - 300.0 * math.sin((x + 44800.0) * 0.0038 + 1.7) \
                 - 130.0 * math.sin((x + 44800.0) * 0.011 + 4.1)
for i in range(150):
    x = ibrng.uniform(-45550.0, -43950.0)
    y = ibrng.uniform(8280.0, 9320.0)
    if y > _islet_scrub_edge(x):
        continue
    foliage('Islet scrub bush', (x, y, 0), _pick_mesh(foliage_meshes['Fir'], ibrng),
            ibrng.uniform(95, 220), rot=(0, ibrng.uniform(0, 360), 0),
            ground_z=beach_height(x, y))
for i in range(90):
    x = ibrng.uniform(-45500.0, -44000.0)
    y = ibrng.uniform(8380.0, 9400.0)
    if y > _islet_scrub_edge(x):
        continue
    foliage('Islet scrub grass', (x, y, 0), _pick_mesh(foliage_meshes['Grass'], ibrng),
            ibrng.uniform(50, 130), rot=(0, ibrng.uniform(0, 360), 0),
            ground_z=beach_height(x, y))
for i in range(28):
    x = ibrng.uniform(-45450.0, -44050.0)
    y = ibrng.uniform(8300.0, 9260.0)
    if y > _islet_scrub_edge(x):
        continue
    foliage('Islet scrub boulder', (x, y, 0), _pick_mesh(foliage_meshes['Rock'], ibrng),
            ibrng.uniform(35, 110), rot=(0, ibrng.uniform(0, 360), 0),
            ground_z=beach_height(x, y))
for i in range(14):
    x = ibrng.uniform(-45500.0, -44100.0)
    y = ibrng.uniform(8180.0, 8480.0)
    foliage('Islet scrub sapling', (x, y, 0), _pick_mesh(foliage_meshes['Fir'], ibrng),
            ibrng.uniform(240, 460), rot=(0, ibrng.uniform(0, 360), 0),
            ground_z=beach_height(x, y))
# Seaward headland woodland: the low land tongue east of the beach (between the
# coastal treeline and the volcanic shoal) is generated at runtime but was left
# bare. Plant loose, wind-shaped groves of fir and broadleaf on it so the outer
# beach closes into a wooded headland instead of a bald sand/rock shelf. Roots
# follow headland_height() (kept in sync with Born2FlapBayTerrain.cpp).
hrng = random.Random(771503)
for i in range(320):
    x = hrng.uniform(45600, 54800)
    y = hrng.uniform(3800, 16600)
    z = headland_height(x, y)
    if z < 22.0 or z > 600.0:
        continue
    r = hrng.random()
    if r < 0.14:
        # Occasional wind-bent grass pocket on the lower shelf.
        mesh = _pick_mesh(foliage_meshes['Grass'], hrng)
        foliage('Headland grass east', (x, y, 0), mesh, hrng.uniform(40, 90),
                rot=(0, hrng.uniform(0, 360), 0), ground_z=z - 3)
    elif r < 0.24:
        # Small mossy stones scattered across the stony upper shelf.
        mesh = _pick_mesh(foliage_meshes['Rock'], hrng)
        foliage('Headland rock east', (x, y, 0), mesh, hrng.uniform(30, 80),
                rot=(0, hrng.uniform(0, 360), 0), ground_z=z - 3)
    else:
        kind = 'Tree' if hrng.random() < 0.4 else 'Fir'
        mesh = _pick_mesh(foliage_meshes[kind], hrng)
        h = hrng.uniform(340, 900) if kind == 'Fir' else hrng.uniform(520, 1250)
        foliage('Headland woodland east', (x, y, 0), mesh, h,
                rot=(0, hrng.uniform(0, 360), 0), ground_z=z - 6)
# Beach dune grasses: marram-like clumps that cluster on the slight elevations
# (dune crests) the onshore wind has built. They keep off the wet foreshore and
# the tidewalk, growing sparse on the flats and denser toward the higher berms
# — the wind-shaped "grass has manifested it" patches along the whole beach.
grng = random.Random(612345)
for i in range(2600):
    x = grng.uniform(-44500, 44500)
    y = grng.uniform(-900, 7800)
    h = beach_height(x, y)
    # Only the raised, dry dune berms carry grass; the wet foreshore stays bare.
    if h < 24.0:
        continue
    # Density rises with elevation — crests are thicker, flanks stay sparse.
    if grng.random() > 0.30 + 0.65 * min(1.0, (h - 24.0) / 95.0):
        continue
    foliage('Beach dune grass', (x, y, 0), _pick_mesh(foliage_meshes['Grass'], grng),
            grng.uniform(45, 115), rot=(0, grng.uniform(0, 360), 0), ground_z=h)
# Fractured basalt shelves, flank rocks and sparse island vegetation.
import sys
sys.path.insert(0, str(Path(__file__).resolve().parent))
import shiomori_volcanic
shiomori_volcanic.install(globals())
import shiomori_campus
shiomori_campus.install(globals())
# Volleyball court: two poles, sparse dark mesh and white top tape.
for x in (11550, 12450):
    part('Volleyball post', (x, 4500, 130), (12, 12, 260), 'Teal', 'Cylinder')
part('Volleyball top tape', (12000, 4500, 243), (900, 5, 7), 'Ivory', collision=False)
# Invisible collision band over the net face (z 140..248): the ornithopter and
# wings bounce off the net, but the clear strip beneath z~140 stays open so a
# bird can glide through under it.
invisible_block('Volleyball net collision', (12000, 4500, 194), (900, 16, 108))
for z in range(145, 245, 20):
    part('Volleyball mesh horizontal', (12000, 4500, z), (900, 2, 2), 'Window', collision=False)
for x in range(11550, 12451, 15):
    part('Volleyball mesh vertical', (x, 4500, 193), (2, 2, 100), 'Window', collision=False)
# Few abandoned beach items, no decorative clutter field.
part('Lifebuoy station', (-17000, -1000, 95), (18, 18, 190), 'Orange', 'Cylinder')
part('Driftwood', (23500, 7200, 16), (220, 23, 25), 'Wood', rot=(0, 28, 0))
part('Small beach ball', (10000, 5700, 14), (28, 28, 28), 'Orange', 'Sphere')
# Bright maritime light with a soft blue distance haze. The sun sits low over
# the open bay so its halo and the two parhelia (sun dogs) read clearly as a
# "three suns" apparition straddling the horizon.
def _rot_forward(pitch, yaw):
    cp, sp = math.cos(math.radians(pitch)), math.sin(math.radians(pitch))
    cy, sy = math.cos(math.radians(yaw)), math.sin(math.radians(yaw))
    return (cp * cy, cp * sy, sp)

# Golden sun over the open bay (the sea is +Y). UE5 Python's Rotator takes
# positional args as (roll, pitch, yaw) — a known API quirk — so use named args
# to stay unambiguous: pitch=-10 puts the disc ~10 degrees above the horizon —
# a LOW sun where the 22-degree halo and the two sun dogs stay bright and
# compact near the ring and read as a clear "three suns" apparition. yaw=-90
# aims the light shoreward so the sun hangs over the water.
sun_pitch, sun_yaw, sun_roll = -10.0, -90.0, 0.0
sun = u.EditorLevelLibrary.spawn_actor_from_class(
    u.DirectionalLight, u.Vector(0, 0, 10000),
    u.Rotator(pitch=sun_pitch, yaw=sun_yaw, roll=sun_roll))
sun.light_component.set_editor_property('intensity', 90000.)
sun.light_component.set_editor_property('atmosphere_sun_light', True)
try:
    sun.light_component.set_editor_property('cast_translucent_shadows', True)
except Exception:
    pass
try:
    sun.light_component.set_editor_property('light_color', u.Color(255, 238, 216))
except Exception:
    pass
sky = u.EditorLevelLibrary.spawn_actor_from_class(u.SkyLight, u.Vector(0, 0, 0))
sky.light_component.set_editor_property('real_time_capture', True)
sky.light_component.set_editor_property('intensity', 1.2)
u.EditorLevelLibrary.spawn_actor_from_class(u.SkyAtmosphere, u.Vector(0, 0, 0))
fog = u.EditorLevelLibrary.spawn_actor_from_class(u.ExponentialHeightFog, u.Vector(0, 0, 0))
fog.component.set_editor_property('fog_density', .0008)
try:
    fog.component.set_editor_property('fog_inscattering_color', u.LinearColor(.55, .68, .82))
except Exception:
    pass
# Photorealistic light pass: the parhelion is an ATMOSPHERIC sky-dome material
# (world-space, depth-tested, spawned by the flight pawn so it follows the
# camera); bloom/SSR below are camera-side optics only.
fw = _rot_forward(sun_pitch, sun_yaw)
sun_dir = (-fw[0], -fw[1], -fw[2])
if PARHELION_FORCE_WEATHER:
    weather_name = PARHELION_FORCE_WEATHER
    weather = dict(PARHELION_BY_NAME[weather_name])
else:
    weather_name, weather = pick_parhelion_weather(WEATHER_SEED)
u.log('PARHELION_WEATHER=' + weather_name)
sun_parhelion_material(sun_dir, weather)
apply_post_process()
fpv_fisheye_material()
# Saved viewpoints also make the generated map easy to inspect in the editor.
for name, p, target in [('Sun horizon', (0, -6000, 400), (0, 13226, 5912)),
                        ('Bay overlook', (12000, -14000, 15000), (-12000, 10000, 0)),
                        ('Tidewalk', (-1500, -500, 650), (1000, -2700, 250)),
                        ('Basalt cove', (-22000, 12000, 5000), (-37000, 26000, 500)),
                        ('Shoreline', (0, 7900, 220), (3500, 12500, -50)),
                        ('East vegetation', (38700, 3000, 320), (43700, 4800, 240)),
                        ('West vegetation', (-38500, 2800, 380), (-43800, 4800, 220)),
                        ('Island beach', (-44800, 9500, 400), (-45200, 18200, 200)),
                        ('East shoal', (45200, 18200, 3600), (45200, 23200, 120))]:
    a = u.EditorLevelLibrary.spawn_actor_from_class(u.CameraActor, u.Vector(*p),
                                                    u.MathLibrary.find_look_at_rotation(u.Vector(*p), u.Vector(*target)))
    a.set_actor_label(name)
    a.set_editor_property('tags', [name])
    a.camera_component.set_editor_property('field_of_view', 70.)
u.EditorLevelLibrary.set_level_viewport_camera_info(u.Vector(12000, -14000, 15000),
                                                    u.MathLibrary.find_look_at_rotation(u.Vector(12000, -14000, 15000), u.Vector(-12000, 10000, 0)))
radio()
u.EditorAssetLibrary.make_directory('/Game/Shiomori/Maps')
assert u.EditorLoadingAndSavingUtils.save_map(world, '/Game/Shiomori/Maps/SHIOMORI')
u.log('SHIOMORI_MAP_READY actors=' + str(count))
if '-ExecutePythonScript=' in u.SystemLibrary.get_command_line() and not globals().get('B2F_GENERATION_BATCH'):
    u.SystemLibrary.execute_console_command(None,'quit')