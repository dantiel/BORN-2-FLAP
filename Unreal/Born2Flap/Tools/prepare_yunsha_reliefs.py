"""Prepare retained Icarus geometry for a terrain-conforming rock relief."""
from pathlib import Path
import gzip,json,numpy as np
from prepare_yunsha_atlantean import ROOT,load_glb,read_accessor,collect

def main():
 doc,binary=load_glb(ROOT/'icarus.glb');entries=[]
 for n in doc['scenes'][doc.get('scene',0)]['nodes']:entries+=collect(doc,n,np.eye(4))
 vertices=[];triangles=[]
 for mi,matrix in entries:
  for prim in doc['meshes'][mi]['primitives']:
   p=read_accessor(doc,binary,prim['attributes']['POSITION'])
   p=(np.c_[p,np.ones(len(p))]@matrix.T)[:,:3]
   p=np.stack((p[:,0],p[:,2],p[:,1]),axis=1)*100
   idx=read_accessor(doc,binary,prim['indices']).reshape(-1,3)
   if np.linalg.det(matrix[:3,:3])>0:idx=idx[:,[0,2,1]]
   triangles.extend((idx+len(vertices)).tolist());vertices.extend(p.tolist())
 p=np.array(vertices);lo=p.min(axis=0);hi=p.max(axis=0)
 p-=np.array([(lo[0]+hi[0])/2,(lo[1]+hi[1])/2,lo[2]])
 p*=2600/(hi[2]-lo[2])
 # Refine long projected edges before bending onto the cliff's triangles.
 vertices=p.tolist()
 for iteration in range(5):
  mids={};next_tri=[]
  for a,b,c in triangles:
   for i,j in ((a,b),(b,c),(c,a)):
    edge=tuple(sorted((i,j)))
    if edge in mids:continue
    va,vb=vertices[i],vertices[j]
    if (va[0]-vb[0])**2+(va[2]-vb[2])**2>100**2:
     mids[edge]=len(vertices);vertices.append([(va[q]+vb[q])/2 for q in range(3)])
  if not mids:break
  for a,b,c in triangles:
   ab=mids.get(tuple(sorted((a,b))));bc=mids.get(tuple(sorted((b,c))));ca=mids.get(tuple(sorted((c,a))))
   mask=(1 if ab is not None else 0)+(2 if bc is not None else 0)+(4 if ca is not None else 0)
   parts={0:[(a,b,c)],1:[(a,ab,c),(ab,b,c)],2:[(b,bc,a),(bc,c,a)],4:[(c,ca,b),(ca,a,b)],
          3:[(b,bc,ab),(a,ab,c),(ab,bc,c)],6:[(c,ca,bc),(b,bc,a),(bc,ca,a)],
          5:[(a,ab,ca),(c,ca,b),(ca,ab,b)],7:[(a,ab,ca),(ab,b,bc),(ca,bc,c),(ab,bc,ca)]}[mask]
   next_tri.extend(parts)
  triangles=next_tri
 p=np.array(vertices)
 out=ROOT/'icarus_relief_geometry.json.gz' 
 with gzip.open(out,'wt',encoding='utf-8') as f:json.dump(dict(vertices=p.tolist(),triangles=triangles),f,separators=(',',':'))
 print('ICARUS_RELIEF_READY',len(p),len(triangles),out.stat().st_size)
if __name__=='__main__':main()
