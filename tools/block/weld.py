# weld.py <source msh> <reshaped msh> <out> : points that sit at the SAME place in the source mesh (the two sides of a texture seam) are put at
# the same place again (11 Dec 2026, user: "the left side of the jersey is split not connecting" - the fit moved each side of the side seam
# on its own, up to several mm apart).  Each such group goes to the mean of its members; normals follow (fixnrm.py).
import sys,os,numpy as np,subprocess
HERE=os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0,HERE); from fixnrm import load,lit
src,fit,out=sys.argv[1:4]
_,B0,g0=load(src); V0=g0('Common_Position','<f4').reshape(-1,3).astype(float)
d,B,g=load(fit); V=g('Common_Position','<f4').reshape(-1,3).astype(float).copy()
key=np.round(V0*2e4).astype(np.int64); _,inv,cnt=np.unique(key,axis=0,return_inverse=True,return_counts=True); inv=inv.ravel()
sm=np.zeros((inv.max()+1,3)); np.add.at(sm,inv,V); mean=sm/cnt[:,None]; gap=np.linalg.norm(V-mean[inv],axis=1); V=mean[inv]
o=B['Common_Position'][4]; d[o:o+len(V)*12]=V.astype('<f4').tobytes(); open(out+'.tmp','wb').write(lit(bytes(d)))
subprocess.run([sys.executable,HERE+'/fixnrm.py',src,out+'.tmp',out],check=True,capture_output=True); os.remove(out+'.tmp')
print('%-30s seam points %d, widest split closed %.1f mm'%(os.path.basename(fit)[:-3],(cnt[inv]>1).sum(),2*gap.max()*1000))
