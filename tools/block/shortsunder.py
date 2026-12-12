# shortsunder.py <k 0..5> : the jersey hangs STRAIGHT again and every pair of shorts sits UNDER it (11 Dec 2026 22:40, user: "the jersey is
# messed up now and not coming straight down").  hemfit.py pushed each jersey hem out over the widest of all shorts - a flap at the hips,
# worst on the slim and heavy body shapes.  Turned round: the jerseys keep their fitted shape with NO hem push, and the shorts band (the NBA
# shorts AND the created player's own six shorts) is brought in to 6 mm inside the narrowest jersey at that height and direction (above
# 1.00 m, eased in over 6 cm; smoothed; seams welded; weights kept).  Out: ../straight<k>/<file names as installed>.
import sys,os,glob,numpy as np,trimesh,subprocess,shutil
HERE=os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0,HERE); from fixnrm import load,lit
k=int(sys.argv[1]); O='../straight%d'%k; os.makedirs(O,exist_ok=True); ZC=0.02; pre='cap-' if k==0 else 'cap%d-'%k
def mesh(f):
    _,B,g=load(f); V=g('Common_Position','<f4').reshape(-1,3).astype(float); I=g('Game_TriangleConnects','<u2').reshape(-1,3).astype(int)
    I=I[(I<len(V)).all(1)]; I=I[(I[:,0]!=I[:,1])&(I[:,1]!=I[:,2])&(I[:,0]!=I[:,2])]; return trimesh.Trimesh(V,I,process=False)
# 1b (12 Dec 2026 00:25, user: "the jersey is messed up on that body type" - seen on the slim shape: a shelf sticking out at the hips).
# The body-to-body carry follows the torso skin, and the torso mesh ends at the waist: below about 1.22 m the hem band had nothing to
# follow and kept the first shape's width - 34 mm wider than the cloth just above it on the slim body (measured at the sides). The band
# below 1.235 m now takes the move of the waist ring above it (the points at 1.235-1.30 m in the same direction, first shape -> this
# shape), so it hangs from the waist exactly as it does on the first shape. Eased in over 3 cm; normals rebuilt.
def hang(ref,f):
    _,B0,g0=load(ref); V0=g0('Common_Position','<f4').reshape(-1,3).astype(float)
    d,B,g=load(f); V=g('Common_Position','<f4').reshape(-1,3).astype(float)
    if len(V0)!=len(V): print('hang: point counts differ',f); return
    y0=V0[:,1]; A=np.where((y0>=1.235)&(y0<=1.30))[0]; L=np.where(y0<1.235)[0]
    if len(A)<8 or not len(L): return
    t0=np.arctan2(V0[:,0],V0[:,2]-ZC); Dv=V[A]-V0[A]; P=V.copy()
    for i in L:
        dt=np.abs(np.angle(np.exp(1j*(t0[A]-t0[i])))); o=np.argsort(dt)[:6]; w=1.0/(dt[o]+0.03); mv=(Dv[o]*w[:,None]).sum(0)/w.sum()
        b=min(1.0,(1.235-y0[i])/0.03); P[i]=(1-b)*V[i]+b*(V0[i]+mv)
    d2=bytearray(d); o=B['Common_Position'][4]; d2[o:o+len(P)*12]=P.astype('<f4').tobytes(); open(f+'.hg','wb').write(lit(bytes(d2)))
    subprocess.run([sys.executable,'fixnrm.py',f,f+'.hg',f+'.h2'],check=True,capture_output=True); os.remove(f+'.hg'); os.replace(f+'.h2',f)
# 1 jerseys: fitted shape without the hem push, seams welded
jers=[]
for src in sorted(glob.glob('../jm/*-jersey-msh.f1')):
    n=os.path.basename(src); a=('../jm/fit/cap-'+n) if k==0 else ('../body%d/work/a-%s'%(k,n))
    subprocess.run([sys.executable,'weld.py',src,a,O+'/'+pre+n],check=True,capture_output=True); jers.append(O+'/'+pre+n)
    if k: hang('../straight_pkg/cap-'+n,O+'/'+pre+n)
# 2 the narrowest jersey: radius from the body axis per direction and height
NT=96; YS=np.arange(1.00,1.2501,0.01); env=np.full((len(YS),NT),9.0); th=-np.pi+(np.arange(NT)+0.5)*2*np.pi/NT; dirs=np.stack([np.sin(th),np.zeros(NT),np.cos(th)],1)
for f in jers[::2]:
    m=mesh(f)
    for yi,y in enumerate(YS):
        org=np.tile([0,y,ZC],(NT,1)); loc,ray,_=m.ray.intersects_location(org,dirs,multiple_hits=True)
        r=np.full(NT,9.0)
        for l,i in zip(loc,ray): r[i]=min(r[i],np.hypot(l[0],l[2]-ZC))
        env[yi]=np.minimum(env[yi],r)
for t in range(NT):                                   # below the hem (no jersey there): the value at the hem; holes: neighbours
    col=env[:,t]; good=np.where(col<8)[0]
    if len(good): col[:good[0]]=col[good[0]]; col[col>8]=np.interp(np.where(col>8)[0],good,col[good]) if (col>8).any() else col[col>8]
bad=(env>8).all(0); 
if bad.any(): env[:,bad]=np.nanmin(np.where(env>8,np.nan,env))
def limit(P):
    t=np.arctan2(P[:,0],P[:,2]-ZC); ti=((t+np.pi)/(2*np.pi)*NT-0.5)%NT; t0=np.floor(ti).astype(int)%NT; t1=(t0+1)%NT; ft=ti-np.floor(ti)
    yi=np.clip((P[:,1]-YS[0])/0.01,0,len(YS)-1); y0=np.floor(yi).astype(int); y1=np.minimum(y0+1,len(YS)-1); fy=yi-y0
    e=lambda a,b: env[a,b]
    return (e(y0,t0)*(1-ft)+e(y0,t1)*ft)*(1-fy)+(e(y1,t0)*(1-ft)+e(y1,t1)*ft)*fy
# 3 shorts under it
def under(src,fit,out,weldsrc):
    d,B,g=load(fit); V=g('Common_Position','<f4').reshape(-1,3).astype(float); I=g('Game_TriangleConnects','<u2').reshape(-1,3).astype(int)
    ok=(I<len(V)).all(1)&(I[:,0]!=I[:,1])&(I[:,1]!=I[:,2]); T=I[ok]; P=V.copy()
    r=np.hypot(P[:,0],P[:,2]-ZC); u=np.stack([P[:,0],np.zeros(len(P)),P[:,2]-ZC],1)/np.maximum(r,1e-9)[:,None]
    w=np.clip((P[:,1]-1.00)/0.06,0,1); over=np.maximum(r-(limit(P)-0.006),0)*w*(r>0.03); D=-u*over[:,None]
    nb=[set() for _ in P]
    for a,b,c in T:
        for x,y in ((a,b),(b,c),(a,c)): nb[x].add(y); nb[y].add(x)
    D0=D.copy(); D=np.array([0.5*D[i]+0.5*np.mean(D[list(nb[i])],0) if nb[i] else D[i] for i in range(len(P))])
    m0=np.linalg.norm(D0,axis=1); m1=np.linalg.norm(D,axis=1); D=np.where((m1<m0)[:,None],D0,D)
    d2=bytearray(d); o=B['Common_Position'][4]; d2[o:o+len(P)*12]=(P+D).astype('<f4').tobytes(); open(out+'.pre','wb').write(lit(bytes(d2)))
    subprocess.run([sys.executable,'weld.py',weldsrc,out+'.pre',out],check=True,capture_output=True); os.remove(out+'.pre')
    return np.linalg.norm(D,axis=1).max()*1000
mx=0
for src in sorted(glob.glob('../rest/*-bcloth-msh.f1')):
    n=os.path.basename(src)
    if n.startswith(('stock_','hidden')): continue
    fit=('../final2/cap-'+n) if k==0 else ('../body%d/cap%d-%s'%(k,k,n))
    mx=max(mx,under(src,fit,O+'/'+pre+n,fit))
own=['bcloth-1743761967590','bcloth-1803891509734','bcloth-1864021051878','bcloth-1924150594022','bcloth-1984280136166','bcloth-2044409678310'][k]
mo=under(None,'../bt/shorts%d.f1'%k,O+'/'+own+'.f1','../bt/shorts%d.f1'%k)
print('body %d: %d jerseys straight, shorts brought in up to %.0f mm, own shorts %.0f mm'%(k,len(jers),mx,mo))
