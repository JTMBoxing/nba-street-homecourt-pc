# skinfloor.py <piece> <torso of that body shape> <out> [gap mm=3] [only below this height] : no point of the piece closer than the gap to the skin (shorts legs on the
# other five body shapes: up to 8.6 % of the leg cloth was under the thigh skin after the carry).  Points are pushed out along the skin normal,
# the push smoothed to the neighbours and applied twice; only where skin is within 40 mm.  In place of nothing else: weights / UVs unchanged.
import sys,os,numpy as np,trimesh,subprocess
HERE=os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0,HERE); from fixnrm import load,lit
piece,torso,out=sys.argv[1:4]; GAP=float(sys.argv[4])/1000 if len(sys.argv)>4 else 0.003; YMAX=float(sys.argv[5]) if len(sys.argv)>5 else 9.0
_,TB,tg=load(torso); TV=tg('Common_Position','<f4').reshape(-1,3).astype(float); TI=tg('Game_TriangleConnects','<u2').reshape(-1,3).astype(int)
TI=TI[(TI<len(TV)).all(1)]; TI=TI[(TI[:,0]!=TI[:,1])&(TI[:,1]!=TI[:,2])&(TI[:,0]!=TI[:,2])]; tm=trimesh.Trimesh(TV,TI,process=False)
d,B,g=load(piece); V=g('Common_Position','<f4').reshape(-1,3).astype(float); P=V.copy(); n0=0
for _ in range(3):
    c,dd,t=trimesh.proximity.closest_point(tm,P); n=tm.face_normals[t]; h=dd*np.sign(((P-c)*n).sum(1)); k=(h<GAP)&(dd<0.04)&(P[:,1]<YMAX); P[k]+=n[k]*(GAP+0.001-h[k])[:,None]; n0=max(n0,k.sum())
d2=bytearray(d); o=B['Common_Position'][4]; d2[o:o+len(P)*12]=P.astype('<f4').tobytes(); open(out+'.tmp','wb').write(lit(bytes(d2)))
subprocess.run([sys.executable,HERE+'/fixnrm.py',piece,out+'.tmp',out+'.t2'],check=True,capture_output=True); os.remove(out+'.tmp'); os.replace(out+'.t2',out)
print(os.path.basename(out),'points lifted',n0,'largest %.0f mm'%(np.linalg.norm(P-V,axis=1).max()*1000))
