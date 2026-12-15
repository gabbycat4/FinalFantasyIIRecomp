"""Airship view: in-place flicker of the map during the eased start, native x4 vs output resolution
(nearest / area sampling), from an FF2_PPUDUMP folder. usage: python3 tools/ff2_airflicker.py <dumpdir>"""
import struct,glob,sys,numpy as np
D=sys.argv[1]; LB,NL=64,224
def load(fn):
    b=open(fn,'rb').read(); n=24
    L=np.frombuffer(b,np.uint8,LB*NL,n).reshape(NL,LB); n+=LB*NL
    cg=np.frombuffer(b,'<u2',256,n); n+=512+512+33
    return L,cg,np.frombuffer(b,'<u2',0x8000,n)
def u(L,o): return L[:,o].astype(int)|L[:,o+1].astype(int)<<8
def s(v): return np.where(v>=32768,v-65536,v)
def s13(v): v=v&0x1fff; return v-8192 if v>=4096 else v
clip=lambda c:(c|~1023) if c&0x2000 else c&1023
def plane(cg,vr):
    y,x=np.mgrid[0:1024,0:1024]
    t=vr[(y>>3)*128+(x>>3)]&0xff; p=vr[t.astype(int)*64+(y&7)*8+(x&7)]>>8
    c=cg[p]; return np.stack([(c&31),(c>>5)&31,(c>>10)&31],-1).astype(np.float32)/31*255
best=[]
for fn in sorted(glob.glob(D+'/*.ppu')):
    L,cg,vr=load(fn)
    if (L[112,2]&7)!=7 or (L[112,0]&0x80): continue
    a=s(u(L,28))
    if len(set(a))<20: continue
    h,v,x0,y0=[s13(int(u(L,o)[112])) for o in (40,42,36,38)]
    P=plane(cg,vr); Y=P.mean(-1)
    cy=(y0)%1024; cx=x0%1024
    W=np.roll(Y,(512-cy,512-cx),(0,1))[300:700,300:724]
    best.append((np.abs(np.diff(W,axis=1)).mean(),fn))
best.sort(); print('airship dumps',len(best),'detail min/med/max',best[0][0],best[len(best)//2][0],best[-1])
def run(fn,S=4,bright=1):
    L,cg,vr=load(fn); a=s(u(L,28)).astype(float); P=plane(cg,vr)
    h,v,x0,y0=[s13(int(u(L,o)[112])) for o in (40,42,36,38)]
    ch,cv=clip(h-x0),clip(v-y0)
    print(fn[-11:],'zoom',a[8],a[112],a[216],'ch,cv',ch,cv)
    ok=np.zeros(NL,bool); ok[8:216]=True
    def nat(sx,sy):
        yy=a*(np.arange(NL)+1)+a*cv+y0*256+sy*256
        xx=a[:,None]*(np.arange(256)+ch)+x0*256+sx*256
        I=P[(np.floor(yy/256).astype(int)&1023)[:,None],np.floor(xx/256).astype(int)&1023]
        return I.repeat(S,0).repeat(S,1)
    oy=(np.arange(NL*S)+.5)/S-.5; A=np.interp(oy,np.arange(NL),a); ox=(np.arange(256*S)+.5)/S-.5
    def hd(sx,sy,area):
        yy=(A*(oy+1+cv))/256+y0+sy+ .5*A/256*0; xx=A[:,None]*(ox+ch)/256+x0+sx
        if not area: return P[(np.floor(yy).astype(int)&1023)[:,None],np.floor(xx).astype(int)&1023]
        w=A/256/S   # map px per output px: box filter of one output pixel (w<1)
        def ax(p,w):
            lo=p-w/2; i=np.floor(lo).astype(int); f=np.clip((lo+w-(i+1))/w,0,1); return i,f
        iy,fy=ax(yy,w); ix,fx=ax(xx,w[:,None]); fy=fy[:,None,None]; fx=fx[...,None]
        iy=iy[:,None]
        g=lambda j,k:P[j&1023,k&1023]
        return (g(iy,ix)*(1-fx)+g(iy,ix+1)*fx)*(1-fy)+(g(iy+1,ix)*(1-fx)+g(iy+1,ix+1)*fx)*fy
    rows=np.arange(8*S,216*S)
    def track(I,pos):   # undo a horizontal move: follow the map
        out=np.empty((len(rows),256*S-300),np.float32); X=np.arange(150,256*S-150)
        for k,r in enumerate(rows):
            q=X-pos*256/A[r]*S
            out[k]=np.interp(q,np.arange(256*S),I[r].mean(-1))
        return out
    for name,f in (('native x4 (now)',nat),('output nearest',lambda x,y:hd(x,y,0)),('output area',lambda x,y:hd(x,y,1))):
        pos=0;T=[]
        for fld in (1,2,3):
            for p in range(4): pos+=fld/4; T.append(track(f(pos,0),pos))
        T=np.array(T); fl=T.std(0)
        n=len(rows)//3
        print(f'{name:16s} in-place flicker (std of brightness, 0-255), first 3 fields: top %.1f middle %.1f bottom %.1f | picture contrast %.1f'%(fl[:n].mean(),fl[n:2*n].mean(),fl[2*n:].mean(),T[0].std()))
run(best[-1][1]); run(best[len(best)//2][1])
