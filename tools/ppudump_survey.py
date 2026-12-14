import struct,sys,os,glob,collections
D=sys.argv[1]
def load(fn):
    b=open(fn,'rb').read()
    assert b[:8]==b'FFMQPPU1'
    ver,frame,lb,nl=struct.unpack_from('<4I',b,8)
    o=24; lines=[b[o+i*lb:o+(i+1)*lb] for i in range(nl)]; o+=lb*nl
    return frame,lines
rows=[];kinds=collections.Counter()
for fn in sorted(glob.glob(D+'/*.ppu')):
    frame,L=load(fn)
    vis=[l for l in L if not (l[0]&0x80)]
    if not vis: kinds['all forced blank']+=1; rows.append((frame,'blank')); continue
    mode=set(l[2]&7 for l in vis); tm=set(l[56] for l in vis); ts=set(l[57] for l in vis)
    cgadsub=set(l[60] for l in vis); cgwsel=set(l[61] for l in vis); mos=set(l[3] for l in vis)
    win=set((l[58],l[59]) for l in vis); bright=set(l[0]&15 for l in vis)
    var=[]
    for bg in range(4):
        hs=set(struct.unpack_from('<H',l,12+2*bg)[0] for l in vis); vs=set(struct.unpack_from('<H',l,20+2*bg)[0] for l in vis)
        if len(hs)>1 or len(vs)>1: var.append('BG%d(%d,%d)'%(bg+1,len(hs),len(vs)))
    k=('mode'+'/'.join(map(str,sorted(mode))),'TM'+'/'.join('%02x'%x for x in sorted(tm)),'cm'+'/'.join('%02x'%x for x in sorted(cgadsub)),'win'+('Y' if any(a or b for a,b in win) else 'n'),'mos'+('Y' if any(m&0xf for m in mos) else 'n'),'split:'+' '.join(var))
    kinds[k]+=1
    rows.append((frame,k,len(vis),sorted(bright)))
for k,n in kinds.most_common(): print(n,k)
print('---'); 
for r in rows[::12]: print(r)
