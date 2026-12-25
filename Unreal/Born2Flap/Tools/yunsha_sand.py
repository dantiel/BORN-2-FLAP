"""Clean sand colour and simulated multi-band 4-170cm relief driven by the
wind/shelter UV1 solve. Several ripple frequencies (baked aeolian patches)
blend continuously so the sand vibrates at many scales that glide into one
another; the native GroundHeight supplies the resolved dune undulation.
The offline solver lives in YunshaRippleSolver.h. Fine ripples are surface
normal relief; the native GroundHeight supplies resolved mesh undulation.
"""
from shore_antitiling import HLSL

# Lighter relief than the Shiomori beach module: gradient noise + a 3-octave
# fbm without the expensive per-pixel domain warp, plus the desert wind field.
RELIEF = r'''
struct SandRelief {
    float2 hash22(float2 p) {
        float3 p3 = frac(float3(p.xyx) * float3(0.1031, 0.1030, 0.0973));
        p3 += dot(p3, p3.yzx + 33.33);
        return frac((p3.xx + p3.yz) * p3.zy);
    }
    float gnoise(float2 p) {
        float2 i = floor(p);
        float2 f = frac(p);
        float2 u = f * f * (3.0 - 2.0 * f);
        float a = dot(hash22(i) * 2.0 - 1.0, f);
        float b = dot(hash22(i + float2(1.0, 0.0)) * 2.0 - 1.0, f - float2(1.0, 0.0));
        float c = dot(hash22(i + float2(0.0, 1.0)) * 2.0 - 1.0, f - float2(0.0, 1.0));
        float d = dot(hash22(i + float2(1.0, 1.0)) * 2.0 - 1.0, f - float2(1.0, 1.0));
        return lerp(lerp(a, b, u.x), lerp(c, d, u.x), u.y) * 1.71;
    }
    float fbm(float2 p) {
        return gnoise(p) * 0.55 + gnoise(p * 2.2 + 5.2) * 0.30 + gnoise(p * 4.6 + 2.7) * 0.15;
    }
};
SandRelief relief;

struct DesertRelief {
    // The prevailing heading matches GroundHeight and the GPU wind field (35 deg):
    // two transverse-wind regimes blended by a slow sine, so ripple crests rotate
    // with the same wind that sculpted the dunes. cos35=0.8192, sin35=0.5736.
    float2 wind(float2 p) {
        float m = smoothstep(-0.6, 0.6, sin(p.x * 0.000013 - p.y * 0.000009));
        return normalize(lerp(float2(0.8192, 0.5736), float2(-0.5736, 0.8192), m));
    }
    // ONE coherent height field: wind-aligned ripple + broad regional
    // undulation. Ripples are domain-warped only once (aperiodic, no moire).
    // `rel` is passed in (not captured) because DXC/SM6 forbids a struct method
    // from referencing a variable declared in the enclosing CustomExpression.
    float height(float2 p, SandRelief rel) {
        float2 w = wind(p);
        float along = dot(p, w);
        float across = dot(p, float2(-w.y, w.x));
        float warp = 2.3 * rel.gnoise(p * 0.0009);
        float amp = 0.62 + 0.38 * rel.gnoise(float2(across * 0.0007, along * 0.0007));
        return sin(along * 0.021 + warp * 6.2831853) * amp * 0.6
             + rel.fbm(p * 0.000045) * 0.85;
    }
};
DesertRelief desert;
'''

# Albedo: stochastically-antitiled sand at two scales + per-dune-face variation.
DRY_COLOUR = r'''
// Clean quartz sand: low contrast mineral variation, no organic source textures.
float mineral=relief.gnoise(P.xy/95.0);
float sandBroad=relief.gnoise(P.xy/16000.0);
float3 dry=float3(0.76,0.59,0.36)*(1.0+0.025*mineral+0.025*sandBroad);
'''


_REPORT = None
_TEXTURES = None
_WIND_FIELD_TEXTURE = None
_WIND_RES = 96


def _write_png_rgb(path, width, height, rgb):
    import struct, zlib
    def chunk(k, v):
        return struct.pack('>I', len(v)) + k + v + struct.pack('>I', zlib.crc32(k + v) & 0xffffffff)
    rows = b''.join(b'\0' + bytes(rgb[y*width*3:(y+1)*width*3]) for y in range(height))
    path.write_bytes(b'\x89PNG\r\n\x1a\n'
        + chunk(b'IHDR', struct.pack('>IIBBBBB', width, height, 8, 2, 0, 0, 0))
        + chunk(b'IDAT', zlib.compress(rows))
        + chunk(b'IEND', b''))


def _wind_field_texture():
    """Run the GPU wind field over the whole map at several time instants (the
    'run the wind a couple of times' bake), average the surface wind, and import
    the result as a texture the sand material samples."""
    global _WIND_FIELD_TEXTURE
    import unreal as u
    import math
    from pathlib import Path
    if _WIND_FIELD_TEXTURE is None:
        folder = Path(__file__).resolve().parents[1]/'Saved/Aeolian'
        folder.mkdir(parents=True, exist_ok=True)
        data = u.Born2FlapYunsha.bake_surface_wind(_WIND_RES, 8, 2.0, 2.5, 2.0, 35.0)
        res = _WIND_RES
        fallback = (math.cos(math.radians(35.0)), math.sin(math.radians(35.0)))
        rgb = bytearray()
        for c in data:
            mag = math.sqrt(c.r*c.r + c.g*c.g)
            if mag > 0.001:
                dx, dy = c.r/mag, c.g/mag
            else:
                dx, dy = fallback
            rgb += bytes((round(255*(0.5+0.5*dx)), round(255*(0.5+0.5*dy)), round(255*max(0, min(1, mag/5.0)))))
        png_path = folder/'YunshaWindField.png'
        _write_png_rgb(png_path, res, res, rgb)
        task = u.AssetImportTask(); task.filename = png_path.as_posix()
        task.destination_path = '/Game/Yunsha/Materials'; task.destination_name = 'T_YunshaWindField'
        task.automated = True; task.replace_existing = True; task.save = True
        u.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
        tex = u.load_asset('/Game/Yunsha/Materials/T_YunshaWindField'); assert tex
        tex.set_editor_property('srgb', False)
        u.EditorAssetLibrary.save_loaded_asset(tex)
        _WIND_FIELD_TEXTURE = tex
        u.log('YUNSHA_WIND_FIELD_BAKED res=%d samples=%d' % (res, 8))
    return _WIND_FIELD_TEXTURE


def _report():
    """Generate the aeolian patches if needed and return the report list."""
    global _REPORT
    import json, hashlib
    from pathlib import Path
    import yunsha_aeolian
    if _REPORT is None:
        folder = Path(__file__).resolve().parents[1]/'Saved/Aeolian'
        signature = hashlib.sha256(Path(yunsha_aeolian.__file__).read_bytes()).hexdigest()
        cache = folder/'source.sha256'
        nb = len(yunsha_aeolian.BANDS)
        if not cache.exists() or cache.read_text()!=signature or not all((folder/('Aeolian%d.png'%i)).exists() for i in range(nb)):
            report = yunsha_aeolian.generate(folder)
            cache.write_text(signature)
        else:
            report = json.loads((folder/'report.json').read_text())
        _REPORT = report
    return _REPORT


def _textures():
    """Import the aeolian patches into UE textures once and cache them."""
    global _TEXTURES
    import unreal as u
    import json
    from pathlib import Path
    if _TEXTURES is None:
        folder = Path(__file__).resolve().parents[1]/'Saved/Aeolian'
        textures = []
        for i in range(len(_report())):
            task = u.AssetImportTask();task.filename = (folder/('Aeolian%d.png'%i)).as_posix()
            task.destination_path = '/Game/Yunsha/Materials';task.destination_name = 'T_Aeolian%d'%i
            task.automated = True;task.replace_existing = True;task.save = True
            u.AssetToolsHelpers.get_asset_tools().import_asset_tasks([task])
            texture = u.load_asset('/Game/Yunsha/Materials/T_Aeolian%d'%i);assert texture
            texture.set_editor_property('srgb', False)
            texture.set_editor_property('compression_settings', u.TextureCompressionSettings.TC_VECTOR_DISPLACEMENTMAP)
            u.EditorAssetLibrary.save_loaded_asset(texture)
            textures.append(texture)
        _TEXTURES = textures
        u.log('YUNSHA_AEOLIAN_PATCHES '+json.dumps(_report()))
    return _TEXTURES


def normal_code():
    report = _report()
    widths = [v['width_cm'] for v in report]
    n = len(widths)
    lines = [
        '// Baked GPU wind field (time-averaged over the map during generation).',
        'float2 windUV=(P.xy+float2(300000.0,180000.0))/600000.0;',
        'float3 gpuWind=Texture2DSample(WindField,WindFieldSampler,windUV).rgb;',
        'float windMag=0.4+0.6*saturate(gpuWind.z);',
        '// Ripple orientation follows the baked GPU wind DIRECTION (terrain-bent',
        '// around the dunes by the wind field), so the surface is authored from',
        '// the wind the sand actually feels — not a fixed 35-deg free stream.',
        '// R/G store the normalised direction (0.5+0.5*dir); Flow.y still gates',
        '// the sheltered lee/horizon saltation via the CPU potential-flow mask.',
        'float2 gpuDir=normalize(gpuWind.rg*2.0-1.0+float2(1e-6,0.0));',
        'float2 q=float2(dot(P.xy,gpuDir),dot(P.xy,float2(-gpuDir.y,gpuDir.x)));',
    ]
    for i, w in enumerate(widths):
        # Gradient scale x5.0: deepens the ripple normal relief so the wind
        # ripples read clearly from flight altitude instead of vanishing.
        lines.append('float2 g%d=(Texture2DSample(R%d,R%dSampler,q/%.6f).rg*2.0-1.0)*5.0;' % (i, i, i, w))
    lines.append('float transport=saturate(Flow.y);')
    lines.append('// Continuous ripple-frequency field: sheltered lee -> coarser ripples,')
    lines.append('// exposed stoss -> finer ripples, plus a slow regional drift so the')
    lines.append('// dominant wavelength glides between adjacent bands with no hard seams.')
    lines.append('float detail=1.0-0.55*transport+0.5*relief.gnoise(P.xy/18000.0+4.0);')
    lines.append('detail=saturate(detail);')
    lines.append('float t=detail*%d.0;' % (n - 1))
    lines.append('// Gaussian-weighted blend over all bands: only 2-3 bands contribute at')
    lines.append('// any t, and adjacent bands cross-fade smoothly as t sweeps the spectrum.')
    lines.append('float2 grad=float2(0.0,0.0); float wsum=0.0;')
    for i in range(n):
        lines.append('{ float w=exp(-((t-%d.0)*(t-%d.0))/1.44); grad+=g%d*w; wsum+=w; }' % (i, i, i))
    lines.append('grad/=max(wsum,1e-6);')
    lines.append('grad*=transport*windMag;')
    lines.append('float3 px=ddx(P),py=ddy(P);')
    lines.append('float3 rx=cross(py,N),ry=cross(N,px);')
    lines.append('float det=dot(px,rx);')
    lines.append('float safeDet=(det<0?-1.0:1.0)*max(abs(det),1e-8);')
    lines.append('float hx=dot(grad,ddx(q)),hy=dot(grad,ddy(q));')
    lines.append('return normalize(N-(rx*hx+ry*hy)/safeDet);')
    return RELIEF + '\n' + '\n'.join(lines)


def normal_inputs(mat,expr):
    import unreal as u
    textures = _textures()
    return {'P':expr(mat,'WorldPosition'),'N':expr(mat,'VertexNormalWS'),
            'Flow':expr(mat,'TextureCoordinate',coordinate_index=1),
            'WindField':expr(mat,'TextureObject',texture=_wind_field_texture()),
            **{'R%d'%i:expr(mat,'TextureObject',texture=t) for i,t in enumerate(textures)}}