# capfit.py <acc msh> <created-player torso msh> <out> <L|R|B> : an NBA player's accessory re-made for the CREATED player's body (11 Dec 2026).
# The created player has ONE body mesh (torso-1370099812838) and its size comes from the skeleton, so a piece fits a baller of ANY size when
#  (1) every point sits a fixed height above the created player's skin (2.5 mm; pads keep their own relief on top), and
#  (2) every point carries the bone indices / weights of the skin under it (blend of the skin triangle's 3 corners, best 4 bones) -
#      it then moves and scales exactly as the skin does.
# Skin triangles are limited to the piece's own bones and side, so an arm piece never snaps to the chest or a leg piece to the other leg.
import sys,os,numpy as np,trimesh,subprocess
HERE=os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0,HERE); from fixnrm import load,lit
acc,body,out,side=sys.argv[1:5]
d,B,g=load(acc); V=g('Common_Position','<f4').reshape(-1,3).astype(float); I=g('Game_TriangleConnects','<u2').reshape(-1,3).copy()
BI=g('boneindices','u1').reshape(-1,4).copy(); BW=g('boneweights','u1').reshape(-1,4).copy()
_,_,gb=load(body); TV=gb('Common_Position','<f4').reshape(-1,3).astype(float); TI=gb('Game_TriangleConnects','<u2').reshape(-1,3).astype(int)
TBI=gb('boneindices','u1').reshape(-1,4).astype(int); TBW=gb('boneweights','u1').reshape(-1,4).astype(float)
TI=TI[(TI<len(TV)).all(1)]; TI=TI[(TI[:,0]!=TI[:,1])&(TI[:,1]!=TI[:,2])&(TI[:,0]!=TI[:,2])]
name=os.path.basename(acc); pad=any(k in name for k in ('kneepad','hexpads','-knee','calf'))
H=0.003 if pad else 0.0025
ok=(I<len(V)).all(1)&(I[:,0]!=I[:,1])&(I[:,1]!=I[:,2])
sg={'L':1,'R':-1,'B':0}[side]
if sg: bad=ok&~((V[I][:,:,0]*sg>0.0).all(1)); I[bad]=I[bad][:,:1]; ok&=~bad
# the created player's body has NO skin from y 0.87 to 1.10 (the hips, always under the shorts): what a piece has up there is dropped
nos=(V[:,1]>0.86)&(V[:,1]<1.10)&(np.abs(V[:,0])<0.3); bad=ok&nos[I].any(1); I[bad]=I[bad][:,:1]; ok&=~bad
used=np.unique(I[ok])
bones=set(np.unique(BI[used][BW[used]>40]).tolist())
main=TBI[np.arange(len(TV)),TBW.argmax(1)]; tri_ok=np.isin(main[TI],list(bones)).any(1)
V2=V.copy(); BI2=BI.copy(); BW2=BW.copy(); rep=[]
for s in ((1,-1) if sg==0 else (sg,)):
    sel=used[V[used,0]*s>=0] if sg==0 else used
    if not len(sel): continue
    T=TI[tri_ok&((TV[TI][:,:,0]*s>-0.005).all(1))]
    tm=trimesh.Trimesh(TV,T,process=False)
    cp,dist,tid=trimesh.proximity.closest_point(tm,V[sel]); n=tm.face_normals[tid]; h0=dist*np.sign(((V[sel]-cp)*n).sum(1))
    extra=np.clip(h0-np.percentile(h0,20),0,0.022) if pad else 0
    V2[sel]=cp+n*(H+extra)[:,None] if pad else cp+n*H
    bc=trimesh.triangles.points_to_barycentric(tm.triangles[tid],cp); bc=np.clip(bc,0,1); bc/=bc.sum(1,keepdims=True)
    for k,v in enumerate(sel):
        acc_w={}
        for c in range(3):
            tv=T[tid[k]][c]
            for j in range(4):
                if TBW[tv,j]>0: acc_w[TBI[tv,j]]=acc_w.get(TBI[tv,j],0)+bc[k,c]*TBW[tv,j]
        top=sorted(acc_w.items(),key=lambda x:x[1])[-4:]; w=np.array([x[1] for x in top]); w=np.round(w/w.sum()*255).astype(int); w[-1]+=255-w.sum()
        bi=[0]*(4-len(top))+[x[0] for x in top]; bw=[0]*(4-len(top))+w.tolist()
        BI2[v]=bi; BW2[v]=bw
    rep.append((h0.min()*1000,np.median(h0)*1000,h0.max()*1000,(h0<0).mean()*100,np.linalg.norm(V2[sel]-V[sel],axis=1).max()*1000))
# safety: a point that had to travel more than 40 mm, or a triangle turned inside out by the fit, is not trusted - those triangles go
mv=np.linalg.norm(V2-V,axis=1); okT=(I<len(V)).all(1)&(I[:,0]!=I[:,1])&(I[:,1]!=I[:,2]); n_ok=int(okT.sum())
f0=np.cross(V[I[:,1]]-V[I[:,0]],V[I[:,2]]-V[I[:,0]]); f1=np.cross(V2[I[:,1]]-V2[I[:,0]],V2[I[:,2]]-V2[I[:,0]])
drop=okT&(((f0*f1).sum(1)<0)|(mv[I]>0.040).any(1)); I[drop]=I[drop][:,:1]
frac=drop.sum()/max(1,n_ok)
if frac>0.08:
    print('%-28s %s NOT FITTED: %d of %d triangles would have to go (kept as it is)'%(name[:-3],side,drop.sum(),n_ok)); print('      -'); sys.exit(0)
r=np.array(rep)
print('%-28s %s %4d pts  before: %6.1f / %5.1f / %5.1f mm over the skin, %3d%% under it  -> %.1f mm%s  (largest move %.0f mm, %d triangles dropped)'%(name[:-3],side,len(used),r[:,0].min(),r[:,1].mean(),r[:,2].max(),r[:,3].mean(),H*1000,' + relief' if pad else '',r[:,4].max(),int(drop.sum())))
o=B['Common_Position'][4]; d[o:o+len(V2)*12]=V2.astype('<f4').tobytes()
t=B['Game_TriangleConnects'][4]; d[t:t+I.size*2]=I.astype('<u2').tobytes()
o=B['boneindices'][4]; d[o:o+BI2.size]=BI2.astype('u1').tobytes(); o=B['boneweights'][4]; d[o:o+BW2.size]=BW2.astype('u1').tobytes()
open(out+'.tmp','wb').write(lit(bytes(d)))
r2=subprocess.run([sys.executable,HERE+'/fixnrm.py',acc,out+'.tmp',out],check=True,capture_output=True,text=True); print('      '+r2.stdout.strip()[r2.stdout.find('triangles flipped'):][:70]); os.remove(out+'.tmp')
