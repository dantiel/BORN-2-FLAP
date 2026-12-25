"""Build M_Sandstone (and any other scan-derived material) in UE.

Runs INSIDE the UnrealEditor-Cmd Python interpreter (like the regen scripts).
It reuses world_surface.triplanar_material, so a scan prepared by
prepare_scan_assets.py lands exactly where asphalt/concrete/rocky_meadow do:

    python prepare_scan_assets.py --src <megascans export> --name sandstone
    # then inside UE Python:
    import build_sandstone_material; build_sandstone_material.main()

Add more scan materials by extending MATERIALS below.
"""
import world_surface as ws

MATERIALS = [
    # (name, /Game path, tint, tile metres, normal_amt, rough_min,
    #  macro_scale cm, macro_amt)
    dict(name="sandstone",
         path="/Game/WorldSurface/Materials/M_Sandstone",
         tint=(0.90, 0.82, 0.68),
         metres=2.0,
         normal_amt=0.65,
         rough_min=0.5,
         macro_scale=4000.0,
         macro_amt=0.10),
]


def main():
    for m in MATERIALS:
        ws.triplanar_material(
            m["path"], m["name"],
            tint=m["tint"],
            metres=m["metres"],
            normal_amt=m["normal_amt"],
            rough_min=m["rough_min"],
            joint_size=0.0, joint_depth=0.0,
            macro_scale=m["macro_scale"], macro_amt=m["macro_amt"],
        )
        print("SANDSTONE_MATERIAL_SAVED", m["path"])


if __name__ == "__main__":
    main()
