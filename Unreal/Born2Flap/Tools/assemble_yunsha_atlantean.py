"""Consolidate scene nodes without losing transforms, normals or mosaic materials."""
from pathlib import Path
import sys, numpy as np
sys.path.insert(0,str(Path(__file__).resolve().parent))
from prepare_yunsha_atlantean import load_glb,read_accessor,collect,build_glb,ROOT
NAMES={'spiral_column':'SpiralColumn','forum_mosaic':'ForumMosaic','cornice':'Cornice','hermes':'Hermes','carved_door':'CarvedDoor','stone_arch':'StoneArch'}
def main():
 for slug,name in NAMES.items():
  doc,binary=load_glb(ROOT/(slug+'.glb'))
  entries=[]
  for n in doc['scenes'][doc.get('scene',0)]['nodes']:entries+=collect(doc,n,np.eye(4))
  prims=[]
  for mi,matrix in entries:
   # This source is authored Z-up despite glTF convention; make the staff upright.
   if slug=='hermes':matrix=np.array([[1,0,0,0],[0,0,1,0],[0,-1,0,0],[0,0,0,1]])@matrix
   for prim in doc['meshes'][mi]['primitives']:
    attrs={}
    for key,index in prim['attributes'].items():
     if key not in ('POSITION','NORMAL','TEXCOORD_0','COLOR_0'):continue
     values=read_accessor(doc,binary,index)
     if key=='POSITION':values=(np.c_[values,np.ones(len(values))]@matrix.T)[:,:3]
     if key=='NORMAL':
      values=values@np.linalg.inv(matrix[:3,:3]);values/=np.maximum(np.linalg.norm(values,axis=1)[:,None],1e-10)
     attrs[key]=values
    idx=read_accessor(doc,binary,prim['indices']).reshape(-1)
    if np.linalg.det(matrix[:3,:3])<0:idx=idx.reshape(-1,3)[:,[0,2,1]].reshape(-1)
    prims.append(dict(attributes=attrs,indices=idx,material=prim.get('material'),mode=4))
  blobs={}
  for im in doc.get('images',[]):
   v=doc['bufferViews'][im['bufferView']];o=v.get('byteOffset',0);blobs[im['bufferView']]=binary[o:o+v['byteLength']]
  (ROOT/(slug+'_assembled.glb')).write_bytes(build_glb([dict(primitives=prims)],doc.get('materials',[]),doc.get('textures',[]),doc.get('images',[]),doc.get('samplers',[]),blobs))
  print(name,len(prims),'assembled parts')
if __name__=='__main__':main()
