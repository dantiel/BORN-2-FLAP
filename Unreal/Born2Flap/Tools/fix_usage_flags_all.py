"""Set the correct material usage flags (UE5 property names, no 'b_' prefix):
- Material: used_with_skeletal_mesh / used_with_morph_targets
- MaterialInstanceConstant: resolve parent Material and set the flag there.
Idempotent."""
import unreal as u

LIB = u.EditorAssetLibrary

checked = fixed = 0


def set_flag(mat, prop):
    global fixed
    try:
        cur = mat.get_editor_property(prop)
        if cur is not True:
            mat.set_editor_property(prop, True)
            fixed += 1
    except Exception:
        pass


def handle(asset):
    global checked
    checked += 1
    if asset is None:
        return
    cn = str(asset.get_class().get_name())
    if cn == "Material":
        set_flag(asset, "used_with_skeletal_mesh")
        set_flag(asset, "used_with_morph_targets")
        LIB.save_asset(asset.get_path_name())
    elif cn == "MaterialInstanceConstant":
        try:
            parent = asset.get_editor_property("parent")
        except Exception:
            parent = None
        if parent is not None:
            handle(parent)
            LIB.save_asset(parent.get_path_name())


bases = LIB.list_assets("/Game/Actor", recursive=False, include_folder=True)
seen = set()
for b in bases:
    mdir = b + "/Materials"
    if not LIB.does_directory_exist(mdir):
        continue
    for p in LIB.list_assets(mdir, recursive=False, include_folder=False):
        if p in seen:
            continue
        seen.add(p)
        handle(u.load_asset(p))

print("USAGE_FLAGS_FIXED checked=%d fixed=%d" % (checked, fixed))
u.SystemLibrary.execute_console_command(None, "quit")