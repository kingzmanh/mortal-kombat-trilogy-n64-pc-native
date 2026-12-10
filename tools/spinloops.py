"""Find polling loops: small backward loops that only read memory and compare, with no call
and no store. On the N64 another thread or an interrupt changes the polled word; on PC the
runtime switches game threads only inside OS calls, so these loops must yield.

  python tools/spinloops.py baserom.z64 recomp/mkt.syms.toml > recomp/spinloops.txt

Output: "LOOPHEAD FUNCNAME FUNCSTART len=N reads=..." per loop (main segment only).
"""
import re
import struct
import sys

def s16(x):
    return x - 0x10000 if x & 0x8000 else x

def main():
    rom = open(sys.argv[1], "rb").read()
    t = open(sys.argv[2]).read()
    main_sec = t[:t.index("[[section]]", t.index("[[section]]") + 1)]
    fs = [(n, int(v, 16), int(s, 16)) for n, v, s in re.findall(r'name = "(\w+)", vram = 0x(\w+), size = 0x(\w+)', main_sec)]
    W = lambda v: struct.unpack(">I", rom[v - 0x80000000:v - 0x80000000 + 4])[0]
    BR = {4, 5, 6, 7, 20, 21, 22, 23}
    LOADS = {0x20, 0x21, 0x23, 0x24, 0x25, 0x27, 0x37, 0x31, 0x35}
    STORES = {0x28, 0x29, 0x2B, 0x3F, 0x39, 0x3D, 0x2A, 0x2E}
    for name, v, s in fs:
        for a in range(v, v + s, 4):
            w = W(a); op = w >> 26
            if not (op in BR or op == 1):
                continue
            if op == 1 and ((w >> 16) & 31) in (16, 17, 18, 19):
                continue
            tgt = a + 4 + (s16(w & 0xFFFF) << 2)
            if not (v <= tgt <= a) or a - tgt > 0x40:
                continue
            body = [W(x) for x in range(tgt, a + 8, 4)]   # include the delay slot
            if any(x >> 26 in (2, 3) or (x >> 26 == 0 and (x & 0x3F) in (9, 12)) for x in body):
                continue   # calls / syscalls: the OS switches threads there
            if any(x >> 26 in STORES for x in body):
                continue
            loads = [x for x in body if x >> 26 in LOADS]
            if not loads:
                continue
            # Polling = the same addresses every pass: no load's base register is written in the loop.
            def written(x):
                o = x >> 26
                if o == 0:
                    return (x >> 11) & 31
                if o in (1, 2, 3) or o in BR or o in STORES:
                    return None
                return (x >> 16) & 31
            bases = {(x >> 21) & 31 for x in loads}
            if any(written(x) in bases for x in body if written(x)):
                continue
            print("%08X %-20s %08X len=%d loads=%d" % (tgt, name, v, len(body), len(loads)))

if __name__ == "__main__":
    main()
