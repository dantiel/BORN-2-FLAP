# Shiomori GPU water and secondary foam

The desktop system is `/Game/Shiomori/Fluid/NS_ShiomoriFluidWater`. Its Niagara shallow-water grid transports a secondary foam concentration and separate foam/spray particles. The visible ocean remains Gerstner-based, with a curling surf mesh. This is not a volumetric overturning-fluid solver.

## Connected foam revision

The previous particle-only implementation was rejected visually: its five-lobed outline and Voronoi walls read as snowflakes, and broad nearshore emission did not track the curl. Do not restore that material as the finished foam.

- `Tools/surf_profile.hlsl` is shared by the visible curl, breaking source and particle surface projection. Runtime `User.SurfTime` uses the same world clock as the ocean MPC.
- Emit from the moving lip. Velocity curl and compression add turbulent emission behind it. The wave paddle uses the same crest phase.
- `WaterGrid.Foam` carries continuous concentration. Semi-Lagrangian transport, limited neighbour mixing, expansion/compression and decay let adjacent emissions merge and thin. Foam moves shoreward more slowly after the lip passes, leaving a trailing wake.
- `FoamFlowX/Y` feed particle transport too. Surface particles project onto the shared curling profile plus Gerstner height, not only the flat underlying ocean.
- `FoamCoordX/Y` advect material coordinates alongside concentration. Two intersecting, warped contour families form a branching network; density controls strand width and visibility. This lets foam holes stretch with transport and the network expand or contract. The render target now carries coordinates in R/G and concentration in B, rather than height/depth in R/G. Update the stage parameter-map values for these coordinates; direct grid writes alone are overwritten by the stage footer when the same attributes are read into the RT. A 0.7-second material-strain relaxation prevents accumulated collapse into long parallel streaks.
- `foam_film_material.py` renders the concentration on both `/Game/Shiomori/Materials/M_Water` and `/Game/Weather/M_BreakingSurf`. This is live simulation data, with no repeating foam texture. The curling mesh's visibility mask must gate foam too, or the disabled legacy wash sheet becomes visible again.
- Surface-foam sprite rendering is disabled: isolated fragments still read as medusas even after removing their polygon outline. The visible surface foam is the continuous film; `FoamSpray` alone retains particle rendering. The fixed crest-white pattern is disabled while fluid foam is active.
- The film must read the **actual** `Module.Emitter.SimGridRT` assignment interface, bound to `User.SurfRenderTarget`. Editing an unused graph input default leaves the material reading an empty texture while internal GPU readbacks misleadingly show a healthy foam field. The parameter type must be `FNiagaraTypeDefinition::GetUTextureRenderTargetDef()`, matching `SetVariableTextureRenderTarget`; a derived `UTextureRenderTarget2D` parameter is a different Niagara variable and stays unbound.

## Dense breaking lip and trailing network

The 2026-12-04 lip refinement adds `FreshFoam`, transported with the concentration and decaying over 0.55 seconds. Its source is the shared curling-lip profile. Render-target alpha now carries freshness; R/G remain transported coordinates and B remains total concentration. Freshness fills the network gaps with dense aerated foam at the lip, then blends back into strands as the foam spreads. A lip-local concentration floor ensures newly generated foam is dense immediately.

`FoamSpray` now samples `CrestEmission`, rather than the broad turbulence source, and launches from the sampled `LipHeight`. Its emission multiplier is 0.24. Surface-foam sprites remain disabled, so this does not restore the isolated blob appearance.

Validation: `build39.txt` passed; `coast-config30.log` compiled and saved the Niagara asset; `connected-material7.log` baked the materials without shader failures. `runtime19.log` completed the fresh 58-second check without shader/Niagara errors. Close frames `Saved/FoamLipDense_35s.png` and `Saved/FoamLipDense_37s.png` show the dense lip transitioning into the network; GPU diagnostics confirm active spray and an evolving freshness channel.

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

## Startup integration

The wind compute shader added during this work requires `Born2Flap` to load at `PostConfigInit`. It uses the project-owned `/Born2Flap` shader mapping; attempting to register `/Project` again conflicts with Unreal 5.8.4. The volume target must also set `bSupportsUAV=true` before `Init`, or the first dispatch asserts. These are startup/resource fixes, not changes to the wind solver. `Tools/play.ps1` now reads the project engine association instead of overriding it with the older installation, which repeatedly contaminated the shared PCH.

## Validation status

Verified on 2026-12-04:

- Native target build passed (`.setup/fluid-repair/build38.txt`). The mixed-engine PCH was rebuilt earlier in `build34.txt`.
- Niagara authoring, compilation and save passed (`coast-config29.log`).
- Material bake with renderer enabled passed with no material compiler failures (`connected-material5.log`).
- Fresh SHIOMORI runtime completed its 58-second check without shader/Niagara errors (`runtime18.log`). The RT's transported coordinates are nonzero and span the simulation domain; concentration is finite and evolving.
- Inspected close views two seconds apart: `Saved/FoamNetwork_35s.png` and `Saved/FoamNetwork_37s.png`. Foam forms connected irregular strands on the curling surface and a trailing network on the water. Isolated surface-sprite medusas are gone; the earlier excessive straight streaking is substantially reduced.
- PowerShell parsed the updated launcher without errors. The launcher was not executed during verification, because it also rebuilds the flight-physics backend.

This validates the connected foam revision; the underlying curling-water geometry remains parametric, not a fully volumetric fluid solver. User visual acceptance is still separate from the build and runtime checks.

## Continuous water and spray repair (2026-12-04)

The curl previously used an unlit dark teal shader while M_Water was lit bright teal. `repair_coastal_wave_materials.py` now recursively copies the actual ocean shading inputs (including weather, exposure and normal dependencies) into the curling material. WPO remains the shared curl profile. Foam is unwrapped before copying and attached once with the curl coverage mask. The curl interior has full coverage; only the joins fade. The main and curling water also limit nearshore troughs against the analytic beach slope, leaving a water column instead of exposing seabed triangles. This limit assumes the procedural beach bathymetry; arbitrary raised terrain still needs separate shoreline treatment.

Fresh foam now has several scales of transported density/shading variation while retaining dense coverage. Airborne sprites are 22 cm, launch 20 cm above the sampled lip and receive an upward, shoreward normal impulse. Their component renders at priority -5, after the curling water (-10), before bird membranes (0). The earlier shared priority could bury airborne particles behind the translucent water.

Coastal rock contacts must be processed before Surf::Tick returns for the active fluid path. Otherwise the surf skips them while the director deliberately skips the same nearshore rocks. Dynamically allocated pooled rock Niagara components must call RegisterComponent after AddInstanceComponent, before activation. Both errors are repaired.

Builds 40-42 succeeded. Material bake 9 and Niagara configuration 32 saved successfully. Runtime 20 and 21 completed and their close views were inspected; matching water shading improved continuity, but airborne spray remained visually weak before the sort-priority correction. Do not equate particle counts with visible spray. The final sort-priority revision is checked separately in runtime22. Rock-impact appearance still needs a dedicated rock-contact camera check.

Follow-up: runtime22 completed and its close view no longer showed the exposed sand triangle visible in runtime21. Airborne spray still looked too surface-bound, so its owned UpdateParticles module now integrates ballistic motion and kills descending particles at re-entry instead of converting them into rendered red-phase surface dots. Build43 and configuration33 succeeded. The build's optional trace write reported C: full; runtime23 subsequently failed creating shader transfer files on C:, before gameplay. For later checks TEMP/TMP and UE-LocalDataCachePath were redirected to `.setup/fluid-repair` on V: for the process only.

The user's report of incorrect texture/glitching at wave onset prompted a further normal correction: the copied ocean normal is blended into the displaced curl's derivative normal, preserving gentle micro-ripples. An ocean height-field normal alone cannot shade an overturning curl. Material bake10 passed with RHI enabled; runtime24 tests this revision with the ballistic spray.

Runtime24 completed and airborne spray was visibly present above the breaking lip in the 37-second close view. Derivative normals exposed the mesh's triangle facets, so bake11 replaces them with finite differences of the shared parametric surf profile, including the shoreline tangent and ocean slope. This keeps normals smooth across triangles and aligned to the actual curve. Runtime25 is the final visual check for that correction. The first review capture can contain the startup map overlay; use the later overview and close views for acceptance.

Bake12 constrains the reflection normal to the ocean's upper hemisphere at the curled underside, avoiding the dark grazing-reflection artifacts seen in runtime25. This is a shading constraint, not a change to the curl geometry or fluid transport. Both material compilation and save succeeded. Runtime26 checks the final material revision. Full motion/rock-impact acceptance remains separate from the sampled shore views.

Runtime26 completed normally; inspected the saved close view `Saved/WaterContinuity_Review26.png`. The earlier faceted dark patches are reduced, water shading is consistent and airborne spray is visible above the rear breaker. A thin dark grazing edge remains on portions of the lip; sampled images do not prove all temporal overlap/flicker is eliminated. Rock bursts are repaired in code but have not yet been visually accepted at a dedicated contact camera.

## Transparent run-up and wet-sand history (2026-12-04)

The full-coverage opacity introduced during the continuity repair made thin wash look solid. The curl now uses optical-depth opacity (low for a thin film, higher for deep water), while transported foam retains its independent white coverage. Geometry coverage and optical opacity are separate, so clear water does not suppress foam.

`surf_profile.hlsl` now owns `Runup`, `Ground`, and `WetHistory`. In the final phase the curl blends into a low sheet following the analytic beach height, reaches roughly 12 m inland, slows, and retreats. Its front and tail feather instead of ending in a tall opaque wall. Existing curl geometry is reused; no additional overlapping water mesh is enabled.

The secondary foam stage uses the same Runup front to seed shoreward foam and carry it through the swash; its old offshore-only wet mask no longer kills foam at the shoreline. The film remains a transported connected network, not a row of particle stamps.

`swash_wetness.py` patches the existing wetness expression in M_Sand, M_WetSand, M_EastShore and M_Headland without rebuilding their authored textures or mesh assets. It samples recent inundation from the same deterministic front (12 s history, 18 s drying decay), with a soft capillary edge and ground-height guard. Existing albedo darkening and roughness reduction now cover the actual wave reach and linger after retreat. This is reconstructed moisture history for the procedural wave train, not a new soil-fluid solver. `sand_surface.py` applies the same patch during future material generation. The patch is idempotent.

Validation: build44, coast-config34 and renderer-enabled material13 succeeded, including four saved sand materials. runtime27 failed before review in born2flap_math.dll during FBorn2FlapMathBridge::Load; no MathCore changes were made. Use SHIOMORI?SpectatorOnly=1 for the isolated shoreline review (runtime28).

runtime28 completed successfully in spectator mode. The 37 s close view shows the wave flattened into a shoreward foam sheet with the sand visible through its water; the 35 s view shows damp ground extending past the retreating water. Wet material refinement14 lowers saturated roughness to approximately 0.24, reduces wet grain-normal strength to 32%, and darkens the existing wet tint by a further 16%. Dry material response is unchanged. All four sand materials compiled and saved; code-level checks confirm both wetness/history and response patches are idempotent. Runtime29 checks the final wet-sand response.

Final visual check: runtime29 completed normally. Inspected and preserved `Saved/WetSandTrail_Review29.png` (35 s) and `Saved/TransparentRunup_Review29.png` (37 s). The retreat leaves a dark, smoother damp band with a soft dry boundary; the following flat run-up carries connected foam across visible sand. No water-material compiler failures were reported. Normal flight startup still needs the independent math-DLL crash resolved; these views were validated using the engine spectator option.

## Sea animation cadence, overlap and rendering cost (2026-12-05)

The user clarified that camera movement stays smooth while the sea jumps. Treat this separately from overall GPU load. `water_render_clock.py` now replaces material-collection WaveTime inputs with Unreal's unperiodic, pause-aware game-time expression in ocean, curling surf, spray and sand. Animation no longer depends on CPU material-collection pushes. The director still publishes WaveTime for consumers, pushes phase-sensitive direction/amplitude/sea-state/break-strength every frame, and eases atmospheric speed samples over 1.5 s so new samples do not instantaneously reshape the swell. CPU and rendered animation use the same world-game timeline.

Runup lasts 2900/640 seconds instead of 1300/640 seconds, with 32% allocated to arrival and 68% to retreat. It stays flat and visible across the offshore phase wrap. Incoming wash fades out an older receding sheet where they overlap. M_Water feathers its fixed shoreline and reduces coverage under the moving wash; its foam respects the same coverage mask. These are explicit handoffs between existing ocean/curl surfaces, not added water meshes. Shoreward foam source concentration and network strand thickness were increased.

Performance changes: reconstruct moisture from the three most recent analytic run-up peaks instead of sixty per-pixel history samples; cache ocean/curl MIDs and update RT bindings only when their patch/enabled state changes; interpolate smooth curve normals from vertices; skip foam noise in empty/out-of-domain pixels; replace sine-based foam hashes with integer mixing; skip curl-projection searches for airborne green-phase spray.

Profiling evidence is in `.setup/fluid-repair/water-before.csv`, `water-after.csv`, `water-normal-game.csv`, `water-4k.csv`, and `water-4k-fast.csv`. At 1280x720, frames 300-1199: before-material-update median/p95 frame time 20.60/24.30 ms; after 19.39/21.33 ms. Normal-game-path median/p95 was 20.25/29.68 ms. These are scoped captures, not universal FPS claims. Concurrent menu/game instances and changing GPU memory pressure complicated 4K checks. runtime34 ignored requested dimensions and remained 720p; only runtime35 onward with -ForceRes -windowed and `r.SetRes 3840x2160w` actually captured 3840x2160. runtime36's early 4K samples had 179.92 ms median GPU time; runtime37 after further shader optimization had 39.78 ms (early frames 30-99, with different contention, so not a controlled speedup claim). A GPU pass breakdown is in runtime37. Normal game startup succeeded in these later runs.

Build49 succeeded after a reopened standalone game locked the link in build48. Material18 saved the renderer-clock revision and all four sand materials. Niagara configuration35 saved the longer retreat/denser foam. Runtime39 is the final normal-game 4K verification. The user-reported sea-only stepping requires motion acceptance beyond isolated frame timings.

Final verification and correction: runtime39 completed normally at confirmed 3840x2160. Warm CSV frames 300-599: frame median/p95 40.70/44.03 ms; GPU 39.79/42.75 ms. These are measurements of this capture, not a 60 FPS claim. Boot CSV profiling changes Unreal's Saved root to LocalAppData/UnrealEngine/5.8/Saved. Earlier post-runtime29 image inspections using the project Saved folder were stale; use the actual runtime39 file copied to `Saved/ShoreWash_Final39_4k.png` instead. Review screenshots now explicitly target ProjectDir/Saved to prevent this verification mistake recurring.

The sea-only symptom was tested separately: `-B2FFluidReview -B2FSeaMotion` fixes the camera over the main ocean (no curling surf) and records 16 captures at approximately 0.15 s intervals. Build51 succeeded and runtime41 completed; every consecutive image changed (mean RGB differences 1.57-3.59/255), and inspected first/last frames show the main surface advancing. `Saved/MainSeaMotion.gif` uses the logged game-time intervals; `.setup/fluid-repair/main-sea-motion.json` stores timestamps and image deltas. This short run did not reproduce a one-second hold after the renderer-clock change. It cannot rule out every intermittent stall or prove geometry motion solely from image differences. The continuous main-water clock, eased atmospheric spectrum, denser shore foam, longer retreat and surface handoffs are saved in the current assets/build.


## Invisible wave reuse and softer retreat foam (2026-12-05)

The retiring wash remained visible while its flattening factor interpolated the mesh back offshore. That moved a sheet underneath the other waves during slot reuse. In `surf_profile.hlsl`, keep the outgoing geometry flat through phase wrap, fade Runup coverage to zero by phase 1426, reset geometry at phase 1600, and only fade incoming coverage in over phases 1800-2200. `repair_coastal_wave_materials.py` uses this shared Coverage function for surface alpha. At the reset, the alongshore phase variation of +/-160 lies wholly within the invisible interval (1440-1760 inside 1426-1800); this also hides triangles spanning columns on either side of reset. Do not restore an offshore interpolation while the retiring surface is visible.

Reduce swash foam injection, especially during retreat, its density floor and fresh contribution. Narrow the transported network strands and reduce churn coverage. Cap offshore return transport at 220 cm/s instead of 700 cm/s; keep the existing slow run-up retreat timing and dense breaker source.

Verification: build52 succeeded; coast-config36 saved the Niagara revision; connected-material19 saved the material revision. Runtime42 completed through the normal game path using B2FFluidReview/B2FResetMotion. Sixteen captures span game time 8.0148-11.7548 s, including the wave-1 reset around 9.375 s. Inspected frames before, around and after reset show no obvious offshore-sweeping sheet in this sampled view. This is a bounded visual check, not proof against all overlaps at every camera/phase. The review mode currently writes SeaMotion filenames; those runtime42 frames were copied to Saved/ResetMotion_00.png through ResetMotion_15.png and assembled with logged timing as Saved/WaveResetMotion.gif. MainSeaMotion.gif preserves the earlier separate main-ocean test.
