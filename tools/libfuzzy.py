"""Name MKT's libultra / audio-library functions by comparing them with the SDK 2.0L
libraries (reference only; nothing from them is copied). MKT links libultra 2.0D, so
exact masked matches (libsig.py) mostly fail; this compares instruction shapes.

  python tools/libfuzzy.py ROM syms.toml LO HI lib.a [lib.a ...] > recomp/libultra_fuzzy.txt

Only functions of the .text section with LO <= vram < HI are compared. Output per line:
  VRAM SIZE NAME ratio libsize second-best
"""
import difflib
import re
import struct
import sys
sys.path.insert(0, __file__.rsplit("\\", 1)[0].rsplit("/", 1)[0])
import libsig

def shape(b):
    out = []
    for i in range(0, len(b) - 3, 4):
        w = struct.unpack(">I", b[i:i + 4])[0]
        op = w >> 26
        if op == 0:
            out.append("s%d" % (w & 0x3F))
        elif op in (16, 17, 18):
            out.append("c%d_%d" % (op, (w >> 21) & 31))
        elif op == 0x2F:
            out.append("cache%d" % ((w >> 16) & 31))
        elif op == 0xF:
            out.append("lui%04X" % (w & 0xFFFF) if (w & 0xFFFF) >= 0xA000 else "lui")
        else:
            out.append("o%d" % op)
    return out

def main():
    rom = open(sys.argv[1], "rb").read()
    text = open(sys.argv[2]).read()
    text = text[:text.index("[[section]]", text.index("[[section]]") + 1)]   # main section only
    funcs = re.findall(r'name = "(\w+)", vram = 0x(\w+), size = 0x(\w+)', text)
    lo, hi = int(sys.argv[3], 16), int(sys.argv[4], 16)
    libf = []
    seen = set()
    for lib in sys.argv[5:]:
        for m, obj in libsig.ar_members(open(lib, "rb").read()):
            for n, fb, fm in libsig.elf_funcs(obj):
                if n not in seen and not n.startswith("$"):
                    seen.add(n)
                    libf.append((n, shape(fb), len(fb)))
    for name, v, sz in funcs:
        v = int(v, 16); sz = int(sz, 16)
        if not (lo <= v < hi):
            continue
        b = rom[v - 0x80000000:v - 0x80000000 + sz]
        sh = shape(b)
        best = []
        for n, ls, ln in libf:
            if abs(ln - sz) > max(0x20, sz // 4):
                continue
            sm = difflib.SequenceMatcher(None, sh, ls, autojunk=False)
            if sm.real_quick_ratio() < 0.6 or sm.quick_ratio() < 0.6:
                continue
            best.append((sm.ratio(), n, ln))
        best.sort(reverse=True)
        if best:
            r, n, ln = best[0]
            second = "%s %.2f" % (best[1][1], best[1][0]) if len(best) > 1 else "-"
            print("%08X %6X %-28s %.3f %5X  | %s" % (v, sz, n, r, ln, second))
        else:
            print("%08X %6X %-28s %.3f %5X  | -" % (v, sz, "?", 0, 0))

if __name__ == "__main__":
    main()
