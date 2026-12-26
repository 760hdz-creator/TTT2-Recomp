"""Dump the protobuf-c message and enum descriptors in the TTT2 image as .proto text (WORLD ARENA's lobby protocol).

The lobby client (title server "Pudding2") decodes its messages with protobuf-c (protobuf_c_message_unpack =
sub_82B60718); every message's ProtobufCMessageDescriptor (magic 28AAEEF9) and enum descriptor (magic 114315AF) is
in the image. The names are not (their pointers lead to no text): messages are named by descriptor address.

  python port/tools/protoc_dump.py > lobby.proto
"""
import re
import struct
import sys
from pathlib import Path

IMAGE = Path(__file__).resolve().parents[2] / "re/decrypted/Default_patched_tu3.bin"
SECTIONS = [(0x400, 0x82000400, 0x202C00), (0x203000, 0x82203000, 0x3EA00), (0x241A00, 0x82250000, 0xB68600),
            (0xDAA000, 0x82DC0000, 0xAAC00)]
TYPES = ["int32", "sint32", "sfixed32", "int64", "sint64", "sfixed64", "uint32", "fixed32", "uint64", "fixed64",
         "float", "double", "bool", "enum", "string", "bytes", "message"]
LABELS = ["required", "optional", "repeated"]


def main():
    b = IMAGE.read_bytes()

    def off(va):
        for raw, base, size in SECTIONS:
            if base <= va < base + size:
                return raw + va - base
        return None

    def va_of(o):
        for raw, base, size in SECTIONS:
            if raw <= o < raw + size:
                return base + o - raw
        return 0

    def u32(va, i=0):
        o = off(va + 4 * i)
        return struct.unpack(">I", b[o:o + 4])[0] if o is not None else 0

    def cstr(va):
        o = off(va)
        if o is None:
            return "?"
        s = b[o:b.index(b"\0", o)].decode("latin-1")
        return s if re.fullmatch(r"[A-Za-z_][A-Za-z0-9_.]*", s) else ""

    names = {}
    for m in re.finditer(re.escape(struct.pack(">I", 0x28AAEEF9)), b):
        names[va_of(m.start())] = cstr(u32(va_of(m.start()), 1)) or f"M_{va_of(m.start()):08X}"
    for m in re.finditer(re.escape(struct.pack(">I", 0x114315AF)), b):
        d = va_of(m.start())
        names[d] = cstr(u32(d, 1)) or f"E_{d:08X}"
        print(f"enum {names[d]} {{  // {d:08X}")
        for k in range(u32(d, 5)):
            v = u32(d, 6) + 12 * k
            print(f"  {cstr(u32(v)) or 'V'} = {struct.unpack('>i', struct.pack('>I', u32(v, 2)))[0]};")
        print("}\n")
    for m in re.finditer(re.escape(struct.pack(">I", 0x28AAEEF9)), b):
        d = va_of(m.start())
        print(f"message {names[d]} {{  // {d:08X}, {u32(d, 5)} bytes, init {u32(d, 11):08X}")
        for k in range(u32(d, 6)):
            f = u32(d, 7) + 48 * k
            t = u32(f, 3)
            kind = names.get(u32(f, 6), "?") if t in (13, 16) else TYPES[t] if t < len(TYPES) else f"type{t}"
            print(f"  {LABELS[u32(f, 2)] if u32(f, 2) < 3 else '?'} {kind} {cstr(u32(f)) or 'f' + str(u32(f, 1))} = {u32(f, 1)};  // +{u32(f, 5)}")
        print("}\n")


if __name__ == "__main__":
    sys.exit(main())
