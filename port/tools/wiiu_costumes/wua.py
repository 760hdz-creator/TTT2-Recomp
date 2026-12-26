"""Reader for .wua (ZArchive): python wua.py <file> ls"""
import struct,sys
try: from compression import zstd as _z; dec=_z.decompress
except ImportError:
    import zstandard; dec=lambda b: zstandard.ZstdDecompressor().decompress(b,max_output_size=65536)
class Wua:
    def __init__(s,p):
        s.f=open(p,'rb'); s.f.seek(-144,2); b=s.f.read(144)
        sec=struct.unpack('>12Q',b[:96]); ver,mag=struct.unpack('>II',b[136:144]); assert mag==0x169f52d6,hex(mag)
        rd=lambda i:(s.f.seek(sec[i*2]),s.f.read(sec[i*2+1]))[1]
        s.data=sec[0]; s.rec=rd(1); s.names=rd(2); t=rd(3); s.t=[struct.unpack('>4I',t[i:i+16]) for i in range(0,len(t),16)]
        s.files={}; s.cache={}; s._walk(0,'')
    def _name(s,o):
        n=s.names[o]; o+=1
        if n&0x80: n=(n&0x7f)|(s.names[o]<<7); o+=1
        return s.names[o:o+n].decode('utf8','replace')
    def _walk(s,i,p):
        a,b,c,d=s.t[i]
        for k in range(b,b+c):
            e=s.t[k]; q=p+s._name(e[0]&0x7fffffff)
            if e[0]>>31: s.files[q]=(e[1]|((e[3]&0xffff)<<32), e[2]|((e[3]>>16)<<32))
            else: s._walk(k,q+'/')
    def _block(s,n):
        if n in s.cache: return s.cache[n]
        r=s.rec[n//16*40:n//16*40+40]; base=struct.unpack('>Q',r[:8])[0]; z=[x+1 for x in struct.unpack('>16H',r[8:])]
        s.f.seek(s.data+base+sum(z[:n%16])); b=s.f.read(z[n%16]); b=b if len(b)==65536 else dec(b)
        if len(s.cache)>256: s.cache.clear()
        s.cache[n]=b; return b
    def read(s,p,off=0,n=None):
        o,sz=s.files[p]; n=sz-off if n is None else min(n,sz-off); o+=off; out=bytearray()
        while n>0:
            b=s._block(o>>16)[o&65535:][:n]; out+=b; o+=len(b); n-=len(b)
        return bytes(out)
if __name__=='__main__':
    w=Wua(sys.argv[1])
    for k,(o,z) in w.files.items(): print(z,k)
