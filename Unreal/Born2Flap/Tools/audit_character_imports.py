"""Read-only snapshot of character bind poses, animations and material bindings."""
import json
from pathlib import Path
import unreal as u
OUT=Path(__file__).resolve().parents[3]/'.setup/character-repair'
OUT.mkdir(parents=True,exist_ok=True)
report={}
def transform(t):
    return {'t':[t.translation.x,t.translation.y,t.translation.z],
            'q':[t.rotation.x,t.rotation.y,t.rotation.z,t.rotation.w],
            's':[t.scale3d.x,t.scale3d.y,t.scale3d.z]}
def pose_data(pose):
    return {str(n):{'local':transform(u.AnimPoseExtensions.get_bone_pose(pose,n,u.AnimPoseSpaces.LOCAL)),
                    'world':transform(u.AnimPoseExtensions.get_bone_pose(pose,n,u.AnimPoseSpaces.WORLD))}
            for n in pose.get_bone_names()}
for base in ('SK_John','SK_Isis','SK_AvianWindM','SK_AvianWindF','SK_Amy'):
    root='/Game/Actor/'+base
    mesh=u.load_asset(root+'/SkeletalMeshes/'+base)
    assert mesh,base
    skeleton=mesh.skeleton
    b=mesh.get_bounds()
    entry={'mesh':mesh.get_path_name(),'skeleton':skeleton.get_path_name(),
           'bounds':{'origin':[b.origin.x,b.origin.y,b.origin.z],'extent':[b.box_extent.x,b.box_extent.y,b.box_extent.z]},
           'reference':pose_data(u.AnimPoseExtensions.get_reference_pose(skeleton)), 'materials':[], 'clips':{}}
    for slot in mesh.materials:
        mat=slot.material_interface
        data={'slot':str(slot.material_slot_name),'material':mat.get_path_name() if mat else None}
        if isinstance(mat,u.Material):
            data['skeletal_usage']=mat.get_editor_property('used_with_skeletal_mesh')
            data['inputs']={}
            for prop in ('BASE_COLOR','NORMAL','OPACITY_MASK'):
                n=u.MaterialEditingLibrary.get_material_property_input_node(mat,getattr(u.MaterialProperty,'MP_'+prop))
                data['inputs'][prop]=str(n) if n else None
            data['textures']=[t.get_path_name() for t in u.MaterialEditingLibrary.get_material_used_textures(mat)]
            data['expressions']=[{'type':n.get_class().get_name(),'texture':str(n.texture) if isinstance(n,u.MaterialExpressionTextureSample) else None} for n in u.MaterialEditingLibrary.get_material_expressions(mat)]
        entry['materials'].append(data)
    for suffix in ('Idle','Walk','Run','Throw','Catch','Standing','StrafeRight','WalkBackward'):
        clip=u.load_asset(root+'/SkeletalMeshes/'+base+suffix)
        if not clip:entry['clips'][suffix]={'missing':True};continue
        duration=clip.get_play_length()
        entry['clips'][suffix]={'duration':duration,'skeleton':str(clip.get_editor_property('skeleton')),'samples':[
            pose_data(u.AnimPoseExtensions.get_anim_pose_at_time(clip,duration*f,u.AnimPoseEvaluationOptions())) for f in (0,.25,.5,.75)]}
    report[base]=entry
    u.log('CHARACTER_AUDIT '+base+' bones='+str(len(entry['reference']))+' materials='+str(entry['materials']))
    (OUT/'audit.json').write_text(json.dumps(report,indent=2))
u.log('CHARACTER_AUDIT_READY')
