#!/usr/bin/env python3
"""pack.py: packs assets/flora.bin (or assets/erosion.bin, which tools/erode.c writes), as library/scene/flora.c2 writes it, to less than half its size (src/flora.c, fl_file, reads both).   python3 tools/pack.py assets/flora.bin"""
import struct, sys, zlib
p = sys.argv[1]; d = open(p, "rb").read()
if d[:4] in (b"FLR1", b"ERO1", b"SND1"): open(p, "wb").write(b"FLRZ" + struct.pack("<I", len(d)) + zlib.compress(d, 9))
