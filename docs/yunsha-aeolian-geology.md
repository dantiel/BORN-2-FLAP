# YUNSHA aeolian geology

The revised layout replaces the dense cellular mesa field with 23 widely
spaced sandstone landmark sites. A branching network of low, partly buried
rock beds connects these sites, the five retained summit pillars and the
western grotto mountain. Smaller tributary beds also connect the original
hoodoo groups and narrows buttresses. Wide sand spaces remain between the
high formations.

The sculpted families are broad arches, twin arches sharing an abutment,
narrow rock windows, leaning fins, tafoni-pitted masses, undercut hoodoos and
broad low caprock shelves. Arch openings are actual three-dimensional gaps.
Sheltered pockets, exposed flutes, resistant caps and fractured bedding use
different geometry profiles. The retained rock-face scan adds small bedding
fragments at the bases; the old pillars and grotto mountain share the new
sandstone palette. This is deterministic artistic erosion, not a weather
simulation.

The grotto face previously ended at y=16000 even though its last temple
recess was centred at y=24000. It now extends to y=42000, with the same
approximately two-metre sampling. The northern recess is carved into actual
rock, and new shoulders blend the mountain into the connecting formations.
The existing temples, murals and furnished interiors are preserved.

The southwest crescent-dune sea and Lunya's flat basin remain open.

## Regeneration

The supported `create_yunsha_map.py` includes `yunsha_geology.py`, so full map
regeneration preserves this layer. For an existing map, use the narrower
`refresh_yunsha_geology.py` editor script. It backs up the map under
`Saved/GeologyBackups`, replaces only actors tagged `YunshaGeology`, saves and
reloads, and writes `Saved/YunshaMetrics/geology.json`. It preserves current
architecture, plants, water and original terrain meshes.

```powershell
& 'V:/UE_5.8/Engine/Binaries/Win64/UnrealEditor-Cmd.exe' 'V:/BORN 2 FLAP/Unreal/Born2Flap/Born2Flap.uproject' '-ExecutePythonScript=V:/BORN 2 FLAP/Unreal/Born2Flap/Tools/refresh_yunsha_geology.py' -unattended -nosplash -nullrhi -nosound
```

Use forward slashes in the Python script argument: Unreal interprets the `\r`
in a Windows `\refresh...` path as a carriage return.

The base layer has 115 generated meshes, plus one low tributary bed for each
retained hoodoo/narrows pillar, 34 instances of the retained rock-face scan,
and six cameras. `Saved/YunshaMetrics/geology.json` records the actual count.
The current map has 38 tributary beds: 153 generated geology meshes and 193
tagged actors including scans and cameras. Connecting beds have a subdued
mineral-varnish material; exposed landmarks retain warmer sandstone surfaces.
The grotto mesh is rebuilt separately and backed up beside the previous map.
New sculpted meshes use complex triangle collision. The original native sand
sampler and baked ripple UVs are unchanged. Native wind upwash still samples
the underlying terrain, not these additional rock surfaces.

## Validation

`verify_yunsha_geology.py` checks saved mesh counts, triangle collision,
arch-roof and extended-grotto support, a raised dune, and an unobstructed ray
through the first arch opening. It also verifies camera transforms after
saving/reloading. `Tools/test_yunsha.py --time noon --timeout 900` captures 30
views. Views 24?29 show the sparse western network, a broad arch, the twin
arch, the dune sea, Lunya and the grotto transition.

New static meshes must be built once before setting their LOD build settings.
`create_yunsha_map.py::mesh` now follows this order; setting normal options
before a source LOD exists produces `Invalid LOD index` and leaves defaults.

## Missing wind binding repair

The old `finish_weather_assets.py::ensure_weather_mpc` replaced the entire
vector list with `SunDirection`, deleting `Wind`. This left Lunya water and
ten vegetation/bark materials with invalid collection references and caused
the lake to render as a checkerboard. `yunsha_wind_binding.repair()` restores
the missing vector without replacing existing entries, then rebinds those
known wind nodes and recompiles/saves the materials. Both map generation and
the incremental update invoke this repair. Weather authoring now preserves
unmanaged scalar/vector entries and explicitly retains `Wind`.

## Previous verification

The prior layout passed its collision probes and rendered without material
compilation errors after the wind repair. The runtime suite had two existing
failures: `wind-harp-murals` and `sun-glass-time-response`. Current generation
and validation results are recorded in `Saved/YunshaMetrics` and `Saved/Logs`;
previous screenshots do not establish acceptance of this revised layout.

The revised map has been saved and reloaded. Its dedicated geometry check
passes for all 153 generated meshes, the extended northern grotto roof,
the connecting shoulder and the unchanged raised dune. A 120-metre trace
through the first arch at world elevation 61.09 metres is unobstructed;
the arch crown is about 100.56 metres high at the centre probe.

Final runtime capture: all 30 views were produced, original terrain collision
checks pass, and there are no material compilation failures. The two mural
checks listed above still fail. Selected new images are in
`.setup/yunsha-sculpture-review/` at the repository root. Visual acceptance
remains a design review; these checks do not establish that the user likes
the revised landscape.

## December 1 refinement

Sand ripple families now blend over a 180-metre regional field instead of a
13-metre field. Raised erg meshes use the same photographic sand colour,
solved wind coordinates and ripple normal graph as the underlying terrain.
Their wind UVs are baked with the native sampler, then their own geometry
normals are recomputed so the dune shapes retain their shading.
The dune toes also flatten smoothly through their lowest 3.5 metres of
relief, ending just 1 cm below the base terrain instead of cutting through
it at a 90 cm offset.

Ordinary Mist spires are 35% shorter above their bases. Existing summit trees
move down with them; a version tag prevents repeated scaling. The five
temple-bearing Gilded Peaks retain their exceptional height. New arches are
28% lower and 18% narrower; fins are 32% lower and weathered hoodoos 26% lower.
The first grotto arch retains an extra 12 metres of rise to leave room above
its shoulder; its tested flight opening spans at least 17.5 vertical metres.
The low connecting beds, grotto mountain and Lunya basin remain in place.

Three broad spire crowns now carry small destinations: Wind Harp, Sun Dial
and Stone Refuge. Each has interrupted circular paving and an open approach.
Trees are kept out of an 8.5-metre landing radius. These are visible landscape
POIs; the harp is sculptural and does not add a new audio/gameplay system.

`yunsha_summits.py` owns summit selection, structures, vegetation clearance
and the idempotent saved-map height migration. The full map generator authors
the lower heights directly. Run `refresh_yunsha_geology.py`, then
`repair_yunsha_sand.py`, then `verify_yunsha_geology.py` in the full editor.
The revised layer contains 159 meshes, including six summit structure meshes.
`capture_yunsha_summits.py` renders the three destinations and three landscape
views and checks collision beneath each landing area. Its report and images
are written to `.setup/yunsha-summit-review/`.
The legacy spire migration also rebuilds their collision data.
`finalize_yunsha_summits.py` can repair that data and rebuild just the first
arch and dune toes without regenerating the rest of the map.
