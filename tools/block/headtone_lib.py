import sys,numpy as np,glob,os,struct,colorsys,cv2,pickle
sys.path.insert(0,'/tmp/claude-0/-home-claude/e4390e03-6ad9-5933-b34b-fc00196a0cac/scratchpad/face/k14head'); sys.path.insert(0,'/tmp/claude-0/-home-claude/e4390e03-6ad9-5933-b34b-fc00196a0cac/scratchpad/sh3')
import textools2 as T
def img(f):
    d,w,h,m,fmt=T.load(open(f,'rb').read()); return np.array(T.to_image(d,w,h,fmt)),(d,w,h,m,fmt)
def hsv(a): return cv2.cvtColor((a.reshape(-1,1,3)/255).astype(np.float32),cv2.COLOR_RGB2HSV).reshape(-1,3)   # H 0..360, S,V 0..1
def rgb(h): return (cv2.cvtColor(h.reshape(-1,1,3).astype(np.float32),cv2.COLOR_HSV2RGB).reshape(-1,3)*255)
