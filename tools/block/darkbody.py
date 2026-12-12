# darkbody.py (cloud, 11 Dec 2026; user: face / body shades, "different shades up close"): the six DARK shared body pictures of created and
# generic ballers (torso-2778849085926 2783144053222 2791733987814 2796028955110 2800323922406 2804618889702) as installed since the 13 Nov
# re-tone are speckled (dark stock pixels pushed x2-2.4 per pixel with a saturation step: purple / orange dots, orange skin in sunlight).
# Re-made from the STOCK pictures (found again inside charplatform.big, no longer indexed) with ONE gain per colour channel so the picture
# median equals the installed one (same overall level the user chose), bright end eased - the same simple step the heads got (headtone.py).
# in: stock8/<name>.f1, skinmod/<name>.f1 (installed)   out: darkout/<name>.f1
import numpy as np,sys
from PIL import Image
from tone import *
sys.path.insert(0,'/tmp/claude-0/-home-claude/e4390e03-6ad9-5933-b34b-fc00196a0cac/scratchpad/ex'); from fixnrm import lit
med=lambda a: np.median(a.reshape(-1,3),0)
for n in ('torso-2778849085926','torso-2783144053222','torso-2791733987814','torso-2796028955110','torso-2800323922406','torso-2804618889702'):
    s,(d,w,h,m,fmt)=img('stock8/'+n+'.f1'); t,_=img('skinmod/'+n+'.f1'); L=np.array([0.2126,0.7152,0.0722]); g=np.full(3,(med(t)*L).sum()/max((med(s)*L).sum(),1))      # one gain for all three channels: the stock hue is kept (per-channel gains to the installed median made the darkest tones red-orange)
    x=s.astype(np.float32)*g; x=np.where(x>200,200+55*np.tanh((x-200)/55),x); out=np.clip(x,0,255).astype(np.uint8)
    open('darkout/'+n+'.f1','wb').write(lit(T.encode(Image.fromarray(out),d,w,h,m,fmt)))
    c,_=img('darkout/'+n+'.f1'); print(n,'stock',med(s).astype(int),'installed',med(t).astype(int),'new',med(c).astype(int),'gain',g.round(2))
