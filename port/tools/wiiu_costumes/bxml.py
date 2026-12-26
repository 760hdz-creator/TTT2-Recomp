"""The game's binary XML ('BXML'): big-endian, a node table, an attribute table and a string pool.

    0x00 'BXML'   0x04 size - 8   0x08 string pool offset   0x10 node count
    0x20 nodes, 28 bytes each: name, depth, next sibling, first child, 0, attribute count, first attribute
         (name is an offset in the string pool; -1 for no sibling or child)
    then attributes, 8 bytes each: name, value (offsets in the string pool), up to the string pool

parse() gives the root as (name, {attribute: value}, [children]); text is Shift-JIS on Xbox 360 and UTF-8 on Wii U.
"""
import struct


def parse(d, encoding="shift_jis"):
    assert d[:4] == b'BXML', 'not a BXML file'
    pool = struct.unpack_from('>I', d, 8)[0]
    count = struct.unpack_from('>I', d, 0x10)[0]
    attrs = 0x20 + count * 28
    cache = {}

    def text(off):
        if off not in cache:
            a = pool + off
            cache[off] = d[a:d.index(b'\0', a)].decode(encoding, 'replace')
        return cache[off]

    nodes = []
    for k in range(count):
        name, depth, sibling, child, _, n, first = struct.unpack_from('>IIiiIIi', d, 0x20 + k * 28)
        pairs = struct.unpack_from('>%dI' % (2 * n), d, attrs + first * 8) if n else ()
        nodes.append((text(name), {text(pairs[2 * j]): text(pairs[2 * j + 1]) for j in range(n)}, [], child))
    for k in range(count):
        c = nodes[k][3]
        while 0 < c < count:
            nodes[k][2].append(nodes[c][:3])
            c = struct.unpack_from('>i', d, 0x20 + c * 28 + 8)[0]
    return nodes[0][:3]


def dump(node, depth=0, out=None):
    out = [] if out is None else out
    name, attrs, kids = node
    out.append('%s<%s %s>' % ('  ' * depth, name, ' '.join('%s="%s"' % kv for kv in attrs.items())))
    for k in kids:
        dump(k, depth + 1, out)
    return out
