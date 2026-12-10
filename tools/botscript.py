"""Writes an MKT_INPUT_SCRIPT for long unattended runs (headless or window).

  python tools/botscript.py SECONDS [--p2] > script.txt

Menus: Start every 4 s for the first 40 s (notice, title, select, tower). Then fights:
a random move every 1/3 s (C buttons = punches/kicks, d-pad, R = block, L = run), and every
20 s a Start (continue / next fight / leave the win screen) followed by another Start 0.5 s
later, with no moves around them (a lone Start in a fight pauses; the second resumes).
"""
import random
import sys

secs = int(sys.argv[1]); p2 = "--p2" in sys.argv
random.seed(int(sys.argv[2]) if len(sys.argv) > 2 and sys.argv[2].isdigit() else 7)
vi_end = secs * 60
steps = ["%d-%d:START" % (v, v + 6) for v in range(600, 2400, 240)]
if p2:
    steps += ["%d-%d:P2+START" % (v + 60, v + 66) for v in range(600, 2400, 240)]
moves = ["CL", "CD", "CU", "CR", "DR", "DL", "DU", "DD", "CL+DR", "CD+DL", "R", "L", "CU+DD", "CR+DR", "DD+CL"]
quiet = set()
for v in range(3600, vi_end, 1200):
    steps.append("%d-%d:START" % (v, v + 5))
    steps.append("%d-%d:START" % (v + 30, v + 35))
    if p2:
        steps.append("%d-%d:P2+START" % (v + 70, v + 75))
    quiet.update(range(v - 30, v + 60))
for v in range(2700, vi_end, 20):
    if v in quiet:
        continue
    steps.append("%d-%d:%s" % (v, v + 8, random.choice(moves)))
    if p2:
        steps.append("%d-%d:P2+%s" % (v + 10, v + 18, random.choice(moves)))
print(",".join(steps))
