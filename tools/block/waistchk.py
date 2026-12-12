import sys,glob,os; sys.path.insert(0,'.')
import numpy as np,trimesh
from fixnrm import load
def mesh(f):
    _,B,g=load(f); V=g('Common_Position','<f4').reshape(-1,3).astype(float); I=g('Game_TriangleConnects','<u2').reshape(-1,3).astype(int)
    I=I[(I<len(V)).all(1)]; I=I[(I[:,0]!=I[:,1])&(I[:,1]!=I[:,2])&(I[:,0]!=I[:,2])]; return trimesh.Trimesh(V,I,process=False)
def lift(tm,pivot,l):
    V=tm.vertices.copy(); lo=V[:,1].min(); s=(pivot-(lo+l))/(pivot-lo); m=V[:,1]<pivot; V[m,1]=pivot-(pivot-V[m,1])*s; return trimesh.Trimesh(V,tm.faces,process=False)
def out(j,s):
    pts,_=trimesh.sample.sample_surface_even(s,20000); pts=pts[pts[:,1]>j.bounds[0,1]+0.004]
    cp,dist,tid=trimesh.proximity.closest_point(j,pts); h=dist*np.sign(((pts-cp)*j.face_normals[tid]).sum(1)); return pts,h
if __name__=='__main__':
    shL=lift(mesh('../rest/stock_bcloth-1743761967590.f1'),1.05,0.07)
    for jf in sys.argv[1:]:
        j=mesh(jf); b=os.path.basename(jf); code=b.replace('cap-','').split('-jersey')[0]
        r=[]
        for nm,s in (('stock',shL),('own',lift(mesh('../rest/%s-bcloth-msh.f1'%code),1.05,0.07) if os.path.exists('../rest/%s-bcloth-msh.f1'%code) else None)):
            if s is None: continue
            pts,h=out(j,s); r.append('%s shorts: %2d%% of the band under the jersey shows, up to %.1f mm out'%(nm,100*(h>0).mean(),h.max()*1000))
        print(b[:28],' | '.join(r))
