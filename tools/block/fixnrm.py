# fixnrm.py <old msh> <new msh (positions changed)> <out> : normals follow the shape change. Normal = old normal + (new smooth geometric normal - old one);
# tangent re-squared against the new normal. Packing (found again 3 Dec): u32 little-endian, x 11 bits, y 11 bits, z 10 bits, signed.
import sys,numpy as np
sys.path.insert(0,'/tmp/claude-0/-home-claude/e4390e03-6ad9-5933-b34b-fc00196a0cac/scratchpad/sh3'); from meshlib import decompress,blocks,TS
def lit(d):
    import sys,os; sys.path.insert(0,os.path.dirname(os.path.abspath(__file__))+"/../face/k14head"); from refpack_lz import refpack_encode; return refpack_encode(bytes(d))   # 3 Dec: plain literal packing freezes the game
def lit_plain_DO_NOT_USE(d):
    out=bytearray([0x10,0xFB])+len(d).to_bytes(3,'big'); p=0
    while len(d)-p>=4:
        n=min(112,(len(d)-p)//4*4); out.append(0xE0|((n>>2)-1)); out+=d[p:p+n]; p+=n
    r=len(d)-p; out.append(0xFC|r); out+=d[p:]; return bytes(out)
def dec(N):
    N=N.astype(np.int64); s=lambda v,b: np.where((v&((1<<b)-1))>=(1<<(b-1)),(v&((1<<b)-1))-(1<<b),v&((1<<b)-1))/float((1<<(b-1))-1)
    return np.stack([s(N,11),s(N>>11,11),s(N>>22,10)],1)
def enc(n):
    n=n/np.maximum(np.linalg.norm(n,axis=1,keepdims=True),1e-12); q=lambda v,b: (np.round(v*((1<<(b-1))-1)).astype(np.int64))&((1<<b)-1)
    return (q(n[:,0],11)|(q(n[:,1],11)<<11)|(q(n[:,2],10)<<22)).astype('<u4')
def load(f):
    raw=open(f,'rb').read(); d=bytearray(decompress(raw)[0] if raw[1]==0xFB else raw); bl,_=blocks(bytes(d)); B={b[0]:b for b in bl}
    g=lambda n,dt: np.frombuffer(bytes(d[B[n][4]:B[n][4]+B[n][1]*B[n][2]*TS[B[n][3]]]),dt); return d,B,g
def geo(V,I):
    key=np.round(V*1e4).astype(np.int64); _,inv=np.unique(key,axis=0,return_inverse=True); inv=inv.ravel()
    fn=np.cross(V[I[:,1]]-V[I[:,0]],V[I[:,2]]-V[I[:,0]]); vn=np.zeros((inv.max()+1,3))
    for k in range(3): np.add.at(vn,inv[I[:,k]],fn)
    G=vn[inv]; return G/np.maximum(np.linalg.norm(G,axis=1,keepdims=True),1e-12),fn
if __name__=='__main__':
    d0,B0,g0=load(sys.argv[1]); d,B,g=load(sys.argv[2])
    V0=g0('Common_Position','<f4').reshape(-1,3).astype(float); V=g('Common_Position','<f4').reshape(-1,3).astype(float); I=g('Game_TriangleConnects','<u2').reshape(-1,3).astype(int)
    G0,f0=geo(V0,I); G1,f1=geo(V,I); N0=dec(g0('Common_Normal','<u4')); T0=dec(g0('Game_Tangents','<u4'))
    N=N0+(G1-G0); N/=np.linalg.norm(N,axis=1,keepdims=True); T=T0-N*(T0*N).sum(1,keepdims=True); T/=np.maximum(np.linalg.norm(T,axis=1,keepdims=True),1e-12)
    o=B['Common_Normal'][4]; d[o:o+len(N)*4]=enc(N).tobytes(); o=B['Game_Tangents'][4]; d[o:o+len(T)*4]=enc(T).tobytes()
    flip=((f0*f1).sum(1)<0).sum(); dot=(N*G1).sum(1)
    print('tangent length before %.3f | triangles flipped by the reshape %d | normal vs surface: mean %.3f min %.3f | normals changed on %d points'%(np.linalg.norm(T0,axis=1).mean(),flip,dot.mean(),dot.min(),(np.abs(N-N0).max(1)>0.02).sum()))
    open(sys.argv[3],'wb').write(lit(bytes(d)))
