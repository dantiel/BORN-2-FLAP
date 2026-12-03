# Shiomori GPU water and secondary foam

The desktop system is `/Game/Shiomori/Fluid/NS_ShiomoriFluidWater`. Its Niagara shallow-water grid transports a secondary foam concentration and separate foam/spray particles. The visible ocean remains Gerstner-based, with a curling surf mesh. This is not a volumetric overturning-fluid solver.

## Connected foam revision

The previous particle-only implementation was rejected visually: its five-lobed outline and Voronoi walls read as snowflakes, and broad nearshore emission did not track the curl. Do not restore that material as the finished foam.

- `Tools/surf_profile.hlsl` is shared by the visible curl, breaking source and particle surface projection. Runtime `User.SurfTime` uses the same world clock as the ocean MPC.
- Emit from the moving lip. Velocity curl and compression add turbulent emission behind it. The wave paddle uses the same crest phase.
- `WaterGrid.Foam` carries continuous concentration. Semi-Lagrangian transport, limited neighbour mixing, expansion/compression and decay let adjacent emissions merge and thin. Foam moves shoreward more slowly after the lip passes, leaving a trailing wake.
- `FoamFlowX/Y` feed particle transport too. Surface particles project onto the shared curling profile plus Gerstner height, not only the flat underlying ocean.
- `foam_film_material.py` renders the concentration on both `/Game/Shiomori/Materials/M_Water` and `/Game/Weather/M_BreakingSurf`. This is live simulation data, with no repeating foam texture. The curling mesh's visibility mask must gate foam too, or the disabled legacy wash sheet becomes visible again.
- `M_FluidFoam` uses small smooth turbulent fragments, with no polygon outline or Voronoi walls. These provide breakup alongside the connected film, rather than carrying all visible coverage.
- The film must read the **actual** `Module.Emitter.SimGridRT` assignment interface, bound to `User.SurfRenderTarget`. Editing an unused graph input default leaves the material reading an empty texture while internal GPU readbacks misleadingly show a healthy foam field.

## Causes of the missing foam

- Adding an emitter handle does **not** insert its calls into the system spawn/update graphs. The original secondary emitter was absent from the compiled CPU system program.
- Grid readers were blank. Editing compiled data-interface caches did not survive recompilation; the repair must be made in the authored graph.
- Emission-stage dispatch uses `Emitter.VelocityReader`. Replacing all module inputs with separate readers removes that shared interface from GPU code and leaves the dispatch binding unusable. Velocity and water modules must retain shared emitter readers.
- `SimRes` was zero, making the secondary sampler reject the entire grid. Sampling, emission multipliers and inherited fluid velocity also needed explicit configuration.
- The secondary particle template had upward gravity and could immediately lose stationary particles. Surface foam and airborne spray need separate behavior.
- The primary template had a flat bottom and no incoming wave source. The runtime patch must be positioned before activation, with matching world transforms for both secondary emitters.
- The water integrator advances 1/60 second per tick. The entire Niagara system now substeps at that interval so it does not slow down with rendering frame rate.
- Versioned module calls may select an older graph than `GetLatestSource()`. Edit `GetFunctionScriptSource()` on the call; otherwise changes can save without ever appearing in compiled GPU code.
- Material RGB and alpha outputs are separate. A custom shader reading `.a` from the default three-component particle-color output fails on SM6 and renders the default material. Use the `A` output explicitly.

## Rebuild and save

Close the running game before saving these assets; the package can be locked by that process. Build only the Unreal editor target, without rebuilding the flight-physics DLL.

Use the engine identified by the project: `V:/UE_5.8/UE_5.8` (5.8.4), not the separate 5.8.2 installation at `V:/UE_5.8`.

1. Run both `Tools/repair_coastal_wave_materials.py` and `Tools/repair_fluid_foam_material.py` through Unreal's `-ExecutePythonScript` with the graphics renderer enabled. Check the Python completion marker and shader compiler log. A null-RHI save is not proof of material validity.
2. Run `UnrealEditor-Cmd.exe Born2Flap.uproject -run=Born2FlapFluidWaterFix -configurecoast -fixfoam -dumphlsl -unattended -nosplash -nullrhi`.
3. Reopen with the same commandlet without mutation flags. Verify every reader points at `ShallowWaterEmitter` and its appropriate `VelocityGrid`, `WaterGrid` or `GridCollection`.
4. Inspect `Saved/FluidCPU_SystemUpdateScript.hlsl`: both secondary emitter calls must exist. In the GPU script, the shared velocity reader must remain present because it supplies the emission-stage dispatch.
5. Launch SHIOMORI with `-game -B2FLevel=Shiomori -B2FFluidReview -RenderOffscreen`. Review screenshots, particle counts and GPU texture readbacks. Search for `Failed to compile`, `error:`, invalid grid readers and `FLUID_REVIEW` markers, rather than relying only on process exit status.

The repair authoring code lives in `Born2FlapFluidWaterFix.cpp` and `Born2FlapSurfFluidGraph.inl`. Engine template assets are not modified. Runtime positioning and diagnostics live in `Water/Born2FlapFluidWater.cpp`. The GPU-WPO curling surf remains visible on desktop too; its legacy wash and anchored particle emitters are the mobile/disabled-fluid fallback.

## Validation status

The earlier particle-only screenshots are not visual acceptance. The connected revision is being checked with close views two seconds apart, to show whether foam follows the curl and leaves a connected wake. Latest build/asset/runtime evidence is recorded below after the render check.
