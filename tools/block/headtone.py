# headtone.py (cloud tool, 11 Dec 2026; user: "the skin colour of the face needs to be the full colour of the body" on created players and the
# generic ballers).  CAUSE: the 13 Nov skin re-tone was put on every NBA head and on the 11 shared body pictures (torso-27../28..), but NOT
# on the create-a-player / generic HEAD pictures (charplatform cm-<number>.f1, cpsubobjectDB slot 0), so those faces stayed at the stock
# level while their bodies got lighter (x1.25 light skin ... x2 dark skin).  Each head picture has its neck in the bottom band; stock neck
# = stock body of the same tone number (measured, within 10 %).  FIX: every head picture is multiplied per colour channel so that its neck
# equals the INSTALLED body picture of its tone (median), bright end eased so nothing clips.  The eye / mouth box in the corner is left.
# in: skin/list.txt + skin/<head>.f1 (from charplatform.big), skinmod/torso-*.f1 (installed bodies)   out: out/<head>.f1 (-> mods textures)
import numpy as np,os,sys
OUT=os.environ.get('OUTDIR','out'); BODY=os.environ.get('BODYDIR','skinmod')
from PIL import Image
from tone import *
sys.path.insert(0,'/tmp/claude-0/-home-claude/e4390e03-6ad9-5933-b34b-fc00196a0cac/scratchpad/ex'); from fixnrm import lit
L=[l.split() for l in open('skin/list.txt')]
med=lambda a: np.median(a.reshape(-1,3),0)
T1={int(l[2]):med(img(BODY+'/'+l[3])[0]) for l in L if l[1]=='3'}
REF={}
for l in L:
    if l[1]=='0' and l[3].startswith('cm--1885') and int(l[2]) not in REF:
        im,(d,w,h,m,fmt)=img('skin/'+l[3]); REF[int(l[2])]=med(im[int(h*.86):int(h*.97),int(w*.35):])
seen=set(); rep=[]
for l in L:
    if l[1]!='0' or l[3] in seen or l[4]!='ok': continue
    seen.add(l[3]); i=int(l[2]); im,(d,w,h,m,fmt)=img('skin/'+l[3])
    neck=med(im[int(h*.86):int(h*.97),int(w*.35):])
    if not l[3].startswith('cm--1885'):          # the 36 copies of one generic face carry tone number 5 but ARE the tone-7 face (same neck 57,40,26): go by the neck
        i=min(REF,key=lambda k:np.abs(REF[k]-neck).sum())
    g=T1[i]/np.maximum(neck,1)
    x=im.astype(np.float32)*g; x=np.where(x>200,200+55*np.tanh((x-200)/55),x)
    out=np.clip(x,0,255).astype(np.uint8); out[int(h*.87):,:int(w*.13)]=im[int(h*.87):,:int(w*.13)]
    raw=T.encode(Image.fromarray(out),d,w,h,m,fmt); open(OUT+'/'+l[3],'wb').write(lit(raw))
    chk,_=img(OUT+'/'+l[3]); n2=med(chk[int(h*.86):int(h*.97),int(w*.35):])
    rep.append('%-22s tone %2d neck %s -> %s body %s gain %s'%(l[3],i,neck.astype(int),n2.astype(int),T1[i].astype(int),g.round(2)))
open('out/report.txt','w').write('\n'.join(rep)); print(len(rep)); print('\n'.join(rep[:20]))
