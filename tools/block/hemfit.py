# hemfit.py <fitted jersey (cap-...)> <source jersey of the same kit> <out> <shorts msh...> : the bottom of the jersey lies OVER every pair of
# shorts it can be worn with (11 Dec 2026: the created player's own shorts band came through the Nuggets jersey hem by 13 mm; any jersey can
# be combined with any shorts in the Locker).  Each jersey point below 1.26 m is pushed out to 6 mm over the outermost shorts there (shorts
# as the game shows them: legs shortened below 1.05 m, waist as in the file); the push fades out by 1.32 m and is smoothed along the mesh.
import sys,os,numpy as np,trimesh,subprocess,hashlib
HERE=os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0,HERE); from fixnrm import load,lit
jf,src,out=sys.argv[1:4]; shorts=sys.argv[4:]
def mesh(f):
    _,B,g=load(f); V=g('Common_Position','<f4').reshape(-1,3).astype(float); I=g('Game_TriangleConnects','<u2').reshape(-1,3).astype(int)
    I=I[(I<len(V)).all(1)]; I=I[(I[:,0]!=I[:,1])&(I[:,1]!=I[:,2])&(I[:,0]!=I[:,2])]; return trimesh.Trimesh(V,I,process=False)
S=[];seen=set()
for f in shorts:
    m=mesh(f); k=hashlib.md5(m.vertices.astype('<f4').tobytes()).hexdigest()
    if k in seen or m.bounds[1,1]<1.1: continue
    seen.add(k); S.append(m)
d,B,g=load(jf); V=g('Common_Position','<f4').reshape(-1,3).astype(float); I=g('Game_TriangleConnects','<u2').reshape(-1,3).astype(int)
ok=(I<len(V)).all(1)&(I[:,0]!=I[:,1])&(I[:,1]!=I[:,2]); T=I[ok]; used=np.unique(T); P=V[used].copy(); P0=P.copy()
low=P[:,1]<1.26; GAP=0.006; ZC=0.02
def push(P,idx):
    for m in S:
        cp,dist,tid=trimesh.proximity.closest_point(m,P[idx]); n=m.face_normals[tid]; h=dist*np.sign(((P[idx]-cp)*n).sum(1))
        rad=np.stack([cp[:,0],cp[:,2]-ZC],1); rad/=np.maximum(np.linalg.norm(rad,axis=1,keepdims=True),1e-9)
        inside=(h<GAP)&(dist<0.085)&(P[idx,1]<m.bounds[1,1]+0.008)&(np.abs(P[idx,1]-cp[:,1])<0.012)&(cp[:,1]>m.bounds[0,1]+0.02)&(np.abs(n[:,1])<0.8)&((n[:,0]*rad[:,0]+n[:,2]*rad[:,1])>0.3)   # outer face of the shorts only (the band has an inner lining)
        q=np.where(inside)[0]; nn=n[q].copy(); nn[:,1]=0; nn/=np.maximum(np.linalg.norm(nn,axis=1,keepdims=True),1e-9)
        P[idx[q]]+=nn*(GAP-h[q])[:,None]
    return P
li=np.where(low)[0]
for _ in range(2): P=push(P,li)
D=P-P0; idx={v:i for i,v in enumerate(used)}; nb=[set() for _ in used]
for a,b,c in T:
    for x,y in ((a,b),(b,c),(a,c)): nb[idx[x]].add(idx[y]); nb[idx[y]].add(idx[x])
fade=np.clip((1.32-P0[:,1])/0.06,0,1)
for _ in range(3): D=np.array([0.5*D[i]+0.5*np.mean(D[list(nb[i])],0) if nb[i] else D[i] for i in range(len(used))])*fade[:,None]
P=P0+D
for _ in range(2): P=push(P,li)
# no single point may stand out: a move is at most 5 mm more than the largest move among its neighbours (was: lone points 37-50 mm out = bumps)
D=P-P0; mag=np.linalg.norm(D,axis=1)
for _ in range(3):
    cap_=np.array([max([mag[j] for j in nb[i]])+0.005 if nb[i] else mag[i] for i in range(len(used))]); k=mag>cap_; D[k]*=(cap_[k]/mag[k])[:,None]; mag=np.linalg.norm(D,axis=1)
P=P0+D
V2=V.copy(); V2[used]=P; o=B['Common_Position'][4]; d[o:o+len(V2)*12]=V2.astype('<f4').tobytes(); open(out+'.tmp','wb').write(lit(bytes(d)))
subprocess.run([sys.executable,HERE+'/fixnrm.py',src,out+'.tmp',out],check=True,capture_output=True); os.remove(out+'.tmp')
print('%-28s %d shorts shapes, %d of %d hem points moved, largest %.0f mm'%(os.path.basename(jf)[:-3],len(S),(np.linalg.norm(P-P0,axis=1)>0.0005).sum(),low.sum(),np.linalg.norm(P-P0,axis=1).max()*1000))
