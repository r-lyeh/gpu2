#!/usr/bin/env python3
"""shotinfo.py: reads what gpu2 hid in a screenshot (out/shots/*.png): the camera, what was in front of it, the timings.
   python3 tools/shotinfo.py out/shots/shot_*.png
The text is in the lowest bit of R, G, B of the first 5 rows, with two checksums: of the text, and of every pixel below those rows. Both good = the picture reached
you bit for bit (no lossy re-encoding, no resize). The same text is also in a tEXt chunk (lost whenever an image is re-saved), which is reported as a second opinion."""
import sys, zlib, struct

def read_png(path):
    d = open(path, "rb").read()
    if d[:8] != b"\x89PNG\r\n\x1a\n": raise ValueError("not a png")
    p, idat, text, hdr = 8, b"", None, None
    while p < len(d):
        n, t = struct.unpack(">I4s", d[p:p+8]); body = d[p+8:p+8+n]; p += 12 + n
        if t == b"IHDR": hdr = struct.unpack(">IIBBBBB", body)
        elif t == b"IDAT": idat += body
        elif t == b"tEXt" and body.startswith(b"gpu2\0"): text = body[5:].decode("latin-1")
    w, h, depth, ctype, _, _, interlace = hdr
    if depth != 8 or ctype not in (2, 6) or interlace: raise ValueError("only 8-bit RGB/RGBA, not interlaced (got depth %d type %d)" % (depth, ctype))
    bpp = 3 if ctype == 2 else 4
    raw = zlib.decompress(idat); stride = w * bpp; rows = []; prev = bytearray(stride); q = 0
    for y in range(h):
        f = raw[q]; line = bytearray(raw[q+1:q+1+stride]); q += 1 + stride
        for i in range(stride):
            a = line[i-bpp] if i >= bpp else 0; b = prev[i]; c = prev[i-bpp] if i >= bpp else 0
            if f == 1: line[i] = (line[i] + a) & 255
            elif f == 2: line[i] = (line[i] + b) & 255
            elif f == 3: line[i] = (line[i] + ((a + b) >> 1)) & 255
            elif f == 4:
                pa, pb, pc = abs(b - c), abs(a - c), abs(a + b - 2 * c)
                line[i] = (line[i] + (a if pa <= pb and pa <= pc else b if pb <= pc else c)) & 255
        rows.append(line); prev = line
    return w, h, bpp, rows, text

def decode(path):
    try: w, h, bpp, rows, text = read_png(path)
    except Exception as e: return "unreadable: %s" % e, None, None
    def rgb(y): return b"".join(bytes(rows[y][x*bpp:x*bpp+3]) for x in range(w)) if bpp == 4 else bytes(rows[y])
    WM = 5
    bits = []
    for y in range(WM):
        r = rgb(y)
        bits.extend(b & 1 for b in r)
    def byte_at(k): v = 0; [v := (v << 1) | bits[k*8+i] for i in range(8)]; return v
    if len(bits) < 112 or bytes(byte_at(i) for i in range(4)) != b"G2S1":
        return "NO WATERMARK: the pixels were changed (lossy re-encoding, resize or screenshot of the window) or this is not a gpu2 shot", None, text
    ml = byte_at(4) << 8 | byte_at(5)
    ci = struct.unpack(">I", bytes(byte_at(6+i) for i in range(4)))[0]
    cm = struct.unpack(">I", bytes(byte_at(10+i) for i in range(4)))[0]
    if 14 + ml > len(bits) // 8: return "BAD WATERMARK: the length is impossible (the image was altered)", None, text
    msg = bytes(byte_at(14+i) for i in range(ml))
    if zlib.crc32(msg) != cm: return "BAD WATERMARK: the text checksum fails (the image was altered, probably lossy)", msg.decode("latin-1"), text
    c = 0
    for y in range(WM, h): c = zlib.crc32(rgb(y), c)
    if c != ci: return "TEXT OK, PICTURE ALTERED: the text is intact but the pixels below it do not match their checksum (lossy re-encoding or edits)", msg.decode("latin-1"), text
    return "LOSSLESS: both checksums match, the image is exactly what gpu2 wrote", msg.decode("latin-1"), text

if __name__ == "__main__":
    for p in sys.argv[1:] or ["--help"]:
        if p == "--help": print(__doc__); break
        status, msg, text = decode(p)
        print("== %s\n%s" % (p, status))
        if msg: print(msg, end="" if msg.endswith("\n") else "\n")
        if text is not None: print("(tEXt chunk: %s)" % ("same text" if text == msg else "present, differs" if msg else "present"))
