"""Adds one top-level element to a BXML file. Every existing string stays byte for byte as it was."""
import struct
def read(d):
    pool,n=struct.unpack_from('>I',d,8)[0],struct.unpack_from('>I',d,16)[0]
    nodes=[list(struct.unpack_from('>IIiiIIi',d,0x20+k*28)) for k in range(n)]
    na=sum(x[5] for x in nodes);at=0x20+n*28
    return d[:0x20],nodes,[struct.unpack_from('>II',d,at+8*i) for i in range(na)],d[pool:],d[at+8*na:pool]
def write(head,nodes,attrs,pool,gap):
    b=bytearray(head)+b''.join(struct.pack('>IIiiIIi',*x) for x in nodes)+b''.join(struct.pack('>II',*a) for a in attrs)+gap
    p=len(b);b+=pool;struct.pack_into('>I',b,4,len(b));struct.pack_into('>I',b,8,p);struct.pack_into('>I',b,16,len(nodes))
    return bytes(b)
def tree(d,enc,root):
    """The top-level element number `root` as (name, [(attribute, value)], children)."""
    head,nodes,attrs,pool,gap=read(d);k=0
    for _ in range(root): k=nodes[k][2]
    S=lambda o:pool[o:pool.find(b'\0',o)].decode(enc)
    def el(k):
        n,c,q=nodes[k],[],nodes[k][3]
        while q>0: c.append(el(q));q=nodes[q][2]
        return S(n[0]),[(S(a),S(b)) for a,b in attrs[n[6]:n[6]+n[5]]] if n[5] else [],c
    return el(k)
def append(d,el,root=0):
    """`el` as the last child of top-level element number `root`."""
    head,nodes,attrs,pool,gap=read(d);tail=len(pool)-len(pool.rstrip(b'\0'));pool=bytearray(pool);seen={}
    def st(t):
        t=t.encode('cp932')+b'\0'
        if t not in seen:
            i=pool.find(b'\0'+t);
            if i>=0: seen[t]=i+1
            else: seen[t]=len(pool);pool.extend(t)
        return seen[t]
    k=0
    for _ in range(root): k=nodes[k][2]
    k=nodes[k][3]
    while nodes[k][2]>0: k=nodes[k][2]
    nodes[k][2]=len(nodes)
    def add(e,depth):
        k=len(nodes);n,a,c=e;nodes.append([st(n),depth,-1,k+1 if c else -1,0,len(a),len(attrs) if a else -1])
        attrs.extend((st(x),st(y)) for x,y in a);prev=None
        for q in c:
            i=add(q,depth+1)
            if prev is not None: nodes[prev][2]=i
            prev=i
        return k
    add(el,1);pool.extend(bytes(-len(pool)%16));return write(head,nodes,attrs,bytes(pool),gap)
