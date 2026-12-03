"""Bake animation onto existing rigs, preserving every non-root bone length.

Default writes candidates only. Pass -B2FPromoteCharacterRepair to write the
runtime clips after reviewing the candidates. Meshes, skeletons, skin indices,
inverse bind matrices and original GLBs are never modified by this tool.
"""
import math
import json
import hashlib
import shutil
from datetime import datetime
from pathlib import Path
import unreal as u

ROOT=Path(__file__).resolve().parents[3]
OUT=ROOT/'.setup/character-repair'
OUT.mkdir(parents=True,exist_ok=True)
PROMOTE='-B2FPromoteCharacterRepair' in u.SystemLibrary.get_command_line()
E=u.EditorAssetLibrary
CLIPS=('Idle','Walk','Run','Throw','Catch','Standing','StrafeRight','WalkBackward')

def v(t):return (t.x,t.y,t.z)
def q(t):return (t.x,t.y,t.z,t.w)
def add(a,b):return tuple(x+y for x,y in zip(a,b))
def sub(a,b):return tuple(x-y for x,y in zip(a,b))
def mulv(a,s):return tuple(x*s for x in a)
def dot(a,b):return sum(x*y for x,y in zip(a,b))
def norm(a):return math.sqrt(dot(a,a))
def unit(a):return mulv(a,1/max(norm(a),1e-12))
def conj(a):return (-a[0],-a[1],-a[2],a[3])
def mul(a,b):
 x,y,z,w=a;X,Y,Z,W=b
 return (w*X+x*W+y*Z-z*Y,w*Y-x*Z+y*W+z*X,w*Z+x*Y-y*X+z*W,w*W-x*X-y*Y-z*Z)
def rotate(a,b):return mul(mul(a,(*b,0)),conj(a))[:3]
def swing(a,b):
 a,b=unit(a),unit(b);d=dot(a,b)
 if d < -.99999:
  axis=(0,-a[2],a[1]) if abs(a[0])<.9 else (-a[1],a[0],0)
  return (*unit(axis),0)
 return unit((a[1]*b[2]-a[2]*b[1],a[2]*b[0]-a[0]*b[2],a[0]*b[1]-a[1]*b[0],1+d))
def name(n):return str(n).replace('mixamorig_','').replace('mixamorig:','')
def pose(p,space):
 return {name(n):u.AnimPoseExtensions.get_bone_pose(p,n,space) for n in p.get_bone_names()}
def reference(mesh):
 p=u.AnimPoseExtensions.get_reference_pose(mesh.skeleton)
 return pose(p,u.AnimPoseSpaces.LOCAL),pose(p,u.AnimPoseSpaces.WORLD)
def digest(path):return hashlib.sha256(path.read_bytes()).hexdigest()

donor=u.load_asset('/Game/Actor/SK_Amy/SkeletalMeshes/SK_Amy')
dl,dw=reference(donor)
idle=u.load_asset('/Game/Actor/SK_Amy/SkeletalMeshes/SK_AmyIdle')
idle_pose=pose(u.AnimPoseExtensions.get_anim_pose_at_time(idle,0,u.AnimPoseEvaluationOptions()),u.AnimPoseSpaces.WORLD)
feet=('LeftFoot','RightFoot','LeftToeBase','RightToeBase')
source_floor=min(idle_pose[n].translation.z for n in feet)
source_leg=idle_pose['Hips'].translation.z-source_floor
report={'promoted':PROMOTE,'characters':{}}
for base in ('SK_John','SK_Isis'):
 mesh=u.load_asset('/Game/Actor/'+base+'/SkeletalMeshes/'+base)
 assert mesh
 skel=mesh.skeleton
 local,world=reference(mesh)
 helper=u.EditorLevelLibrary.spawn_actor_from_class(u.SkeletalMeshActor,u.Vector())
 comp=helper.skeletal_mesh_component;comp.set_skeletal_mesh_asset(mesh)
 raw_names={name(n):str(n) for n in u.AnimPoseExtensions.get_reference_pose(skel).get_bone_names()}
 parents={n:name(comp.get_parent_bone(raw)) for n,raw in raw_names.items()}
 parents={n:(p if p in raw_names else None) for n,p in parents.items()}
 u.EditorLevelLibrary.destroy_actor(helper)
 # Topological order is essential; source glTF joint indices need not be sorted.
 order=[]
 def visit(n):
  if n in order:return
  if parents[n]:visit(parents[n])
  order.append(n)
 for n in raw_names:visit(n)
 children={n:[c for c,p in parents.items() if p==n] for n in order}
 preferred={'Hips':'Spine','Spine':'Spine1','Spine1':'Spine2','Spine2':'Neck','Neck':'Head','Head':'HeadTop_End'}
 for side in ('Left','Right'):
  preferred.update({side+'Shoulder':side+'Arm',side+'Arm':side+'ForeArm',side+'ForeArm':side+'Hand',side+'Hand':side+'HandMiddle1',side+'UpLeg':side+'Leg',side+'Leg':side+'Foot',side+'Foot':side+'ToeBase'})
 alignment={};aligned={}
 for n in order:
  child=preferred.get(n)
  if child not in children[n] or child not in dw:
   child=next((c for c in children[n] if c in dw and norm(sub(v(world[c].translation),v(world[n].translation)))>1),None)
  if n in dw and child:
   alignment[n]=swing(sub(v(world[child].translation),v(world[n].translation)),sub(v(dw[child].translation),v(dw[n].translation)))
  else:alignment[n]=alignment.get(parents[n],(0,0,0,1))
  aligned[n]=mul(alignment[n],q(world[n].rotation))
 target_floor=min(world[n].translation.z for n in feet)
 ratio=(world['Hips'].translation.z-target_floor)/source_leg
 folder=('/Game/Actor/'+base+'/SkeletalMeshes') if PROMOTE else '/Game/Actor/ImportRepairCandidates/'+base
 E.make_directory(folder)
 protected=[]
 for asset in (mesh,skel):
  path=ROOT/'Unreal/Born2Flap/Content'/(asset.get_path_name().split('.')[0].removeprefix('/Game/')+'.uasset')
  protected.append((path,digest(path)))
 if PROMOTE:
  backup=OUT/'backups'/datetime.now().strftime('%Y%m%d-%H%M%S')/base
  backup.mkdir(parents=True,exist_ok=True)
  for f in (ROOT/'Unreal/Born2Flap/Content/Actor'/base/'SkeletalMeshes').glob('*.uasset'):shutil.copy2(f,backup/f.name)
 entry={'clips':{},'preserved_bones':len(order),'protected_assets':{str(p):h for p,h in protected}}
 for suffix in CLIPS:
  src=u.load_asset('/Game/Actor/SK_Amy/SkeletalMeshes/SK_Amy'+suffix)
  assert src
  dest=folder+'/'+base+suffix
  seq=u.load_asset(dest) if E.does_asset_exist(dest) else E.duplicate_asset('/Game/Actor/'+base+'/SkeletalMeshes/'+base+suffix,dest)
  assert seq and seq.get_editor_property('skeleton')==skel
  count=max(1,round(src.get_play_length()*30))
  tracks={n:([],[],[]) for n in order}
  for frame in range(count+1):
   sp=pose(u.AnimPoseExtensions.get_anim_pose_at_time(src,min(frame/30,src.get_play_length()),u.AnimPoseEvaluationOptions()),u.AnimPoseSpaces.WORLD)
   rotations={};positions={}
   for n in order:
    p=parents[n]
    if n in sp and n in dw:
     rotations[n]=unit(mul(mul(q(sp[n].rotation),conj(q(dw[n].rotation))),aligned[n]))
    else:rotations[n]=mul(rotations[p],q(local[n].rotation)) if p else q(local[n].rotation)
    position=v(local[n].translation)
    if p:positions[n]=add(positions[p],rotate(rotations[p],position))
    else:positions[n]=position
   # Preserve the source foot-lift trajectory, adapted to target leg length.
   floor=min(positions[n][2] for n in feet)
   source_lift=min(sp[n].translation.z for n in feet)-source_floor
   dz=target_floor+source_lift*ratio-floor
   for n in order:
    p=parents[n]
    t=v(local[n].translation)
    if not p:t=add(t,(0,0,dz))
    r=unit(mul(conj(rotations[p]),rotations[n])) if p else rotations[n]
    previous=tracks[n][1]
    if previous and dot(r,q(previous[-1]))<0:r=mulv(r,-1)
    tracks[n][0].append(u.Vector(*t));tracks[n][1].append(u.Quat(*r));tracks[n][2].append(local[n].scale3d)
  controller=seq.controller
  controller.open_bracket('Rig-preserving animation transfer',False)
  controller.remove_all_bone_tracks(False)
  controller.set_frame_rate(u.FrameRate(30,1),False)
  controller.set_number_of_frames(u.FrameNumber(count),False)
  for n in order:
   assert controller.add_bone_curve(raw_names[n],False)
   assert controller.set_bone_track_keys(raw_names[n],*tracks[n],False)
  controller.close_bracket(False)
  assert E.save_loaded_asset(seq)
  error=0.
  for f in (0,.25,.5,.75,1):
   result=pose(u.AnimPoseExtensions.get_anim_pose_at_time(seq,seq.get_play_length()*f,u.AnimPoseEvaluationOptions()),u.AnimPoseSpaces.LOCAL)
   for n in order:
    if parents[n]:error=max(error,norm(sub(v(result[n].translation),v(local[n].translation))))
  assert error<.05,(base,suffix,error)
  entry['clips'][suffix]={'duration':seq.get_play_length(),'max_nonroot_translation_error_cm':error}
  u.log('CHARACTER_REPAIR_CLIP '+base+' '+suffix+' error_cm='+str(error))
 assert all(digest(p)==h for p,h in protected),'Mesh or skeleton file changed'
 report['characters'][base]=entry
 (OUT/('promoted.json' if PROMOTE else 'candidates.json')).write_text(json.dumps(report,indent=2))
u.log('CHARACTER_REPAIR_READY '+str(PROMOTE))
