"""Yunsha volumetric cloud material instance + orographic mask.

Yunsha's sky-temple summits (Born2FlapYunsha::CloudPeaks) are meant to rise into
a cloud-forest that only winged things can reach. The engine's default
`m_SimpleVolumetricCloud_Inst` has NO world-position control, so clouds are
spatially uniform. This tool bakes a `Layout_GlobalCloudMask` texture that
concentrates stratocumulus/altostratus around the five peaks (orographic
gathering), and parents a project-local material instance to the engine cloud
material so ABorn2FlapWeather can drive it without touching engine content.

Run through Unreal's Python commandlet (editor closed):
  UnrealEditor-Cmd.exe "<uproject>" -run=pythonscript -script=".../yunsha_volumetric_cloud.py"

Outputs (persist across map regen — they are Content assets, not level actors):
  /Game/Yunsha/Materials/T_YunshaCloudMask
  /Game/Yunsha/Materials/MI_YunshaVolumetricCloud

Mask semantics: the engine cloud mask is neutral at 0.5 (value > 0.5 adds cloud,
< 0.5 removes). We keep a 0.5 baseline and raise the R/G channels toward 1.0 at
each peak, so cloudy/sunny weather both gain a localised gathering around the
high points instead of a uniform deck.
"""
import math
import struct
import zlib
from pathlib import Path
import unreal as u

HERE = Path(__file__).resolve().parent

# World-space peak positions (cm), shared with Born2FlapYunsha.cpp CloudPeaks[].
PEAKS = [(-25600, 210200), (27200, 246200), (-30400, 285800),
         (22400, 327200), (-10400, 366800)]
# The world box the mask texture maps onto. World -> UV = (world - MIN) / EXTENT.
WORLD_MIN = (-150000.0, -70000.0)
WORLD_EXTENT = 600000.0  # 6 km
SIZE = 512

ROOT = '/Game/Yunsha'
ENGINE_CLOUD = '/Engine/EngineSky/VolumetricClouds/m_SimpleVolumetricCloud_Inst'


def _write_png(path, W, H, rows):
    def chunk(tag, data):
        return (struct.pack('>I', len(data)) + tag + data
                + struct.pack('>I', zlib.crc32(tag + data) & 0xffffffff))

    raw = bytearray()
    for row in rows:
        raw.append(0)  # filter type 0
        for r, g, b, a in row:
            raw += bytes((r, g, b, a))
    ihdr = struct.pack('>IIBBBBB', W, H, 8, 6, 0, 0, 0)
    png = (b'\x89PNG\r\n\x1a\n'
           + chunk(b'IHDR', ihdr)
           + chunk(b'IDAT', zlib.compress(bytes(raw), 9))
           + chunk(b'IEND', b''))
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(png)


def _gauss(d2, sigma2):
    return math.exp(-d2 / (2.0 * sigma2))


def bake_mask_png(path):
    """Bake the orographic mask: 0.5 baseline, +Gaussian lobes at each peak."""
    # Core (stratocumulus) and halo (altostratus) radii, world cm.
    sigma_core2 = 22000.0 ** 2
    sigma_halo2 = 45000.0 ** 2
    inv = 1.0 / WORLD_EXTENT
    rows = []
    for py in range(SIZE):
        row = []
        v = (py + 0.5) / SIZE
        wy = v * WORLD_EXTENT + WORLD_MIN[1]
        for px in range(SIZE):
            uu = (px + 0.5) / SIZE
            wx = uu * WORLD_EXTENT + WORLD_MIN[0]
            core = 0.0
            halo = 0.0
            for (cx, cy) in PEAKS:
                dx = wx - cx
                dy = wy - cy
                d2 = dx * dx + dy * dy
                core += _gauss(d2, sigma_core2)
                halo += _gauss(d2, sigma_halo2)
            r = min(1.0, 0.5 + 0.5 * core)
            g = min(1.0, 0.5 + 0.40 * halo)
            row.append((int(r * 255), int(g * 255), 127, 127))
        rows.append(row)
    _write_png(path, SIZE, SIZE, rows)


def import_mask_texture(png):
    E = u.EditorAssetLibrary
    A = u.AssetToolsHelpers.get_asset_tools()
    if not E.does_directory_exist(ROOT + '/Materials'):
        E.make_directory(ROOT + '/Materials')
    task = u.AssetImportTask()
    task.filename = str(png)
    task.destination_path = ROOT + '/Materials'
    task.destination_name = 'T_YunshaCloudMask'
    task.automated = True
    task.replace_existing = True
    task.save = True
    A.import_asset_tasks([task])
    for p in task.imported_object_paths:
        asset = u.load_asset(p)
        if isinstance(asset, u.Texture2D):
            # Data mask, not colour: sample linearly in the cloud material.
            asset.set_editor_property('srgb', False)
            asset.set_editor_property('compression_settings',
                                      u.TextureCompressionSettings.TC_DEFAULT)
            E.save_loaded_asset(asset)
            return asset
    raise RuntimeError('No Texture2D imported for T_YunshaCloudMask')


def build_instance(mask):
    E = u.EditorAssetLibrary
    A = u.AssetToolsHelpers.get_asset_tools()
    M = u.MaterialEditingLibrary
    path = ROOT + '/Materials/MI_YunshaVolumetricCloud'
    mi = (u.load_asset(path) if E.does_asset_exist(path)
          else A.create_asset('MI_YunshaVolumetricCloud', ROOT + '/Materials',
                              u.MaterialInstanceConstant,
                              u.MaterialInstanceConstantFactoryNew()))
    parent = u.load_asset(ENGINE_CLOUD)
    assert parent, 'engine cloud material not found: ' + ENGINE_CLOUD
    M.set_material_instance_parent(mi, parent)

    # Layout: the mask only adds around the peaks. Placement maps the baked
    # texture box back onto the world (engine samples uv = world/scale + offset,
    # offset in UV units; bake used uv = (world - WORLD_MIN)/EXTENT).
    def scalar(name, value):
        if not M.set_material_instance_scalar_parameter_value(mi, name, value):
            u.log_warning('MI_YunshaVolumetricCloud scalar SKIP %s' % name)

    def vector(name, value):
        if not M.set_material_instance_vector_parameter_value(mi, name, value):
            u.log_warning('MI_YunshaVolumetricCloud vector SKIP %s' % name)

    scalar('Layout_CloudGlobalScale', 6.0)
    vector('Layout_GlobalTexturePlacement',
           u.LinearColor(-WORLD_MIN[0] / WORLD_EXTENT, -WORLD_MIN[1] / WORLD_EXTENT, 0.0, 0.0))
    # Mask affects stratocumulus fully, altostratus partially; no cirro/nimbo.
    vector('Layout_CloudTypeMask', u.LinearColor(1.0, 0.7, 0.0, 1.0))
    if not M.set_material_instance_texture_parameter_value(mi, 'Layout_GlobalCloudMask', mask):
        u.log_warning('MI_YunshaVolumetricCloud texture SKIP Layout_GlobalCloudMask')
    # Default cloud types: a stratocumulus deck + thin altostratus; no high
    # cirrostratus, no storm nimbostratus (rain/snow override this at runtime).
    vector('Layout_CloudType', u.LinearColor(1.0, 0.45, 0.0, 0.0))

    E.save_asset(path)
    return mi


def main():
    png = HERE / 'out' / 'yunsha-cloud-mask.png'
    bake_mask_png(png)
    mask = import_mask_texture(png)
    build_instance(mask)
    print('Yunsha volumetric cloud: T_YunshaCloudMask + MI_YunshaVolumetricCloud ready')


if __name__ == '__main__':
    main()