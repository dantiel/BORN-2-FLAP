"""Rebuild the bird feathers OPAQUE (no transparency, no dither) with a
backlit-only "church-window" glow plus a thin-paper underside own-light.

  M_FalconWing    -> kestrel membrane wing (T_KestrelWingTop, greyed underside)
  M_KestrelTail    -> kestrel fanned tail (T_KestrelTail, same paint both sides)
  M_WingMembrane  -> ravencrow/prototype wing (vertex-colour base)

The feathers are fully opaque: detail stays legible and the lit side reflects
normally (roughness 0.65, two-sided, default lit). Two additive emissive terms
carry the light through the membrane:

1. Church-window backlit (all three materials): fires ONLY when the sun is
   behind the membrane, tinted by the paint colour.

     transmission = saturate(-dot(CameraVectorWS, AtmosphericLightVector))

   AtmosphericLightVector points TOWARD the sun (surface -> sun; the renderer
   fills ResolvedView.AtmosphereLightDirection with -SunLight->Proxy->
   GetDirection(), the reverse of the light's travel direction). CameraVectorWS
   points toward the camera, so -dot(...) is positive only when light and camera
   sit on opposite sides of the membrane.

2. Thin-paper underside own-light (M_FalconWing only): the kestrel's underside
   membrane always glows softly with its own light, like thin paper letting
   the sun through — the aether-turtle technique (albedo * Glow -> emissive,
   see import_turtle_textures.py) gated to the back face via
   saturate(-TwoSidedSign). Independent of camera/sun geometry, so the
   underside never reads black.

Run once via the editor commandlet (close any running game/editor first):

  UnrealEditor-Cmd.exe "Unreal/Born2Flap/Born2Flap.uproject" -run=pythonscript \
    -script="Unreal/Born2Flap/Tools/rebuild_wing_materials.py" \
    -unattended -nosplash -nullrhi -nosound
"""
import unreal as u

assets = u.AssetToolsHelpers.get_asset_tools()
lib = u.MaterialEditingLibrary
ela = u.EditorAssetLibrary

BIRDS = "/Game/Birds"
WHITE = "/Engine/EngineResources/WhiteSquareTexture"



def node(m, kind, **props):
    n = lib.create_material_expression(m, getattr(u, "MaterialExpression" + kind))
    for k, v in props.items():
        n.set_editor_property(k, v)
    return n


def wire(a, b, pin, output=""):
    assert lib.connect_material_expressions(a, output, b, pin), \
        "Invalid connection: %s.%s -> %s.%s" % (type(a).__name__, output, type(b).__name__, pin)


def output(n, prop, pin=""):
    assert lib.connect_material_property(n, pin, getattr(u.MaterialProperty, "MP_" + prop)), \
        "Invalid output: " + prop


def wire_vertex(vertex, dst, pin):
    # UE 5.8 exposes vertex colour on the default (unnamed) output pin.
    if not lib.connect_material_expressions(vertex, "", dst, pin):
        assert lib.connect_material_expressions(vertex, "RGB", dst, pin), "vertex colour connect failed"


def brighten(m, tint):
    """tint * 1.5 + 0.2: the emissive-only brightened paint colour, so the
    glow reads clearly even against a blazing sun (base colour untouched)."""
    boost = node(m, "Constant", r=1.5)
    tint_boost = node(m, "Multiply")
    if not lib.connect_material_expressions(tint, "", tint_boost, "A"):
        assert lib.connect_material_expressions(tint, "RGB", tint_boost, "A"), "tint connect failed"
    wire(boost, tint_boost, "B")

    floor = node(m, "Constant", r=0.2)
    tint_bright = node(m, "Add")
    wire(tint_boost, tint_bright, "A")
    wire(floor, tint_bright, "B")
    return tint_bright


def add_backlit_glow(m, tint, glow_name="WingGlow", glow_value=12.0):
    """Returns the emissive node: brightened tint * WingGlow * transmission.

    transmission = saturate(-dot(CameraVectorWS, AtmosphericLightVector)).

    AtmosphericLightVector is the direction TOWARD the sun (surface -> sun):
    it compiles to ResolvedView.AtmosphereLightDirection, which the renderer
    fills with -SunLight->Proxy->GetDirection() (the reverse of the
    directional light's travel direction). CameraVectorWS is the "surface ->
    camera" direction. When the sun is BEHIND the membrane the camera and the
    sun sit on opposite sides, so the two vectors point away from each other
    and -dot(cam, sun) > 0 — the wing glows church-window style. On the lit
    side they point together and the term is 0. Using the camera vector (not
    the pixel normal) sidesteps two-sided normal flipping. Built from native
    nodes (no Custom HLSL) so the graph survives UE 5.8's Python API.
    """
    cam = node(m, "CameraVectorWS")
    sun = node(m, "AtmosphericLightVector")

    d = node(m, "DotProduct")
    wire(cam, d, "A")
    wire(sun, d, "B")

    # Negate: -dot(cam, sun). Backlit => cam and sun point apart => > 0.
    neg_one = node(m, "Constant", r=-1.0)
    dneg = node(m, "Multiply")
    wire(d, dneg, "A")
    wire(neg_one, dneg, "B")

    sat = node(m, "Saturate")
    wire(dneg, sat, "")

    glow = node(m, "ScalarParameter", parameter_name=glow_name, default_value=glow_value)
    scaled = node(m, "Multiply")
    wire(glow, scaled, "A")
    wire(sat, scaled, "B")

    emissive = node(m, "Multiply")
    wire(brighten(m, tint), emissive, "A")
    wire(scaled, emissive, "B")
    return emissive


def add_underside_glow(m, tint, glow_name="UndersideGlow", glow_value=2.0):
    """Returns the emissive node: brightened tint * UndersideGlow * back-face mask.

    Thin-paper own light (the aether-turtle technique: albedo * Glow -> emissive,
    see import_turtle_textures.py) gated to the back face only. The underside
    membrane always glows softly with its own light, as if the sun shines
    through it from above — independent of camera/sun geometry, so it never
    reads black. mask = saturate(-TwoSidedSign): 1 on the back face, 0 on the
    front face (the lit side keeps only the backlit church-window term).
    """
    sign = node(m, "TwoSidedSign")
    neg_one = node(m, "Constant", r=-1.0)
    sneg = node(m, "Multiply")
    wire(sign, sneg, "A")
    wire(neg_one, sneg, "B")

    mask = node(m, "Saturate")
    wire(sneg, mask, "")

    glow = node(m, "ScalarParameter", parameter_name=glow_name, default_value=glow_value)
    scaled = node(m, "Multiply")
    wire(glow, scaled, "A")
    wire(mask, scaled, "B")

    emissive = node(m, "Multiply")
    wire(brighten(m, tint), emissive, "A")
    wire(scaled, emissive, "B")
    return emissive


def build_tail():
    path = BIRDS + "/M_KestrelTail"
    tex = u.load_asset("/Game/Birds/T_KestrelTail")
    if not isinstance(tex, u.Texture2D):
        u.log_warning("TAIL_KESTREL: T_KestrelTail missing, using white")
        tex = u.load_asset(WHITE)

    m = get_or_create(path)
    lib.delete_all_material_expressions(m)
    m.set_editor_property("two_sided", True)
    m.set_editor_property("blend_mode", u.BlendMode.BLEND_OPAQUE)
    m.set_editor_property("shading_model", u.MaterialShadingModel.MSM_TWO_SIDED_FOLIAGE)
    m.set_editor_property("disable_depth_test", False)

    paint = node(m, "TextureSampleParameter2D", parameter_name="TailPaint", texture=tex)
    output(paint, "BASE_COLOR", "RGB")

    rough = node(m, "Constant", r=0.65)
    output(rough, "ROUGHNESS")

    # Native transmission: the two-sided-foliage subsurface term lets the warm
    # paint light pass through the membrane instead of reading black backlit.
    output(brighten(m, paint), "SUBSURFACE_COLOR")
    output(add_backlit_glow(m, paint, glow_name="TailGlow"), "EMISSIVE_COLOR")

    lib.recompile_material(m)
    assert ela.save_asset(path), "TAIL_KESTREL: failed to save " + path
    u.log("TAIL_KESTREL_READY " + path)


def get_or_create(path):
    if ela.does_asset_exist(path):
        return u.load_asset(path)
    name = path.rsplit("/", 1)[-1]
    return assets.create_asset(name, BIRDS, u.Material, u.MaterialFactoryNew())


def build_falcon():
    path = BIRDS + "/M_FalconWing"
    tex = u.load_asset("/Game/Birds/T_KestrelWingTop")
    if not isinstance(tex, u.Texture2D):
        u.log_warning("WING_FALCON: T_KestrelWingTop missing, using white")
        tex = u.load_asset(WHITE)

    m = get_or_create(path)
    lib.delete_all_material_expressions(m)
    m.set_editor_property("two_sided", True)
    m.set_editor_property("blend_mode", u.BlendMode.BLEND_OPAQUE)
    m.set_editor_property("shading_model", u.MaterialShadingModel.MSM_TWO_SIDED_FOLIAGE)
    m.set_editor_property("disable_depth_test", False)

    vertex = node(m, "VertexColor")
    paint = node(m, "TextureSampleParameter2D", parameter_name="WingPaint", texture=tex)
    strength = node(m, "ScalarParameter", parameter_name="PaintStrength", default_value=1.0)
    sign = node(m, "TwoSidedSign")

    # Underside is a greyed membrane: desaturate toward luminance on the back face.
    grey = node(m, "Custom",
                code="float l = dot(Paint, float3(0.299, 0.587, 0.114)); return lerp(Paint, l.xxx, saturate(-Sign));",
                output_type=u.CustomMaterialOutputType.CMOT_FLOAT3)
    pins = []
    for nm in ("Paint", "Sign"):
        pin = u.CustomInput()
        pin.set_editor_property("input_name", nm)
        pins.append(pin)
    grey.set_editor_property("inputs", pins)
    wire(paint, grey, "Paint", "RGB")
    wire(sign, grey, "Sign")

    blend = node(m, "LinearInterpolate")
    wire_vertex(vertex, blend, "A")
    wire(grey, blend, "B")
    wire(strength, blend, "Alpha")
    output(blend, "BASE_COLOR")

    rough = node(m, "Constant", r=0.65)
    output(rough, "ROUGHNESS")

    # Native transmission: warm wing paint passes through the membrane when the
    # sun is on the far side — no more black underside.
    output(brighten(m, paint), "SUBSURFACE_COLOR")

    # Emissive = church-window backlit (both sides) + thin-paper own-light
    # (back face only), so the kestrel underside never reads black.
    backlit = add_backlit_glow(m, paint)
    underside = add_underside_glow(m, paint)
    total = node(m, "Add")
    wire(backlit, total, "A")
    wire(underside, total, "B")
    output(total, "EMISSIVE_COLOR")

    lib.recompile_material(m)
    assert ela.save_asset(path), "WING_FALCON: failed to save " + path
    u.log("WING_FALCON_READY " + path)


def build_membrane():
    path = BIRDS + "/M_WingMembrane"
    m = get_or_create(path)
    lib.delete_all_material_expressions(m)
    m.set_editor_property("two_sided", True)
    m.set_editor_property("blend_mode", u.BlendMode.BLEND_OPAQUE)
    m.set_editor_property("shading_model", u.MaterialShadingModel.MSM_TWO_SIDED_FOLIAGE)
    m.set_editor_property("disable_depth_test", False)

    vertex = node(m, "VertexColor")
    paint = node(m, "TextureSampleParameter2D", parameter_name="WingPaint",
                 texture=u.load_asset(WHITE))
    strength = node(m, "ScalarParameter", parameter_name="PaintStrength", default_value=0.0)

    alpha = node(m, "Multiply")
    wire(paint, alpha, "A", "A")  # paint ALPHA channel (not RGB)
    wire(strength, alpha, "B")

    base = node(m, "LinearInterpolate")
    wire_vertex(vertex, base, "A")
    wire(paint, base, "B", "RGB")
    wire(alpha, base, "Alpha")
    output(base, "BASE_COLOR")

    rough = node(m, "Constant", r=0.65)
    output(rough, "ROUGHNESS")

    output(brighten(m, base), "SUBSURFACE_COLOR")
    output(add_backlit_glow(m, base), "EMISSIVE_COLOR")

    lib.recompile_material(m)
    assert ela.save_asset(path), "WING_MEMBRANE: failed to save " + path
    u.log("WING_MEMBRANE_READY " + path)


build_falcon()
build_tail()
build_membrane()
u.log("WING_MATERIALS_READY")