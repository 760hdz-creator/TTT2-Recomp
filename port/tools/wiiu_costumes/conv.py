import struct
M={0x0302:0x0401,0x0200:0x0102,0x0303:0x0202,0x0103:0x0002,0x0405:0x0002,0x0301:0x0200,0x0101:0x0000,0x0204:0x0004}
def mats(d):
    """offsets of every material in a NUD"""
    n=struct.unpack_from('>H',d,0xA)[0];at=0x30+n*0x30;o=set()
    np_=sum(struct.unpack_from('>H',d,0x30+i*0x30+0x2A)[0] for i in range(n))
    for i in range(np_):
        o|={t for t in struct.unpack_from('>4i',d,at+i*0x30+0x10) if t>0}
    return sorted(o)
def nud(d,learn=None):
    b=bytearray(d);b[:4]=b'NDXR'
    for m in mats(d):
        for j in range(100,116):
            p=m+(j-100)*2;v=struct.unpack_from('>H',d,p)[0]
            if learn is not None: learn(j,v,p)
            if (j,v) in MJ: struct.pack_into('>H',b,p,MJ[j,v])
        for k in range(struct.unpack_from('>H',d,m+0xA)[0]):
            for j in range(4,12):
                p=m+0x20+k*0x18+j*2;v=struct.unpack_from('>H',d,p)[0]
                if learn is not None: learn(j,v,p)
                if (j,v) in MJ: struct.pack_into('>H',b,p,MJ[j,v])
    colours(d,b)
    return bytes(b)
def colours(d,b):
    """Vertex colours: RGBA bytes on the Wii U, ABGR on the 360. The game's shaders read alpha as a push towards the
    camera (7F: none, 00: about 300 units back, FF: 300 nearer), so the order decides which layer of cloth is in front."""
    n=struct.unpack_from('>H',d,0xA)[0]
    count=sum(struct.unpack_from('>H',d,0x30+i*0x30+0x2A)[0] for i in range(n))
    clump=0x30+struct.unpack_from('>i',d,0x10)[0]+struct.unpack_from('>i',d,0x14)[0]
    for i in range(count):
        h=0x30+(n+i)*0x30
        at,(verts,kind,uv)=clump+struct.unpack_from('>i',d,h+4)[0],struct.unpack_from('>HBB',d,h+12)
        if not uv&15: continue
        if kind in PLAIN and uv&15==2:         # effect models: no bones, everything in one block
            step=PLAIN[kind]+4+4*(uv>>4)
            for v in range(at+PLAIN[kind],at+verts*step,step): b[v:v+4]=d[v:v+4][::-1]
            continue
        if uv&15!=2 or not kind&0xF0: raise ValueError('vertex layout %02x %02x has colours this converter does not know'%(kind,uv))
        step=4+4*(uv>>4)
        for v in range(at,at+verts*step,step): b[v:v+4]=d[v:v+4][::-1]
PLAIN={6:20,7:36}                          # bytes of the position and the half float normals, before the colour
MJ={}
