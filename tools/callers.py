import json
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from machoinfo import parse


def main():
    j = json.load(open(sys.argv[1]))
    raw = open(sys.argv[2], "rb").read()
    data, info = parse(raw)
    want = sys.argv[3]
    cap = int(sys.argv[4]) if len(sys.argv) > 4 else 8
    stubs = {s["addr"]: s["symbol"] for s in j["imports"] if s["kind"] == "stub" and want in s["symbol"]}
    text = next(s for seg in info["segments"] for s in seg["sections"] if s["name"] == "__text")
    base, off, size = text["addr"], text["offset"], text["size"]
    hits = {}
    for i in range(off, off + size - 5):
        if data[i] != 0xE8:
            continue
        tgt = (base + (i - off) + 5 + struct.unpack_from("<i", data, i + 1)[0]) & 0xFFFFFFFF
        if tgt in stubs:
            hits.setdefault(stubs[tgt], []).append(base + (i - off))
    for name in sorted(stubs.values()):
        h = hits.get(name, [])
        print("%-90s %4d  %s" % (name, len(h), " ".join("0x%x" % a for a in h[:cap])))


if __name__ == "__main__":
    main()
