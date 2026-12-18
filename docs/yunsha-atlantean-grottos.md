# Yunsha: the Atlantean cliff society

This is fictional world history: a civilization roughly 20,000 years old whose forms anticipate Greek and Egyptian architecture. The architectural hierarchy is an open flight forum, five differently proportioned sanctuaries and 38 smaller homes. Weathered sandstone unifies the rock, columns, portals, pylons and statues; the authored mosaic provides the forum's coloured centre.

## Layout and repair

`yunsha_escarpment.py` reserves the large recesses before distributing dwellings. Vaults have broad jambs, organic shoulders and level thresholds, with at least twelve metres of crown above their nominal ceilings. Individual landing shelves provide collision surfaces. The forum is a roughly 98 m disc, with a clear eastern approach, a rear crescent of six columns and paired 26 m Icarus sculptures. Its mosaic is 31 m across. Temples vary from 48 to 80 m across; dwelling mouths retain the previous 11-21 m range. No temple or statue is placed in the middle of the landing disc. The paired sculptures and central caduceus have unobstructed sightlines between the columns.

The previous `imported()` helper required exactly one StaticMesh in each folder. Several curated scenes contain multiple mesh nodes, causing an assertion and skipping the entire architectural dressing pass. `assemble_yunsha_atlantean.py` bakes node transforms and inverse-transpose normals into one multi-material mesh, retaining UVs and the mosaic materials. The new retained imports live in `/Game/WorldAssets/Yunsha/AtlanteanAssembled`. Source imports are preserved. `imported()` prefers the assembled folder when present.

## Regeneration

1. Run `python Unreal/Born2Flap/Tools/assemble_yunsha_atlantean.py` when preparing the six multipart source scenes.
2. With the saved map free of editing sessions, run Unreal 5.8.4 with `-ExecutePythonScript=.../Tools/refresh_yunsha_atlantean.py -nullrhi -unattended -nosplash`. It backs up the map, generated meshes and materials, preflights assets, replaces only the escarpment/dressing layers, and saves/reloads the map. Require `YUNSHA_ATLANTEAN_SAVED_RELOADED`.
3. Run `capture_yunsha_atlantean.py` through the same editor executable for six rendered views and a forum landing collision probe. Require a fresh `Saved/AtlanteanReview/report.json` and inspect the actual images.

Use the supported static-mesh map. Do not run `create_yunsha_mp_map.py`. No MathCore or flight-code rebuild is required.

## Retained source attribution

These entries preserve the downloaded source manifest's authors and licence labels. Assembled derivatives inherit their source terms. No new model purchase or download was necessary. Reference thumbnails were retrieved for orientation checks.

| Asset | Author | Recorded licence | Source |
|---|---|---|---|
| spiral_column | assetfactory | Free Standard | [Sketchfab](https://sketchfab.com/3d-models/spiral_column-78388af8b6d64214abfed81ccdce3260) |
| columns_library | TotorLeJaune | CC Attribution | [Sketchfab](https://sketchfab.com/3d-models/columns_library-c0393908ae8243bfac1ae331e6156cb1) |
| forum_mosaic | llenna.jd | CC Attribution | [Sketchfab](https://sketchfab.com/3d-models/forum_mosaic-655127f543214ce49a1308cec5a6cc62) |
| arch_temple | chuckcg | CC Attribution | [Sketchfab](https://sketchfab.com/3d-models/arch_temple-38b5572e58fb40fca8c0d38f8e1192c5) |
| cornice | assetfactory | Free Standard | [Sketchfab](https://sketchfab.com/3d-models/cornice-d86bd4dcdcbf427e888cc6a0c1d75db5) |
| icarus | 23janusz23 | CC Attribution | [Sketchfab](https://sketchfab.com/3d-models/icarus-1631f23da8ba4762a941c177cd81eeca) |
| hermes | trelab | CC Attribution | [Sketchfab](https://sketchfab.com/3d-models/hermes-a334f79862e34fb98ae5f7b4e2910f76) |
| carved_door | martin.constable | CC Attribution | [Sketchfab](https://sketchfab.com/3d-models/carved_door-396d615c7e734b19843f384b638c13ea) |
| stone_arch | Zakhar Tsaregorodtsev | CC Attribution | [Sketchfab](https://sketchfab.com/3d-models/stone_arch-b808c07996554359bb512effc0decf44) |
| greek_altar | KillianHzr | CC Attribution | [Sketchfab](https://sketchfab.com/3d-models/greek_altar-a95da6a647c246e7a6f3b51ec11904b4) |
| greek_wall (faint texture only) | assetfactory | Free Standard | [Sketchfab](https://sketchfab.com/3d-models/greek_wall-dfca0499f3ea421d8fa513cf7e691001) |

The first rendered review caught inward pylon triangles and oversized cornice heights. Winding is corrected and cornice vertical scale is 30% of its width-derived scale. The rear forum crown is supported by a complete arch. Hermes is a caduceus emblem, not a human statue; its Z-up source is corrected to an upright relief. The canonical first dwelling keeps its flight passage at Z=6500 cm with its new floor below it.

Rebuild geometry with `-nullrhi`: rebuilding an already rendered BronzeMountain mesh triggered `FRenderResource was deleted without being released first` in the RHI-enabled generation session. Rendering and collision checks run separately with RHI enabled. The successful refresh backs up and saves/reloads the map; it does not rely on the crashed session's changes.

## Saved verification, 2026-12-06

`atlantean-refresh5.log` reports a saved/reloaded map with 115 architectural actors, 38 homes, five sanctuaries and one forum. The assembled six-model content folder is approximately 46 MB on disk; original sources are retained rather than duplicated at every placement. Generated/imported Content is ignored by this repository, so reproduce it using the scripts and retained source files.

`atlantean-review3.log` and `Saved/AtlanteanReview/report.json` record six fresh 1600x900 captures and passed checks for forum landing collision, clear eastern forum approach, canonical dwelling entry, dwelling rear wall and dwelling floor. Inspected the final forum view and earlier temple correction views. No material compilation failures were reported in the final capture log. This is an editor render and targeted collision check; it is not a full ornithopter playthrough or an FPS benchmark. Final screenshots are in `Saved/AtlanteanReview`, especially `02-flight-forum.png`, `03-forum-approach.png` and `05-temple.png`.


## Rock-cut facade and canyon podium revision

The user correctly identified the Icarus backs facing the arrival route. Their placement yaw is now -90 degrees (previously +90); verify faces, clothing fronts and chests from the eastern approach, not merely a silhouette. `08-icarus-face.png` provides a dedicated orientation view.

The five sanctuaries now use two connected architectural storeys: engaged columns, deep stone piers continuous into the cliff, paired cornice courses, smaller upper pilasters, central niches and triangular crowns. The compositional reference is Petra's rock-cut elevations with portico columns and upper pediments ([Archnet, Khaznat al-Firawn](https://www.archnet.org/sites/10364)); this remains the fictional Atlantean setting. Forum columns now have rock backings and cornices joining their actual positions, with the axial approach kept open.

Civic podiums extend below the sampled terrain and root westward into the mountain. Dwelling shelves use substantial retreating rock roots. Multi-scale erosion varies the supporting mass, while the top remains usable for landing. Cave placement reserves the full height of the civic foundations, including lower ground, so no home is hidden behind a podium. The subsequent open-terrace revision reserves their entire vertical strips to the skyline, preventing detached upper ledges. The escarpment uses broad bays, bedding offsets and narrow joints instead of uniformly fine melted relief. Existing talus now shares the same sandstone material.

For procedural meshes, duplicate the top rim vertices before generating the rock sides: shared top/side normal fans caused dark triplanar streaks across otherwise flat floors. Worn masonry edges displace all coincident face vertices identically, preserving a closed solid. These rules should be retained when regenerating.


Final verification of this revision: `atlantean-refresh8.log` saved and reloaded 200 architectural actors. `atlantean-review5.log` produced eight fresh captures and passed the forum landing, clear approach, canonical grotto mouth, rear-wall and floor checks. Final podium and temple views confirm the flat-top shading repair; the Icarus close-up confirms the outward-facing figure. The new broad rock foundations and matching sandstone talus are visible in `07-rock-podium.png`. No material compilation failures appeared in that capture log. Full flight playthrough and performance benchmarking were not part of this visual/collision check.


## Open canyon terraces and elevated rear altar

The next user correction replaces the civic cave/platform concept: temple and forum floors are now terrain benches rather than projecting discs or isolated podiums. `natural_bench()` builds a continuous XY heightfield with a flat forecourt inside the former cliff line, irregular shoulders, and a long descending foothill apron. The small dwelling grottoes remain roofed. Civic cuts extend from floor to skyline, so no cave ceiling hangs above their architecture.

The forum cut is now 200 m wide and 140 m deep, with about 172 m of usable plateau width before the terrain shoulders. The southern neighbouring sanctuary shifts to Y=-24000 to preserve separation. The mosaic centre sits 65 m behind the original cliff face; its vertical scale is 2.5% and its bottom clears the bench by 1.6 cm, leaving only a few centimetres of relief above the ground. The first buried version hid parts of the pattern; the small clearance preserves the full mosaic without a raised rim.

The Icarus figures sit farther back at 76% of the forum depth, Y offsets +/-42 m, and are raised 19.05 m above the forum floor on narrow altar spurs. Rear piers and cornices sit behind the wings, not across them. Sampling the conservative statue bounding boxes against the cliff profile gave minimum clearances of 27.86 m and 26.25 m. This is a geometric envelope check, to be paired with the dedicated rendered statue view.


## Steep mesas and embedded Icarus reliefs

The long smooth terrain aprons read as sand slopes. The latest profile instead uses 85% of the elevation change in a narrow 12.5 m frontal transition, with a small widening talus toe. Side shoulders use the same steep-wall/low-toe hierarchy. The heightfield is monotone across each front profile, so the top cannot overhang its supporting rock. Civic tops still connect into the canyon rather than becoming separate slabs.

The freestanding Icarus supports are removed. Each figure is now 42 m above the forum floor, flattened to 45% of its original depth and partially embedded in a continuous sandstone relief surface. That surface blends into the actual cliff profile around every edge and supports the body and wings. The earlier full-air bounding-box clearance test no longer applies: embedding is now intentional for a carved relief. Faces and the forward feather details must remain visible in the close-up.

Both forum sides now contain three carved gallery bays with engaged Ionic columns, niches and connected cornice courses. Deep masonry backs extend into the canyon rock, while the central approach and mosaic remain open. The 38 living grottoes are redistributed across intact cliff; their packing is validated before any actors are removed during refresh.


## Rounded outcrop and relief conforming to original wind-shaped rock

The user rejected the square backing masses and side-gallery blocks. These are removed. The mesa now uses a rounded elliptical frontal lobe, a steep radial wall and a small supporting toe, with its western half continuing into the mountain. The forum floor is raised by 10 m (Z=5410 cm). Side architecture consists of smaller engaged columns, niches and connecting cornices placed along the existing canyon shoulders, with no added masonry boxes.

There is no Icarus canvas mesh in the final design. `prepare_yunsha_reliefs.py` prepares the retained source geometry (42,354 vertices, 57,666 triangles after adaptive refinement, about 1.2 MB compressed) using UE-compatible axis conversion `(glTF X, glTF Z, glTF Y)` and reversed winding for the reflected coordinate frame. Run it with the ordinary Python interpreter before the refresh. Unreal needs only built-in gzip/json to read the result.

For each sculpture vertex, its Y/Z position preserves the original flight pose while X follows the actual triangulated canyon surface at that exact Y/Z, plus the sculpture's local depth at 60% scale and a 130 cm offset. The forward details emerge from the original rough cliff; the back intersects the stone intentionally. This preserves natural rock curvature without rectangular plaques, pedestals, or a separately flattened cliff. Relief bases stay 42 m above the raised forum floor.


Relief fitting uses barycentric interpolation of the same 640-by-180 escarpment grid used by the rock mesh, rather than evaluating an unsampled noise surface. The source preparer splits projected edges longer than 100 cm before deformation. Keep these grid dimensions and the canyon profile synchronized if changing the terrain generator; otherwise long feather triangles can intersect the visible rock even when their vertices fit the analytic surface.


Final saved verification (2026-12-07): `atlantean-refresh18.log` saved/reloaded 208 architectural actors. `atlantean-review15.log` captured eight fresh views and passed the forum landing/approach and original grotto mouth/rear-wall/floor checks. The final relief close-up shows the long-feather dark seams removed after adaptive refinement and interpolation against the actual cliff triangles. The forum is round, open above, 10 m higher, and fused to a steep sandstone outcrop. The mosaic close view retains its authored pattern nearly flush with the ground. Full flight playthrough/performance benchmarking was not performed. Repeated external asset locks interrupted some earlier saves; only saved/reloaded runs and their subsequent fresh captures count as verification.

## Higher forum, irregular projection and weathered shoulders (2026-12-07)

The forum floor is now Z=8110 cm, 27 m above the preceding revision. Its rounded rock lobe projects another 7 m while retaining a steep continuous foundation. Two scales of boundary variation and stronger wall displacement break up the outcrop edge. The canyon shoulders gain broad and fine erosion, retaining the shared world-space ochre sandstone material and bedding. A local crown uplift keeps the elevated Icarus reliefs supported by the actual cliff. The relief fitting itself is unchanged.

Three inset shrine compositions replace the broad rear frame: spiral columns, smaller pilasters, paired cornice courses and upper niches follow individually sampled cliff positions. The side carvings remain attached to the original canyon surface.

`atlantean-refresh19.log` saved and reloaded 221 architectural actors, 38 homes and five temples. `atlantean-review16.log` generated eight fresh captures and passed landing, arrival and grotto collision checks. Forum, approach and Icarus close-up images were inspected. A local grid connectivity check at a 50-degree slope limit found no route from 2134 ground cells to 36 landing cells; results are in `Saved/AtlanteanReview/walkability.json`. This checks the generated bench and canyon exclusion, not every possible gameplay route across the whole map. No full flight or performance test was performed.

## Dwelling ledges fused into bedrock (2026-12-07)

Removed all 38 separate oval dwelling threshold meshes and the obsolete `terrace()` helper. Their repeated perimeter rings made them read as attached balconies. `dwelling_root()` now adds a compact, asymmetric resistant-bed displacement directly to the escarpment vertices before carving the mouth. Each site's coordinates deterministically vary root depth, width, lean, projection and erosion lobes. Displacement fades to zero above, below and beside the root; no separate support surface or material boundary remains. Civic forum/temple benches are unchanged in this revision.

Verification: 38 distinct sampled support profiles, finite nonnegative displacement and zero displacement at support boundaries. Python compilation and scoped diff checks passed. `atlantean-refresh20.log` saved/reloaded the map with 183 architecture actors (38 fewer), retaining all 38 homes and five temples. `atlantean-review17.log` captured eight views and passed the forum and canonical grotto collision checks. Inspected `06-dwellings.png`: thresholds flow into continuous canyon rock and the separate shelves are gone. This is rendered and targeted collision verification, not a full gameplay traversal.

## Exposed dwelling terraces and asymmetric summit forum (2026-12-07)

The dwelling design now replaces deep honeycomb vaults with exposed carved facades and small projecting rock treads. `dwelling_form()` shares the facade and bedrock coordinates. `dwelling_surface()` blends each resistant bed and shallow facade plane into the original escarpment, with varied width, depth and lean; only five sites retain stronger stone brows. Each of the 38 homes receives an exposed portal, paired engaged columns and a lintel. Interiors behind these elevations are deliberately omitted. The old deep-cave trace expectations no longer describe this design.

When roots from vertically adjacent homes overlap, apply the nearest floor elevation last. Otherwise an upper root can bury a lower landing: this occurred at dwelling 11 and was caught by checking all 38 treads. The capture script now traces every dwelling landing in addition to the exposed canonical facade, arrival route and forum.

The forum remains at Y=-9000 among the surrounding temples. Its final floor is Z=13610 cm, 55 m above the previous accepted floor. The lateral shoulders differ in height, with a narrow higher crest behind the reliefs and irregular rocky formations across the upper mountain. This retains partial enclosure while opening much more sky. The two nearby sanctuaries rise to Z=5600/7200 references; all major temple facades are set farther into the stone, and their benches project less. Side forum carvings are reduced and moved inward to remain supported after lowering the shoulders. Civic floor cuts begin below the bench surface; the relief sampler uses the same cut profile.

Final verification: `atlantean-refresh24.log` saved and reloaded 328 architecture actors, 38 homes and five temples. `atlantean-review21.log` generated eight fresh images and passed all 38 dwelling tread traces plus the facade, approach and forum checks. Forum and dwelling renders were inspected. The local 50-degree walking connectivity check found no ground-to-forum path (2115 ground cells, 36 landing cells). Python compilation and scoped diff checks passed. No full gameplay traversal or performance benchmark was performed.

## Inset forum, foundation temples, reverse canyons and reopened rooms (2026-12-07)

The forum floor is now Z=10910 cm, 27 m below the preceding design. Its rock lobe centre moves another 35 m into the mountain, the X radius reduces from 85 to 68 m, and the forum half-width reduces from 100 to 85 m. The mosaic/landing centre moves to 90 m behind the original cliff reference. Only the upper fifth of the height profile follows the rounded summit outline; most of the supporting mass follows asymmetric buttresses, eroded gullies and steep scarps. The two nearest sanctuary facades are relocated into this foundation as two-storey elevations; their bases sample actual support-mesh rows. The remaining three sanctuaries retain their cliff positions.

The reverse slope now has deliberately different regions: broad stepped plateaus with real horizontal shelves, rounded sandstone masses, three smaller peaks and intervening ravines. Fine ribs are subordinate to these larger forms. Three unique sandstone bridges span approximately 34, 50 and 74 m across selected ravines. Their endpoints sample the actual generated bank mesh and are embedded into the banks. Do not place their centreline by following the curved canyon floor: interpolate between the banks, or a bridge can read as a rib pasted onto the slope. `Saved/AtlanteanReview/bridges.json` records actual midspan underside positions for clearance checks.

Dwelling facades remain exposed, with shallow chambers cut behind their narrow arched entrances. The final site packing has 27 open, five partially obstructed and six blocked entrances; blocked/partial sites receive weathered fallen stones. `chamber_cut()` generates the rear wall, floor and roof from the same continuous escarpment surface. The capture checks include an open chamber's interior/rear wall, all 38 exterior treads and clear air immediately below each bridge. The existing sculpted Icarus sampling remains tied to the canyon triangles.

Final verification of this revision: `atlantean-refresh29.log` saved and reloaded 335 architecture actors, 38 homes and five temple compositions. `atlantean-review27.log` completed ten fresh captures. All 38 dwelling landing traces, the open chamber interior/rear-wall checks, all three bridge underside traces, and forum landing/arrival checks passed. The local walking connectivity check still found no ground route to the forum. The inset forum/foundation temples and latest reverse plateau/bridge images were inspected. Python compilation and scoped diff checks passed. Two earlier capture processes exited before completion; their stale images were excluded from final verification. No full gameplay traversal or performance benchmark was performed.

## Shallow temple recesses and broad summit shoulders (2026-12-08)

The working sources had been reverted by commit `8bf3bf4`, while the requested design depended on the later forum foundations and reverse-canyon geometry. Recovered those scoped source changes from its parent and revised them here; retained the subsequent full-map garden/mural count fixes. The full-generator escarpment path (`dress=True`, including all 38 murals) was exercised with geometry callbacks: all coordinates were finite and triangle indices valid. This is a geometry-stage check, not an end-to-end full-world generation claim. The supported Unreal refresh exercises the real asset assembly and map save/reload.

Each foundation temple is recessed 6 m relative to its sampled supporting slope and has a dedicated approximately level rock landing. These landings are sculpted into the forum support mesh, not attached slabs. An integrated upper buttress supports a shallow irregular stone brow projecting about 3 m beyond the facade; no deep roofed cave is introduced. Portals remain forward of the added backing rock so their carved details remain visible. `foundations.json` records both positions for rendered close-ups and landing/approach traces.

The forum cut widens with elevation through the shared `civic_cut()` function. The side shoulders therefore retreat toward the summit rather than remaining upright fins. Keep the escarpment, relief sampler, side carvings and walkability exclusion on this same function. The home packing reserves the wider upper cut too.

The mountain extends 520 m behind the crest instead of 390 m. Its upper mass stays broad longer, with nearly horizontal benches separated by scarps. Reverse ravine excavation is reduced from roughly 72-105 m to 28-38 m and fades out longitudinally around each bridge. Fine ribs are reduced. Back-mesh X coordinates blend away from the detailed front-cliff contour into a broad rear reference; otherwise small front features get extruded into thin ribs across the entire reverse slope. Bridge feet continue to sample this revised bank mesh.

Refresh backups now include the three geometry/review Python files alongside the map, meshes and materials so a future source rollback can be compared with the saved asset revision. A standalone play process locked the first attempted mountain save (refresh30, Error Code 32); that failed run is not verification.

Final verification: `atlantean-refresh33.log` saved and reloaded 334 architectural actors, 38 homes and five temple compositions. `atlantean-review31.log` completed twelve fresh captures. Both foundation landings and clear approaches, all 38 dwelling treads, the chamber checks, all three bridge undersides and forum checks passed. Foundation close-ups, forum shoulders and the broadened reverse slope were visually inspected. Python compilation and scoped diff checks passed; no full-world rebuild or gameplay performance benchmark was claimed.
