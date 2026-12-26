import re,glob,sys,json
b=open("C:/ttt2/re/decrypted/Default_patched_tu3.bin","rb").read()
def cstr(va):
    off=va-0x82000000
    if not (0x400<=off<0x203000): return None
    e=b.find(b"\0",off)
    s=b[off:e]
    return s.decode("latin1") if 0<len(s)<80 and all(32<=c<127 for c in s) else None
A=re.compile(r"ctx\.r(\d+)\.s64 = (-?\d+);")
B=re.compile(r"ctx\.r(\d+)\.s64 = ctx\.r(\d+)\.s64 \+ (-?\d+);")
M=re.compile(r"ctx\.r(\d+)\.u64 = ctx\.r(\d+)\.u64;")
S=re.compile(r"PPC_STORE_U32\(ctx\.r(\d+)\.u32 \+ (-?\d+), ctx\.r(\d+)\.u32\);")
out={}
for f in glob.glob("C:/ttt2/re/ppc/ppc_recomp.*.cpp"):
    txt=open(f).read()
    if "sub_82A6F5E8(ctx, base);" not in txt: continue
    reg={};mem={};impl=None;sig=None;fn=None
    for line in txt.split("\n"):
        line=line.strip()
        if line.startswith("PPC_FUNC_IMPL"): reg={};mem={};impl=None;fn=line; continue
        m=A.fullmatch(line)
        if m: reg[int(m[1])]=int(m[2])&0xffffffff; continue
        m=B.fullmatch(line)
        if m:
            if isinstance(reg.get(int(m[2])),int): reg[int(m[1])]=(reg[int(m[2])]+int(m[3]))&0xffffffff
            elif int(m[2])==1: reg[int(m[1])]=("sp",int(m[3]))
            else: reg.pop(int(m[1]),None)
            continue
        m=M.fullmatch(line)
        if m:
            if int(m[2]) in reg: reg[int(m[1])]=reg[int(m[2])]
            else: reg.pop(int(m[1]),None)
            continue
        m=S.fullmatch(line)
        if m:
            if int(m[1])==1 and int(m[3]) in reg: mem[int(m[2])]=reg[int(m[3])]
            continue
        if line=="sub_82A802F0(ctx, base);":
            r5=reg.get(5); sig=reg.get(4)
            impl=mem.get(r5[1]) if isinstance(r5,tuple) else None
        elif line=="sub_82A6F5E8(ctx, base);":
            r4=reg.get(4)
            name=cstr(r4) if isinstance(r4,int) else None
            if name: out[name]=(impl,sig,fn)
            impl=None
        elif line.endswith("(ctx, base);") and line.startswith("sub_"):
            for k in (3,4,5,6,7,8,9,10,11,12,0): reg.pop(k,None)
print(len(out))
json.dump({k:[hex(v[0]) if isinstance(v[0],int) else None, hex(v[1]) if isinstance(v[1],int) else None, v[2]] for k,v in out.items()}, open(sys.argv[1],"w"), indent=0)
for k in sys.argv[2:]:
    for n,v in out.items():
        if re.search(k,n): print(n, hex(v[0]) if isinstance(v[0],int) else v[0], hex(v[1]) if isinstance(v[1],int) else v[1], v[2])
