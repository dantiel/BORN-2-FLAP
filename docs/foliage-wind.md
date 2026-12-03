# Foliage wind

`Unreal/Born2Flap/Tools/create_tree_wind.py` authors the saved WPO graphs for
33 foliage, bark, grass, flower and palm materials. Run it after any tool that
rebuilds those material graphs, including the nature importer and meadow tools.

Version 5 multiplies the previous bending amplitudes by **1.5**. It preserves
the atmospheric wind vector, quadratic wind-speed response, gust timing and
ground clamp. Bow shortening is recalculated from the increased bend, rather
than multiplying the old vertical displacement. Bark shares the gain so it
continues to follow its canopy. Existing WetBlade rain droop remains chained.

Palm crown motion now includes a smaller continuous deformation field across
the frond cards: downwind loading, tip-weighted flutter at two frequencies,
and slower lateral rolling. Phases vary spatially and between trees; amplitude
follows wind loading and gust strength. The added response is zero for the
trunk material, near the crown attachment, and in calm air. Duplicate front
and back vertices receive the same displacement. The source asset represents
many small leaflets in alpha textures: those painted leaflets are not separate
meshes or individually articulated joints.

Regenerate with the full Unreal editor (close the running game first because
it can lock material files):

```powershell
& 'V:/UE_5.8/Engine/Binaries/Win64/UnrealEditor-Cmd.exe' 'V:/BORN 2 FLAP/Unreal/Born2Flap/Born2Flap.uproject' '-ExecutePythonScript=V:/BORN 2 FLAP/Unreal/Born2Flap/Tools/create_tree_wind.py' -unattended -nosplash -nullrhi
```

Require `B2F_TREEWIND_READY added=33 skipped=0 missing=0`. A null-RHI save is
not a shader/render check. Run `verify_tree_wind.py` with the same command,
substituting `-RenderOffscreen` for `-nullrhi`. It reloads all 33 materials,
checks their WPO connections, recompiles them, and renders eight deterministic
palm samples: calm at two times, four breeze phases, strong wind, and reversed
wind. Review `.setup/tree-wind-review/report.json`, screenshots and shader
logs. The capture script's time/wind overrides are temporary and never saved.
