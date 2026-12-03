"""Refresh first-arch clearance and legacy summit collision after the migration."""
import ast
import re
import sys
from pathlib import Path
import unreal as u
HERE=Path(__file__).resolve().parent
sys.path.insert(0,str(HERE))
from project_guard import require_project
require_project()
A=u.AssetToolsHelpers.get_asset_tools();E=u.EditorAssetLibrary
ROOT='/Game/Yunsha';generated_meshes=set()
source=ast.parse((HERE/'create_yunsha_map.py').read_text(encoding='utf-8'))
exec(compile(ast.Module(body=[n for n in source.body if isinstance(n,ast.FunctionDef) and n.name in {'mesh','actor'}],type_ignores=[]),str(HERE/'create_yunsha_map.py'),'exec'))
assert u.EditorLoadingAndSavingUtils.load_map('/Game/Yunsha/Maps/YUNSHA')
from yunsha_sculpture import build
names=['AeolianOchre','AeolianChalk','AeolianIron','ErgSilica','AeolianBuriedBed']
materials=[u.load_asset(ROOT+'/Materials/M_'+n) for n in names]
def emit(name,geometry,mat):
    if name not in ('SculptedArch_01','ArchAbutment_01'):return
    verts,tris=geometry
    mesh(name,verts,tris,mat,recompute_normals=True)
build(emit,u.Born2FlapYunsha.ground_height,materials)
from yunsha_geology import build_dunes
def emit_dune(name,geometry,mat):
    verts,tris=geometry
    mesh(name,verts,tris,mat,recompute_normals=True)
build_dunes(emit_dune,u.Born2FlapYunsha.ground_height,materials)
from yunsha_summits import spires,selected
editor=u.get_editor_subsystem(u.StaticMeshEditorSubsystem)
for a in spires():
    c=a.static_mesh_component;sm=c.static_mesh
    u.log('SUMMIT_LEGACY '+a.get_actor_label()+' '+str(a.get_actor_bounds(False))+' '+str(c.get_collision_enabled()))
    sm.get_editor_property('body_setup').set_editor_property('collision_trace_flag',u.CollisionTraceFlag.CTF_USE_COMPLEX_AS_SIMPLE)
    bs=editor.get_lod_build_settings(sm,0)
    bs.recompute_normals=True;bs.recompute_tangents=True
    editor.set_lod_build_settings(sm,0,bs)
    c.set_collision_profile_name('BlockAll')
    assert E.save_loaded_asset(sm)
u.log('SUMMIT_SELECTED '+str(selected()))
assert u.EditorLoadingAndSavingUtils.save_dirty_packages(True,True)
assert u.EditorLoadingAndSavingUtils.save_current_level()
u.log('SUMMIT_FINALIZED')
