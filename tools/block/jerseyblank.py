# jerseyblank.py (run in a folder holding textures/<kit>-tcloth-cm.f1): the jersey pictures without the player name and numbers -> out/<kit>.bc1 + out/jerseys.txt (cloud tool, 11 Dec 2026; needs meshlib.decompress, etcpak, cv2). Deploy out/* to game/mods/theblock/jerseys/. NOTE: after it, jerseys.txt name centre is set to x 270, letter height 40.
import sys,struct,numpy as np
sys.path.insert(0,'/tmp/claude-0/-home-claude/e4390e03-6ad9-5933-b34b-fc00196a0cac/scratchpad/sh3'); from meshlib import decompress
def bc1(data,w,h):
    b=np.frombuffer(data,'<u2').reshape(-1,4); c0=b[:,0].astype(np.uint32); c1=b[:,1].astype(np.uint32); idx=(b[:,2].astype(np.uint32)|(b[:,3].astype(np.uint32)<<16))
    def rgb(c): return np.stack([((c>>11)&31)*255//31,((c>>5)&63)*255//63,(c&31)*255//31],1).astype(np.float32)
    p0,p1=rgb(c0),rgb(c1); gt=(c0>c1)[:,None]
    p2=np.where(gt,(2*p0+p1)/3,(p0+p1)/2); p3=np.where(gt,(p0+2*p1)/3,0)
    pal=np.stack([p0,p1,p2,p3],1)
    sel=np.stack([(idx>>(2*i))&3 for i in range(16)],1)
    px=pal[np.arange(len(b))[:,None],sel].reshape(h//4,w//4,4,4,3).transpose(0,2,1,3,4).reshape(h,w,3)
    return px.astype(np.uint8)
def load(f):
    raw=open(f,'rb').read(); d=decompress(raw)[0] if raw[1]==0xFB else raw
    w,h=struct.unpack('<II',d[704:712]); top=np.frombuffer(d[1152:1152+w*h//2],'>u2').astype('<u2').tobytes()
    return bc1(top,w,h)[::-1].copy(), d
import glob,os,cv2,numpy as np,struct,etcpak,sys
from dec import load,bc1
def fnv(b):
    x=1469598103934665603
    for v in np.frombuffer(b[:len(b)//8*8],'<u8').tolist(): x=((x^v)*1099511628211)&0xFFFFFFFFFFFFFFFF
    return x
BACK=(80,470,262,660); FRONT=(620,915,430,770)
LOCAL=set()
def marks(im,box,thr=40,local=False):
    x0,x1,y0,y1=box; r=im[y0:y1,x0:x1].astype(np.int32)
    if local:
        pad=cv2.copyMakeBorder(im[y0:y1,x0:x1],60,60,60,60,cv2.BORDER_REFLECT); med=cv2.medianBlur(pad,121)[60:-60,60:-60].astype(np.int32)
        m=(np.abs(r-med).max(2)>28).astype(np.uint8); m=cv2.morphologyEx(m,cv2.MORPH_CLOSE,np.ones((5,5),np.uint8))
        m[:6]=0; m[-6:]=0; m[:,:6]=0; m[:,-6:]=0
        n,lab,st,_=cv2.connectedComponentsWithStats(m); keep=np.zeros_like(m); comps=[]
        for i in range(1,n):
            x,y,w,h,a=st[i]
            if a<12 or w>250 and h<12: continue
            keep[lab==i]=1; comps.append((x+x0,y+y0,w,h,a))
        return keep,comps,None
    # cloth = the most common colour of the region (coarse histogram), shading tolerated by thr
    # cloth = the plain patch at the bottom middle of the region (below the number)
    H0,W0=r.shape[:2]; c1=np.median(r[H0-26:H0-6,W0//2-30:W0//2+30].reshape(-1,3),0)
    q=(r//16).reshape(-1,3); key=q[:,0]*256+q[:,1]*16+q[:,2]; vals,cnt=np.unique(key,return_counts=True); k=vals[cnt.argmax()]
    c2=np.median(r.reshape(-1,3)[key==k],0)
    m1=(np.abs(r-c1).max(2)>thr); m2=(np.abs(r-c2).max(2)>thr); cloth=c1 if m1.mean()<=m2.mean() else c2     # (the estimate that calls less of the region lettering)
    m=(m1 if m1.mean()<=m2.mean() else m2).astype(np.uint8)
    if box is BACK: m[:46]=0      # the NBA logo under the collar stays (and never joins the name to the border)
    m=cv2.morphologyEx(m,cv2.MORPH_CLOSE,np.ones((3,3),np.uint8))
    n,lab,st,_=cv2.connectedComponentsWithStats(m); keep=np.zeros_like(m); comps=[]
    H,W=m.shape
    for i in range(1,n):
        x,y,w,h,a=st[i]
        if x<=1 or y<=1 or x+w>=W-1 or y+h>=H-1 or a<12: continue
        keep[lab==i]=1; comps.append((x+x0,y+y0,w,h,a))
    return keep,comps,cloth
out=[]; tiles=[]
os.makedirs('out',exist_ok=True)
for f in sorted(glob.glob('textures/*.f1')):
    code=os.path.basename(f).replace('-tcloth-cm.f1','')
    im,d=load(f); w,h=1024,1024
    top=np.frombuffer(d[1152:1152+w*h//2],'>u2').astype('<u2').tobytes(); m1=np.frombuffer(d[1152+w*h//2:1152+w*h//2+w*h//8],'>u2').astype('<u2').tobytes()
    new=im.copy(); full=np.zeros((1024,1024),np.uint8)
    kb,cb,_=marks(im,BACK,local=code in LOCAL); kf,cf,_=marks(im,FRONT,local=code in LOCAL)
    # front: the number is the lowest group of rows
    rows=np.nonzero(kf.any(1))[0]
    if len(rows):
        gaps=np.nonzero(np.diff(rows)>4)[0]; start=rows[gaps[-1]+1] if len(gaps) else rows[0]
        if rows[-1]-start<60 and len(gaps)>1: start=rows[gaps[-2]+1]
        kf[:start]=0
    full[BACK[2]:BACK[3],BACK[0]:BACK[1]]=kb; full[FRONT[2]:FRONT[3],FRONT[0]:FRONT[1]]=kf
    # the name: back components above the number (the number = tall components)
    tall=[c for c in cb if c[3]>100]; ntop=min([c[1] for c in tall]) if tall else 400
    nm=[c for c in cb if c[1]+c[3]<=ntop+4 and c[3]<90]
    if nm:
        nx0=min(c[0] for c in nm); nx1=max(c[0]+c[2] for c in nm); ny0=min(c[1] for c in nm); ny1=max(c[1]+c[3] for c in nm)
    else: nx0,nx1,ny0,ny1=200,330,300,345
    sel=np.zeros((1024,1024),bool); sel[ny0:ny1,nx0:nx1]=True; px=im[sel&(full>0)]
    col=np.median(px,0).astype(int) if len(px) else np.array([0,0,0])
    mask=cv2.dilate(full,np.ones((9,9),np.uint8))
    new=cv2.inpaint(im,mask,9,cv2.INPAINT_TELEA)
    g=new[::-1].copy(); rgba=np.dstack([g,np.full((1024,1024),255,np.uint8)])
    b=etcpak.compress_bc1(rgba.tobytes(),1024,1024)[:1024*1024//2]
    open('out/%s.bc1'%code,'wb').write(b)
    out.append('%016x %016x %s %d %d %d %d %d %d'%(fnv(top),fnv(m1),code,(nx0+nx1)//2,(ny0+ny1)//2,ny1-ny0,col[0],col[1],col[2]))
    chk=bc1(b,1024,1024)[::-1]; t=cv2.resize(chk,(256,256),interpolation=cv2.INTER_AREA); cv2.putText(t,code,(4,14),cv2.FONT_HERSHEY_SIMPLEX,0.45,(255,0,255),1); cv2.rectangle(t,(nx0//4,ny0//4),(nx1//4,ny1//4),(0,255,0),1); tiles.append(t)
open('out/jerseys.txt','w').write("# The Block: jersey pictures without the player's name and numbers (user 6 / 11 Dec 2026: the back shows YOUR name, no number).\n# hash of the game's picture (level 0, level 1)  file  name centre x y  letter height  letter colour r g b   (1024 picture, top-down)\n"+'\n'.join(out)+'\n')
while len(tiles)%10: tiles.append(np.zeros_like(tiles[0]))
cv2.imwrite('blank.jpg',np.vstack([np.hstack(tiles[i:i+10]) for i in range(0,len(tiles),10)])[:,:,::-1],[cv2.IMWRITE_JPEG_QUALITY,82])
print(out[0]); print(out[40])
# jerseys.sig (v313b): per kit, 32x32 cells x RGB = the mean of the two endpoint colours of every 8th DXT1 block of the game's picture
# (block (4 + 8*gy, 4 + 8*gx), game row order), in the order of jerseys.txt - the renderer finds a created player's jersey by it
# (his jersey picture reaches the graphics card re-made by the game, so its hash is not the file's).
