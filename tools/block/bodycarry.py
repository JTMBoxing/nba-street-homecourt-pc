# bodycarry.py <piece fitted to body shape 0> <reference 0> <reference k> <out> [uv] : a created-player clothing piece carried from body
# shape 0 to body shape k (11 Dec 2026: the game has SIX body meshes for created ballers - cpsubobjectDB keeps 6 mesh names per part - and the
# store pieces only had the first, so on 4 of the 18 story ballers' builds they did not draw at all = the naked player).
# The reference is the game's own garment for that region (its top or its shorts), which exists for all 6 shapes: when the two references
# share their points (the tops do) each piece point takes the move of the reference at the nearest place (blend of the triangle corners);
# otherwise (the shorts) the move from the nearest place on reference 0 to the nearest place on reference k.  The move is smoothed along the
# piece.  With a torso given, no point ends closer than 3 mm to that body's skin.  Bone weights / UVs unchanged; normals via fixnrm.py.
import sys,os,numpy as np,trimesh,subprocess
HERE=os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0,HERE); from fixnrm import load,lit
piece,r0,rk,out=sys.argv[1:5]; mode=sys.argv[5] if len(sys.argv)>5 else 'ref'; torso=rk if mode=='uv' else None
def mesh(f):
    _,B,g=load(f); V=g('Common_Position','<f4').reshape(-1,3).astype(float); I=g('Game_TriangleConnects','<u2').reshape(-1,3).astype(int)
    I=I[(I<len(V)).all(1)]; I=I[(I[:,0]!=I[:,1])&(I[:,1]!=I[:,2])&(I[:,0]!=I[:,2])]; return trimesh.Trimesh(V,I,process=False)
A=mesh(r0); Bk=mesh(rk)
d,B,g=load(piece); V=g('Common_Position','<f4').reshape(-1,3).astype(float); I=g('Game_TriangleConnects','<u2').reshape(-1,3).astype(int)
ok=(I<len(V)).all(1)&(I[:,0]!=I[:,1])&(I[:,1]!=I[:,2]); T=I[ok]; used=np.unique(T); P=V[used].copy()
cp,dist,tid=trimesh.proximity.closest_point(A,P)
def uvmesh(f,tm):
    _,B_,g_=load(f); uv=g_('Common_uv0','<f2').reshape(-1,2).astype(float); return uv
if mode=='uv':
    # BODY to BODY (jerseys, tees): the six bodies share one texture layout, so the same texture place is the same place of the body.
    # Piece point = skin place + height along the skin normal; on body k the same texture place, the same height, along that body's normal.
    uvA=uvmesh(r0,A); uvB=uvmesh(rk,Bk)
    bc=trimesh.triangles.points_to_barycentric(A.triangles[tid],cp); bc=np.clip(bc,0,1); bc/=bc.sum(1,keepdims=True)
    nA=A.face_normals[tid]; h=dist*np.sign(((P-cp)*nA).sum(1)); quv=(uvA[A.faces[tid]]*bc[:,:,None]).sum(1); side=cp[:,0]>=0
    Pk=np.zeros_like(P); far=np.zeros(len(P))
    cenB=Bk.triangles_center
    for sgn in (True,False):
        fs=np.where((cenB[:,0]>=0)==sgn)[0]; qs=np.where(side==sgn)[0]
        if not len(qs): continue
        flat=trimesh.Trimesh(np.c_[uvB,np.zeros(len(uvB))],Bk.faces[fs],process=False)
        c2,d2,t2=trimesh.proximity.closest_point(flat,np.c_[quv[qs],np.zeros(len(qs))])
        b2=trimesh.triangles.points_to_barycentric(flat.triangles[t2],c2); b2=np.clip(b2,0,1); b2/=b2.sum(1,keepdims=True)
        f3=Bk.faces[fs][t2]; qk=(Bk.vertices[f3]*b2[:,:,None]).sum(1); nk=(Bk.vertex_normals[f3]*b2[:,:,None]).sum(1); nk/=np.maximum(np.linalg.norm(nk,axis=1,keepdims=True),1e-9)
        Pk[qs]=qk+nk*h[qs][:,None]; far[qs]=d2
    D=Pk-P; loose=np.clip((dist-0.06)/0.04,0,1)[:,None]            # far from the skin (hanging hem over the hips): plain nearest-place move
    cpk,_,_=trimesh.proximity.closest_point(Bk,cp); D=D*(1-loose)+(cpk-cp)*loose
elif len(A.vertices)==len(Bk.vertices) and len(A.faces)==len(Bk.faces):
    bc=trimesh.triangles.points_to_barycentric(A.triangles[tid],cp); bc=np.clip(bc,0,1); bc/=bc.sum(1,keepdims=True)
    Dv=Bk.vertices-A.vertices; D=(Dv[A.faces[tid]]*bc[:,:,None]).sum(1)
else:
    cpk,_,_=trimesh.proximity.closest_point(Bk,cp); D=cpk-cp
idx={v:i for i,v in enumerate(used)}; nb=[set() for _ in used]
for a,b,c in T:
    for x,y in ((a,b),(b,c),(a,c)): nb[idx[x]].add(idx[y]); nb[idx[y]].add(idx[x])
for _ in range(2): D=np.array([0.5*D[i]+0.5*np.mean(D[list(nb[i])],0) if nb[i] else D[i] for i in range(len(used))])
P2=P+D; low=0
if torso:
    tm=mesh(torso)
    for _ in range(2):
        c,dd,t=trimesh.proximity.closest_point(tm,P2); n=tm.face_normals[t]; h=dd*np.sign(((P2-c)*n).sum(1))
        k=(h<0.003)&(dd<0.05)&(P2[:,1]>1.12); P2[k]+=n[k]*(0.003-h[k])[:,None]; low+=k.sum()
V2=V.copy(); V2[used]=P2; o=B['Common_Position'][4]; d[o:o+len(V2)*12]=V2.astype('<f4').tobytes(); open(out+'.tmp','wb').write(lit(bytes(d)))
subprocess.run([sys.executable,HERE+'/fixnrm.py',piece,out+'.tmp',out],check=True,capture_output=True); os.remove(out+'.tmp')
print('%-30s largest move %.0f mm, lifted off the skin %d'%(os.path.basename(out)[:-3],np.linalg.norm(P2-P,axis=1).max()*1000,low))
