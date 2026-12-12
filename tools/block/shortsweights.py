# shortsweights.py <shorts msh (already fitted)> <created player's own shorts msh> <out> : the NBA shorts take the BONE INDICES / WEIGHTS of
# the created player's own shorts at the same place (11 Dec 2026: on a new 6'10" 273 lb centre the Sixers shorts stood out behind like a
# bustle - they were weighted for an NBA body's bones (0,1,98,102); the own shorts (0,98,99,102,103) are the ones made to follow a created
# body of any size).  Nearest point on the own shorts, blend of the triangle's corners, best 4, sum 255.  Shape and UVs unchanged.
import sys,os,numpy as np,trimesh
HERE=os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0,HERE); from fixnrm import load,lit
src,ref,out=sys.argv[1:4]
_,RB,rg=load(ref); RV=rg('Common_Position','<f4').reshape(-1,3).astype(float); RI=rg('Game_TriangleConnects','<u2').reshape(-1,3).astype(int)
RI=RI[(RI<len(RV)).all(1)]; RI=RI[(RI[:,0]!=RI[:,1])&(RI[:,1]!=RI[:,2])&(RI[:,0]!=RI[:,2])]; tm=trimesh.Trimesh(RV,RI,process=False)
TBI=rg('boneindices','u1').reshape(-1,4).astype(int); TBW=rg('boneweights','u1').reshape(-1,4).astype(float)
d,B,g=load(src); V=g('Common_Position','<f4').reshape(-1,3).astype(float)
cp,dist,tid=trimesh.proximity.closest_point(tm,V); bc=trimesh.triangles.points_to_barycentric(tm.triangles[tid],cp); bc=np.clip(bc,0,1); bc/=bc.sum(1,keepdims=True)
BI2=np.zeros((len(V),4),int); BW2=np.zeros((len(V),4),int)
for i in range(len(V)):
    acc={}
    for c in range(3):
        v=RI[tid[i],c]
        for k in range(4):
            if TBW[v,k]>0: acc[TBI[v,k]]=acc.get(TBI[v,k],0)+bc[i,c]*TBW[v,k]
    top=sorted(acc.items(),key=lambda x:-x[1])[:4]; s=sum(w for _,w in top); w=[int(round(255*x/s)) for _,x in top]; w[0]+=255-sum(w)
    for k,(b,_) in enumerate(top): BI2[i,k]=b; BW2[i,k]=w[k]
o=B['boneindices'][4]; d[o:o+BI2.size]=BI2.astype('u1').tobytes(); o=B['boneweights'][4]; d[o:o+BW2.size]=BW2.astype('u1').tobytes()
open(out,'wb').write(lit(bytes(d)))
print('%-26s %d points, bones now %s, furthest from the own shorts %.0f mm'%(os.path.basename(src)[:-3],len(V),sorted(set(BI2[BW2>0].tolist())),dist.max()*1000))
