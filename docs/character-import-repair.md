# Character import repair

## Diagnosed failure

The saved AvianWind materials had diffuse and normal textures connected, but
`used_with_skeletal_mesh` was false. An editor preview can automatically enable
this usage in memory, hiding the missing saved skeletal shader permutation.
`repair_avian_material_usage.py` validates both texture connections, enables the
usage, recompiles and saves the two materials. The avian importer now explicitly
sets this flag too. Reimporting the avian meshes is unnecessary.

John and Isis have animation translations that do not match their own reference
bone lengths. Sampled John tracks stretched some bones by roughly eleven times;
Isis reached roughly three times. The inspected GLB joint transforms and inverse
bind matrices are consistent. Changing joint indices, renaming the hierarchy or
forcing a new reference pose is not the repair for this animation defect.

## Repair without replacing the rigs

Run `Unreal/Born2Flap/Tools/repair_character_animation.py` in Unreal's Python
editor executor. By default it writes only `/Game/Actor/ImportRepairCandidates`.
It transfers the eight shared Amy motion clips using world rotation deltas and
reference bone direction alignment, then reconstructs target-local rotations.
Every non-root translation and scale comes from the target's own bind pose.
Missing donor bones retain their target-local rotation. Root motion stays in
place, with height adapted to the donor foot-lift trajectory and target leg length.

Review candidates using `render_character_repair.py`. The preview helper must
be built into the editor module: `Born2FlapCharacterPreview.RefreshPose` explicitly
updates the poseable mesh's render transforms after each sampled pose. Merely
setting animation position or poseable bone transforms in an editor world can
produce unchanged reference-pose screenshots. The tool checks actual component
bone positions after refresh before capturing.

After reviewing, run the repair script with `-B2FPromoteCharacterRepair` to write
the existing runtime animation paths. It backs up assets under
`.setup/character-repair/backups`, checks sampled non-root translation errors,
and asserts that the skeletal mesh and skeleton file hashes are unchanged.
It does not modify original GLBs, vertex weights, skeletons or bind poses.

Do not use the historical `reimport_john_isis.py` folder-deletion/by-name-FBX
workflow for this repair. A matching bone name alone does not establish a
compatible bind orientation or bone length.

Reports and rendered evidence live under `.setup/character-repair`. Re-run
`audit_character_imports.py` in a fresh process after promotion to verify saved
assets, preserving the original `audit.json` as `audit-before.json` first.

## Saved-asset verification (2026-12-01)

All sixteen animation clips were promoted and reopened. Their sampled non-root
translation error relative to their own reference poses is below 0.000002 cm.
John and Isis mesh and skeleton SHA-256 hashes match the pre-repair hashes;
both avian reference poses are unchanged, and both saved materials now report
skeletal usage enabled. Material recompilation reported no shader errors.
`verification.json` records these checks. The editor diagnostic helper compiled
successfully. `-B2FCharacterProductionReview` captures reopened runtime clips to
`render-production`, separately from the original before/candidate comparison.
