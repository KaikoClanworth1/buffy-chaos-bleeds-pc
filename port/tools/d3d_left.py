"""What is left of the Xbox Direct3D 8 library (the XBE's D3D, D3DX and XGRPH
sections): the entry points the game still calls that the port does not
answer itself (src/manual_functions.json), and how much library code they
can reach. Wrapped ones ("wrap:") still run the library's code.

    python tools/d3d_left.py          # run after regen.sh
"""
import bisect
import json
import os

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "..", "..", "xboxrecomp", "tools", "disasm", "output")
LIB = ("D3D", "D3DX", "XGRPH")

funcs = json.load(open(os.path.join(OUT, "functions.json")))
by = {int(f["start"], 16): f for f in funcs}
spans = sorted((int(f["start"], 16), int(f["end"], 16)) for f in funcs)
starts = [a for a, _ in spans]
manual = {int(k, 16): v for k, v in json.load(open(os.path.join(HERE, "..", "src", "manual_functions.json"))).items()}
replaced = {a for a, v in manual.items() if not v.startswith("wrap:")}


def owner(va):
    i = bisect.bisect_right(starts, va) - 1
    return spans[i][0] if i >= 0 and va < spans[i][1] else None


# Calls and tail jumps into the library from outside it, by a caller that
# itself still runs (not replaced).
entries = {}
for x in json.load(open(os.path.join(OUT, "xrefs.json"))):
    if x["type"] not in ("call", "jump"):
        continue
    to, frm = int(x["to"], 16), owner(int(x["from"], 16))
    if to in by and by[to]["section"] in LIB and frm is not None and by[frm]["section"] not in LIB \
            and frm not in replaced:
        entries.setdefault(to, set()).add(by[frm]["name"])

left = sorted(a for a in entries if a not in replaced)
seen, stack = set(left), list(left)
while stack:
    for c in by[stack.pop()].get("calls_to", []):
        c = int(c, 16)
        if c in by and by[c]["section"] in LIB and c not in seen and c not in replaced:
            seen.add(c)
            stack.append(c)

total = [a for a in by if by[a]["section"] in LIB]
print("entry points the game calls: %d, answered by the port: %d, left: %d"
      % (len(entries), len(entries) - len(left), len(left)))
for a in left:
    tag = " (wrapped)" if a in manual else ""
    print("  %08X %s%s  <- %d caller(s)" % (a, by[a]["name"], tag, len(entries[a])))
print("library code still reachable: %d of %d functions, %d of %d bytes"
      % (len(seen), len(total), sum(by[a]["size"] for a in seen), sum(by[a]["size"] for a in total)))
