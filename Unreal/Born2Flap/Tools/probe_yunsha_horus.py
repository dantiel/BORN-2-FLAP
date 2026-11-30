"""Verify the Horus statuettes and garden leaf litter landed correctly in YUNSHA."""
import unreal as u

E = u.EditorLevelLibrary
sub = u.get_editor_subsystem(u.LevelEditorSubsystem)

# Ensure the map is loaded in this editor instance.
map_path = '/Game/Yunsha/Maps/YUNSHA'
u.EditorLevelLibrary.load_level(map_path)

actors = u.EditorLevelLibrary.get_all_level_actors()
statues = [a for a in actors if 'Horus' in a.get_actor_label() and 'statuette' in a.get_actor_label().lower()]
batches = [a for a in actors if 'leaf litter' in a.get_actor_label().lower()]

for a in statues:
    loc = a.get_actor_location()
    scale = a.get_actor_scale3d()
    sm = a.static_mesh_component.static_mesh
    name = sm.get_name() if sm else 'NONE'
    mats = [a.static_mesh_component.get_material(i).get_name() if a.static_mesh_component.get_material(i) else 'NONE'
            for i in range(a.static_mesh_component.get_num_materials())]
    print('STATUE', a.get_actor_label(), 'loc=', (round(loc.x), round(loc.y), round(loc.z)),
          'scale=', (round(scale.x, 2), round(scale.y, 2), round(scale.z, 2)),
          'mesh=', name, 'mats=', mats)

for b in batches:
    n = b.instances.get_instance_count()
    loc = b.get_actor_location()
    sm = b.instances.static_mesh.get_name() if b.instances.static_mesh else 'NONE'
    print('BATCH', b.get_actor_label(), 'mesh=', sm, 'instances=', n, 'loc=', (round(loc.x), round(loc.y), round(loc.z)))

print('STATUE_COUNT', len(statues), 'BATCH_COUNT', len(batches))
u.SystemLibrary.execute_console_command(None, 'quit')
