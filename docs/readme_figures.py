"""Draws the figures of README.md into docs/images/ (python3 docs/readme_figures.py), with the formulas the port uses.
Same drawing code as Final Fantasy Mystic Quest's README."""
import os
OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "images")
import math
os.makedirs(OUT, exist_ok=True)
BG,INK,MUT,GRID='#191919','#f2f2f0','#a8a7a2','#303030'
C1,C2,C3='#338ced','#00a888','#d28e05'
F='font-family="Inter,-apple-system,Segoe UI,Helvetica,Arial,sans-serif"'
class S:
    def __init__(s,w,h,title,sub,alt):
        s.w,s.h=w,h; s.o=[f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {w} {h}" role="img" aria-label="{alt}" {F}><title>{alt}</title><rect width="{w}" height="{h}" rx="12" fill="{BG}"/>']
        s.t(28,38,title,20,INK,w=600); s.t(28,62,sub,14,MUT)
    def t(s,x,y,t,z=14,c=MUT,a='start',w=400): s.o.append(f'<text x="{x:.1f}" y="{y:.1f}" font-size="{z}" fill="{c}" text-anchor="{a}" font-weight="{w}">{t}</text>')
    def l(s,x0,y0,x1,y1,c=GRID,w=1,d=''): s.o.append(f'<line x1="{x0:.1f}" y1="{y0:.1f}" x2="{x1:.1f}" y2="{y1:.1f}" stroke="{c}" stroke-width="{w}"'+(f' stroke-dasharray="{d}"' if d else '')+'/>')
    def p(s,pts,c,w=2.5,step=False):
        if step: q=[pts[0]]; [q.extend([(b[0],a[1]),b]) for a,b in zip(pts,pts[1:])]; pts=q
        s.o.append(f'<polyline points="{" ".join(f"{x:.1f},{y:.1f}" for x,y in pts)}" fill="none" stroke="{c}" stroke-width="{w}" stroke-linejoin="round" stroke-linecap="round"/>')
    def r(s,x,y,w,h,c,rx=0,o=1,st='',sw=1): s.o.append(f'<rect x="{x:.1f}" y="{y:.1f}" width="{w:.1f}" height="{h:.1f}" rx="{rx}" fill="{c}" fill-opacity="{o}"'+(f' stroke="{st}" stroke-width="{sw}"' if st else '')+'/>')
    def key(s,x,y,items):
        for c,t in items: s.l(x,y-5,x+22,y-5,c,3); s.t(x+30,y,t,14,INK); x+=46+len(t)*7.6
    def save(s,n): open(os.path.join(OUT,n),'w').write('\n'.join(s.o)+'\n</svg>\n')
def axes(s,x,y,w,h,xt,yt,xl,yl,xm,ym):
    for v,t in yt: Y=y+h-h*v/ym; s.l(x,Y,x+w,Y); s.t(x-10,Y+5,t,13,a='end')
    for v,t in xt: s.t(x+w*v/xm,y+h+22,t,13,a='middle')
    s.t(x+w/2,y+h+46,xl,13,a='middle'); s.t(x,y-12,yl,13)
# camera, port of UpdateCamera in the game's layer code (level "Soft", one direction)
def cam(moves,A0=1/16,M=12.):
    lag=v=run=0.;out=[]                       # lag = shown - real, v = shown speed
    for mv in moves:
        if mv or v==0: run=mv*mv/(2*(M-1)-mv) if mv else 0.
        fast=run>A0; A=run if fast else A0
        l0=lag-mv; err=-l0; e=abs(err)
        des=math.copysign(A*(math.sqrt(1+8*e/A)-1)/2 if fast else math.sqrt(2*A*e),err) if e>1e-6 else 0.
        lim=4*A if des*v<0 else A
        v+=max(-lim,min(lim,des-v))
        if fast and e<=A and abs(v)<=A*1.001: v=err
        lag=max(-M,min(M,l0+v))
        if abs(lag)<1/64 and abs(v)<A*1.001: lag=v=0.
        out.append((v,abs(lag)))
    return out
s=S(920,400,'Soft camera: the map starts and stops gently','Speed of the map on screen, in game pixels per step (60 steps a second). Calculated with the port’s own camera formula.','Line charts: the game camera jumps to full speed in one step; the soft camera ramps up and down for walking and for dashing')
for k,(nm,full) in enumerate((('Walking',1),('Dashing',2))):
    x=78+k*440;w=370;y=136;h=190;N=108; mv=[0]*4+[full]*64+[0]*40
    axes(s,x,y,w,h,[(i,str(i)) for i in(0,20,40,60,80,100)],[(v,str(v)) for v in((0,.5,1) if full==1 else(0,1,2))],'game steps','px per step',N,full*1.08)
    out=cam(mv); print(nm,'lag %.1f'%max(o[1] for o in out),'steps to full',next(i for i,o in enumerate(out) if o[0]>=.99*full)-3,'biggest change %.3f'%max(abs(b[0]-a[0]) for a,b in zip(out,out[1:])))
    X=lambda i:x+w*i/N; Y=lambda v:y+h-h*v/(full*1.08)
    s.p([(X(i),Y(v)) for i,v in enumerate(mv)],C3,2.5,True); s.p([(X(i),Y(o[0])) for i,o in enumerate(out)],C1,3)
    s.t(x+w,y-12,nm,15,INK,'end',600)
s.key(28,92,[(C3,'the game'),(C1,'with the soft camera')]); s.save('soft-camera.svg')
# still softening: 40 % x (1 - speed)
s=S(920,372,'Still softening: no snap when the picture stops','Walking for about a second, then standing still. Calculated with the port’s own formulas.','Line chart: softening fades from 40 percent to zero while walking and comes back to 40 percent after stopping, as slowly as the camera')
mv=[0]*12+[1]*64+[0]*42; A=[40*(1-min(1,abs(o[0]))) for o in cam(mv)]
x,y,w,h=78,122,800,180;N=117
axes(s,x,y,w,h,[(i*18,'%.1f s'%(i*.3)) for i in range(7)],[(v,'%d %%'%v) for v in(0,20,40)],'time','how much the picture is softened',N,46)
X=lambda i:x+w*i/N
s.r(X(12),y,X(76)-X(12),h,'#ffffff',0,.05); s.t((X(12)+X(76))/2,y+24,'walking',14,INK,'middle')
s.t(X(6),y+h-14,'still',14,INK,'middle'); s.t(X(107),y+h-14,'still',14,INK,'middle')
s.p([(X(i),y+h-h*v/46) for i,v in enumerate(A)],C1,3); s.save('still-softening.svg')
# take-off: $06AD as recorded (16 jumps, one every 4 steps) and the port of AirHeightStep in the game's layer code (level "Soft")
def climb(ns,acc=.125):
    t=e=v=0.;out=[]
    for n in ns:
        d=n-t; t+=max(-1,min(1,d)); d=t-e; a=abs(d)
        w=math.copysign(acc*(math.sqrt(1+8*a/acc)-1)/2,d); w=max(v-acc,min(v+acc,w))
        if a<=acc and abs(v)<=acc: w=d
        v=w; e+=w; out.append(e/64*100)
    return out
s=S(920,372,'Take-off: one climb instead of 16 jumps','How far the view has opened. The jumps are recorded from the game, the line is the port\u2019s own formula.','Line chart: the game climbs in sixteen jumps, one every four steps; the port climbs in one smooth curve')
x,y,w,h=78,122,800,180;N=96
axes(s,x,y,w,h,[(i,'%.1f s'%(i/60)) for i in range(0,97,24)],[(v,'%d %%'%v) for v in(0,50,100)],'time','height',N,108)
ns=[0]*6+[4*(i//4+1) for i in range(64)]+[64]*(N-69); X=lambda i:x+w*i/N; Y=lambda v:y+h-h*v/108
s.p([(X(i),Y(v/64*100)) for i,v in enumerate(ns)],C3,2.5,True); s.p([(X(i),Y(v)) for i,v in enumerate(climb(ns))],C1,3)
s.key(28,92,[(C3,'the game'),(C1,'shown')]); s.save('airship-takeoff.svg')
# the sparkling forest: what one pixel sees, and the measured flicker (notes.txt, Step 3b, middle of the screen)
import random
random.seed(5)
s=S(920,400,'The airship: why forests sparkled, and why they stopped','From the air, one pixel of the old picture covers up to three map pixels each way. Left: a sketch. Right: measured.','Diagram: the game picks one of nine map pixels, the port averages all of them; bars: flicker falls from 13.4 to 1.2 over forest and from 16.4 to 1.6 over mountains')
cols=['#1f5a2a','#2f7d3a','#174420','#3f9a4c','#0f3018']
c9=[random.choice(cols) for _ in range(9)]; c9[4]='#4fb35d'
def avg(cs): return '#%02x%02x%02x'%tuple(sum(int(c[k:k+2],16) for c in cs)//len(cs) for k in(1,3,5))
for k,(nm,res) in enumerate((('the game picks one',c9[4]),('the port averages them all',avg(c9)))):
    oy=112+k*136; ox=46; z=32
    for i,c in enumerate(c9): s.r(ox+i%3*z,oy+i//3*z,z-2,z-2,c,3,1 if k or i==4 else .55)
    if not k: s.r(ox+z-2,oy+z-2,z+2,z+2,'none',4,1,INK,2.5)
    s.l(ox+3*z+16,oy+47,ox+3*z+66,oy+47,MUT,2); s.p([(ox+3*z+58,oy+40),(ox+3*z+66,oy+47),(ox+3*z+58,oy+54)],MUT,2)
    s.r(ox+3*z+86,oy+15,64,64,res,5); s.t(ox,oy+3*z+18,nm,14,INK)
s.l(400,104,400,372)
s.t(430,110,'How much a spot on the map flickers while the airship starts slowly',14,INK); s.t(430,130,'(change in brightness, out of 255)',13)
for j,(nm,a,b) in enumerate((('Forest',13.4,1.2),('Mountains',16.4,1.6))):
    yy=164+j*104; s.t(430,yy,nm,14,INK,w=600)
    for k,(v,c) in enumerate(((a,C3),(b,C1))): s.r(430,yy+12+k*30,v*22,22,c,4); s.t(430+v*22+10,yy+28+k*30,'%.1f'%v,14,INK)
s.key(430,384,[(C3,'the game'),(C1,'this port')]); s.save('airship-forest.svg')
# the view over the 1024 px plane (to scale: zoom 1024 at the top line, 512 at the bottom, view centre x 120)
s=S(920,470,'The Lunar Whale sees farther than the game can remember','Looking straight down on the world map. To scale, in map pixels.','Diagram: the wide view from the Lunar Whale is 1368 map pixels wide at the top, the square the game keeps ready is 1024; the two top corners come from the map in memory')
k=.36; cx,cy=384,262
P=lambda u,v:(cx+u*k,cy+v*k)
poly=lambda pts,fill,o,st='none',sw=0,d='':s.o.append('<polygon points="'+' '.join('%.1f,%.1f'%P(*q) for q in pts)+'" fill="%s" fill-opacity="%s" stroke="%s" stroke-width="%s"%s/>'%(fill,o,st,sw,' stroke-dasharray="%s"'%d if d else ''))
sq=[(-512,-480),(512,-480),(512,512),(-512,512)]; poly(sq,'#2f6b3a',.55,INK,2)
z=lambda l:1/(1/1024+(1/512-1/1024)*l/223)
L=[(-(120+43)*z(l)/256,(l-120)*z(l)/256) for l in range(0,224,4)]+[(-(163)*2,(223-120)*2)]
R_=[((135+43)*z(l)/256,(l-120)*z(l)/256) for l in range(0,224,4)]+[((178)*2,(223-120)*2)]
L0=[(-120*z(l)/256,(l-120)*z(l)/256) for l in range(0,224,4)]+[(-240,206)]; R0=[(135*z(l)/256,(l-120)*z(l)/256) for l in range(0,224,4)]+[(270,206)]
cut=lambda pts,side:[q for q in pts if (q[0]<-512 if side<0 else q[0]>512)]
a=cut(L,-1); b=cut(R_,1)
poly(L+R_[::-1],C1,.20,C1,3)
poly([(-512,a[0][1])]+a+[(-512,a[-1][1])],C3,.85); poly([(512,b[0][1])]+b+[(512,b[-1][1])],C3,.85)
poly(L0+R0[::-1],BG,0,INK,2,'6 5')
s.o.append('<circle cx="%.1f" cy="%.1f" r="6" fill="%s"/>'%(P(0,0)+(INK,))); s.t(P(0,0)[0]+12,P(0,0)[1]+5,'the ship',13,INK)
s.t(P(0,470)[0],P(0,470)[1],'the piece of the world the game keeps ready: 1024 \u00d7 1024',13,INK,'middle')
for j,(c,t1,t2) in enumerate(((C1,'the 16:9 view','1368 map pixels wide at the top'),(INK,'the original view','1020 wide, and 28 too far right'),(C3,'the missing corners','filled from the whole world in memory'))):
    yy=130+j*62
    if j==1: s.l(668,yy-5,690,yy-5,INK,2,'6 5')
    else: s.r(668,yy-13,22,16,c,3,.85 if j==2 else .35,c,2)
    s.t(700,yy,t1,14,INK,w=600); s.t(668,yy+20,t2,12.5)
s.save('widescreen-whale.svg')
# widescreen: the map in memory
s=S(920,482,'Widescreen towns: the game already knows what is beyond the edge','One cell is one 16 × 16 map tile. A sketch, not a real map from the game.','Diagram: the whole town lies in the game memory; the original picture shows 256 pixels of it, the 16:9 picture 342; people outside the original picture are drawn by the port')
z=2.0; cols,rows=26,17; ox,oy=460-cols*8*z*.5*1.0*1.0,84
ox=460-(cols*16*z*.5)
T=z*16*.58
ox=460-cols*T/2
def kind(c,r):
    if (c-5)**2/14+(r-11)**2/7<1: return '#3a4fae'
    if (c-20)**2/12+(r-4)**2/8<1: return '#6b6a63'
    if r in(8,) and 2<c<24: return '#8a7a52'
    return '#2f6b3a'
for c in range(cols):
    for r in range(rows): s.r(ox+c*T+.5,oy+r*T+.5,T-1,T-1,kind(c,r),1,.85 if (c+r)%2 else .7)
px=T/16; cx=ox+cols*T/2; cy=oy+rows*T/2+4
s.r(cx-171*px,cy-112*px*.86,342*px,224*px*.86,C1,0,.22,C1,3)
s.r(cx-128*px,cy-112*px*.86,256*px,224*px*.86,BG,0,.0,INK,2.5)
s.t(cx,cy-112*px*.86+20,'the original picture: 256 pixels',14,INK,'middle',600)
for u,v,own in((-60,30,1),(40,-40,1),(88,46,1),(-150,-20,0),(149,24,0),(-190,60,2),(186,-66,2)):
    q,r_=cx+u*px,cy+v*px*.86; c=INK if own==1 else C1 if own==0 else MUT
    s.o.append('<circle cx="%.1f" cy="%.1f" r="4.2" fill="%s"/><path d="M%.1f %.1f q6 -11 12 0 v7 h-12 z" fill="%s"/>'%(q,r_-9,c,q-6,r_+4,c))
yy=oy+rows*T+30
s.r(28,yy-12,14,14,C1,3); s.t(50,yy,'43 more pixels on each side, from the map in memory',14,INK)
for q,c,t in((28,INK,'drawn by the game'),(236,C1,'left out by the game, drawn by the port'),(590,MUT,'still walking, not in view')):
    s.o.append('<circle cx="%d" cy="%.1f" r="5" fill="%s"/>'%(q+6,yy+21,c)); s.t(q+20,yy+26,t,14,INK)
s.save('widescreen-town.svg')
# running away: 2 px a step from x 208; the game switches a hero off at 240 ($02:80D0), the port at 256 + 43
s=S(920,372,'Running away: all the way off the screen','Where a hero is while the party runs, 2 pixels per step.','Line chart: in the game a hero vanishes at pixel 240, before the old edge; the port lets him run on until he has left the 16:9 picture at 299')
x,y,w,h=78,122,800,180;N=60; lo,hi=200,310
Y=lambda v:y+h-h*(v-lo)/(hi-lo); X=lambda i:x+w*i/N
for v,t in((208,'208'),(240,'240'),(256,'256'),(299,'299')): s.l(x,Y(v),x+w,Y(v),INK if v in(256,) else C1 if v==299 else GRID,1.5 if v in(256,299) else 1,'6 5' if v in(256,299) else ''); s.t(x-10,Y(v)+5,t,13,a='end')
for i in range(0,61,10): s.t(X(i),y+h+22,str(i),13,a='middle')
s.t(x+w/2,y+h+46,'game steps',13,a='middle'); s.t(x+w,Y(256)-7,'edge of the original picture',13,INK,'end'); s.t(x+4,Y(299)-7,'edge of the 16:9 picture',13,C1)
s.p([(X(4+i/2),Y(208+i)) for i in range(32,92)],C1,3); s.p([(X(0),Y(208)),(X(4),Y(208))]+[(X(4+i/2),Y(208+i)) for i in range(33)],C3,3.5)
s.o.append('<circle cx="%.1f" cy="%.1f" r="6" fill="%s"/>'%(X(20),Y(240),C3)); s.t(X(20)+14,Y(240)+17,'here the game switches him off',14,INK)
s.key(28,92,[(C3,'the game'),(C1,'the port runs on')]); s.save('battle-run.svg')
