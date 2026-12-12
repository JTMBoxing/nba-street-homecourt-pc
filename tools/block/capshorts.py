# capshorts.py <NBA shorts msh> <created player's own shorts msh (bcloth-1743761967590)> <out> : an NBA player's shorts brought in at the
# waist and hips to the created player's size (11 Dec 2026: Embiid's shorts stood 46 mm wider than the created player's own at the band and
# came through every jersey hem).  Above 1.08 m no point may be further from the body's axis than the outline of the created player's own
# shorts band in that direction + 6 mm (eased in from 1.02 m); the pull-in is smoothed along the mesh.  Legs, bone weights, UVs are not changed.
import sys,os,numpy as np,trimesh,subprocess
HERE=os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0,HERE); from fixnrm import load,lit
src,ref,out=sys.argv[1:4]
def mesh(f):
    _,B,g=load(f); V=g('Common_Position','<f4').reshape(-1,3).astype(float); I=g('Game_TriangleConnects','<u2').reshape(-1,3).astype(int)
    I=I[(I<len(V)).all(1)]; I=I[(I[:,0]!=I[:,1])&(I[:,1]!=I[:,2])&(I[:,0]!=I[:,2])]; return trimesh.Trimesh(V,I,process=False)
R=mesh(ref); top=R.vertices[R.vertices[:,1]>1.1]; zc=top[:,2].mean(); ytop=R.bounds[1,1]-0.006
d,B,g=load(src); V=g('Common_Position','<f4').reshape(-1,3).astype(float); I=g('Game_TriangleConnects','<u2').reshape(-1,3).astype(int)
ok=(I<len(V)).all(1)&(I[:,0]!=I[:,1])&(I[:,1]!=I[:,2]); T=I[ok]; used=np.unique(T); P=V[used].copy()
dx=P[:,0]; dz=P[:,2]-zc; r=np.hypot(dx,dz); u=np.stack([dx,np.zeros(len(P)),dz],1)/np.maximum(r,1e-9)[:,None]
sel=np.where((P[:,1]>1.02)&(r>0.02))[0]
rv=R.vertices[R.vertices[:,1]>1.05]; th=np.arctan2(rv[:,0],rv[:,2]-zc); rr=np.hypot(rv[:,0],rv[:,2]-zc); NB=48
env=np.zeros(NB)
for k in range(NB):
    c=-np.pi+(k+0.5)*2*np.pi/NB; dd=np.abs((th-c+np.pi)%(2*np.pi)-np.pi); m=dd<2*np.pi/NB; env[k]=rr[m].max() if m.any() else np.nan
env=np.where(np.isnan(env),np.nanmean(env),env)
tp=np.arctan2(dx[sel],dz[sel]); cen=-np.pi+(np.arange(NB)+0.5)*2*np.pi/NB
Rr=np.interp(tp,np.r_[cen[-1]-2*np.pi,cen,cen[0]+2*np.pi],np.r_[env[-1],env,env[0]])
w=np.clip((P[sel,1]-1.02)/0.06,0,1); lim=Rr+float(os.environ.get("MARGIN","0.006")); over=np.maximum(r[sel]-lim,0)*w
D=np.zeros_like(P); D[sel]=-u[sel]*over[:,None]
idx={v:i for i,v in enumerate(used)}; nb=[set() for _ in used]
for a,b,c in T:
    for x,y in ((a,b),(b,c),(a,c)): nb[idx[x]].add(idx[y]); nb[idx[y]].add(idx[x])
D0=D.copy()
for _ in range(2): D=np.array([0.5*D[i]+0.5*np.mean(D[list(nb[i])],0) if nb[i] else D[i] for i in range(len(used))])
mag0=np.linalg.norm(D0,axis=1); mag=np.linalg.norm(D,axis=1); D=np.where((mag<mag0)[:,None],D0,D)       # never pulled in less than needed
V2=V.copy(); V2[used]=P+D; o=B['Common_Position'][4]; d[o:o+len(V2)*12]=V2.astype('<f4').tobytes(); open(out+'.tmp','wb').write(lit(bytes(d)))
rr=subprocess.run([sys.executable,HERE+'/fixnrm.py',src,out+'.tmp',out],check=True,capture_output=True,text=True); os.remove(out+'.tmp')
fl=rr.stdout[rr.stdout.find('reshape')+8:].split()[0]
print('%-24s pulled in %3d of %d points above 1.02 m, most %.0f mm, band was up to %.0f mm wider than the own shorts; flipped %s'%(os.path.basename(src)[:-3],(mag>0.0005).sum(),len(sel),mag.max()*1000,np.nanmax(r[sel]-Rr)*1000,fl))
