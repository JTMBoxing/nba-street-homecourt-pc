# jerseyfit.py <jersey msh> <created-player torso msh> <out> <donor torso msh> [more donor torsos...] : an NBA player's jersey piece carried
# over from the body it was cut for onto the CREATED player's body (11 Dec 2026, user: the jersey is not right round the traps and shoulders).
# The two bodies differ by up to 33 mm at the shoulders, so the piece floated in places and the skin came through in others.
# Every jersey point keeps the clearance it has over its own player's skin: it is moved by the difference between the two skins at that
# spot and then set to the same height over the created player's skin (fully where the cloth lies close - straps, shoulders, chest - and
# less and less where it hangs free, 20 to 45 mm). Never closer than 3 mm. The move is smoothed over the mesh so no crease appears.
# With several donor bodies the one the jersey fits best (least of it under the skin, then closest) is taken as its own.
# Bone weights are left as they are (the jersey keeps its own way of moving); the created player's size comes from the same skeleton.
import sys,os,numpy as np,trimesh,subprocess
HERE=os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0,HERE); from fixnrm import load,lit
acc,body,out=sys.argv[1:4]; donors=sys.argv[4:]
def mesh(f):
    _,B,g=load(f); V=g('Common_Position','<f4').reshape(-1,3).astype(float); I=g('Game_TriangleConnects','<u2').reshape(-1,3).astype(int)
    I=I[(I<len(V)).all(1)]; I=I[(I[:,0]!=I[:,1])&(I[:,1]!=I[:,2])&(I[:,0]!=I[:,2])]; return trimesh.Trimesh(V,I,process=False)
def height(tm,P):
    cp,dist,tid=trimesh.proximity.closest_point(tm,P); n=tm.face_normals[tid]; return cp,n,dist*np.sign(((P-cp)*n).sum(1))
d,B,g=load(acc); V=g('Common_Position','<f4').reshape(-1,3).astype(float); I=g('Game_TriangleConnects','<u2').reshape(-1,3).copy()
ok=(I<len(V)).all(1)&(I[:,0]!=I[:,1])&(I[:,1]!=I[:,2]); T=I[ok].astype(int); used=np.unique(T); P=V[used]
cap=mesh(body); best=None
for f in donors:
    tm=mesh(f); cpD,nD,h=height(tm,P); score=((h<0).mean(),np.median(np.abs(h)))
    if best is None or score<best[0]: best=(score,f,cpD,nD,h)
_,donor,cpD,nD,h=best
cpC,_,_=trimesh.proximity.closest_point(cap,cpD)                 # the same spot on the created player's skin
P1=P+(cpC-cpD)                                                   # carried over by the difference of the two skins
c1,n1,h1=height(cap,P1)
tight=np.clip((0.045-np.abs(h))/0.025,0,1)                       # 1 up to 20 mm of clearance, 0 from 45 mm
want=np.maximum(h,0.003)
P2=P1+n1*((want-h1)*tight)[:,None]
c2,n2,h2=height(cap,P2); low=h2<0.003; P2[low]+=n2[low]*(0.003-h2[low])[:,None]   # never in or on the skin
# smooth the move (not the shape): 4 rounds of neighbour averaging of the displacement, then the 3 mm floor again
D=P2-P; idx={v:i for i,v in enumerate(used)}; nb=[set() for _ in used]
for a,b,c in T:
    for x,y in ((a,b),(b,c),(a,c)): nb[idx[x]].add(idx[y]); nb[idx[y]].add(idx[x])
for _ in range(4):
    D=np.array([0.5*D[i]+0.5*np.mean(D[list(nb[i])],0) if nb[i] else D[i] for i in range(len(used))])
P3=P+D; c3,n3,h3=height(cap,P3); low=h3<0.003; P3[low]+=n3[low]*(0.003-h3[low])[:,None]
_,_,h0=height(cap,P); _,_,hf=height(cap,P3); top=P[:,1]>1.50
V2=V.copy(); V2[used]=P3
print('%-26s own body %-22s shoulders (y > 1.50) over the created skin: before %5.1f .. %5.1f mm (%2d%% under), after %4.1f .. %4.1f mm (own body: %4.1f .. %4.1f) | largest move %.0f mm'%(
    os.path.basename(acc)[:-3],os.path.basename(donor)[:-3],h0[top].min()*1000,h0[top].max()*1000,100*(h0[top]<0).mean(),hf[top].min()*1000,hf[top].max()*1000,h[top].min()*1000,h[top].max()*1000,np.linalg.norm(P3-P,axis=1).max()*1000))
o=B['Common_Position'][4]; d[o:o+len(V2)*12]=V2.astype('<f4').tobytes()
open(out+'.tmp','wb').write(lit(bytes(d)))
r2=subprocess.run([sys.executable,HERE+'/fixnrm.py',acc,out+'.tmp',out],check=True,capture_output=True,text=True); os.remove(out+'.tmp')
print('      '+r2.stdout.strip()[r2.stdout.find('triangles flipped'):][:60])
