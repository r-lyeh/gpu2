#!/usr/bin/env python3
"""docs/QUICKREF.md -> docs/QUICKREF.html (one A4 page, landscape) and, with Chrome/Chromium found,
docs/QUICKREF.png (the README shows it: 16 colours, its blank bottom trimmed, with Pillow found).
QUICKREF.md is the source: its examples are tests (suite c2-book), so they stay true.

    python docs/quickref.py            # html + png
    python docs/quickref.py --html     # html only
"""
import html, os, re, shutil, subprocess, sys

HERE = os.path.dirname(os.path.abspath(__file__))
SRC, OUT_HTML, OUT_PNG = (os.path.join(HERE, n) for n in ('QUICKREF.md', 'QUICKREF.html', 'QUICKREF.png'))

CSS = """
@page { size: A4 landscape; margin: 6mm; }
* { box-sizing: border-box; }
body { margin: 0; font: 6.9pt/1.25 "DejaVu Sans", "Segoe UI", Arial, sans-serif; color: #1a1a1a; }
header { display: flex; align-items: baseline; gap: 2.5mm; border-bottom: 1.2pt solid #1f4e8c; margin-bottom: 1.6mm; }
h1 { font-size: 15pt; margin: 0; color: #1f4e8c; }
header p { margin: 0; color: #444; }
main { columns: 3; column-gap: 3.5mm; column-rule: 0.4pt solid #ccd; }
section { break-inside: avoid; margin-bottom: 1.2mm; }
h2 { font-size: 8.2pt; margin: 0 0 0.6mm; color: #fff; background: #1f4e8c; padding: 0.3mm 1.2mm; border-radius: 0.8mm; }
pre { margin: 0; padding: 0.7mm 1mm; font: 5.9pt/1.16 "DejaVu Sans Mono", Consolas, monospace; white-space: pre;
      background: #f3f5f9; border-left: 0.8pt solid #1f4e8c; }
pre.out { background: #fff; color: #555; border-left: 0.8pt solid #9ab; margin-bottom: 0.8mm; }
pre.out::before { content: "output"; float: right; font: italic 5pt sans-serif; color: #9ab; }
pre.file { border-left-color: #b86; }
.c { color: #5b7a3a; font-style: italic; } .k { color: #1f4e8c; font-weight: bold; } .a { color: #a23; }
p { margin: 0.4mm 0 0.8mm; } code { font: 6.1pt "DejaVu Sans Mono", Consolas, monospace; background: #eef1f6; padding: 0 0.4mm; }
"""

KEYWORDS = r'\b(int|char|void|float|double|const|struct|enum|return|if|for|while|auto|bool|string|array|map|set|' \
           r'defer|static|u8|u16|i8|f32|try|throw|co|FILE|unsigned|long|let)\b'


def code_html(src):
    out = []
    for line in src.split('\n'):
        m = re.search(r'//.*$', line)                  # (no // inside the examples' strings)
        body, comment = (line[:m.start()], m.group(0)) if m else (line, '')
        body = html.escape(body)
        body = re.sub(r'(\[\[.*?\]\]\]?|#import|#include)', r'<span class="a">\1</span>', body)
        body = re.sub(KEYWORDS, r'<span class="k">\1</span>', body)
        out.append(body + ('<span class="c">%s</span>' % html.escape(comment) if comment else ''))
    return '\n'.join(out)


def inline(text):
    parts = re.split(r'(`[^`]+`)', text)
    return ''.join('<code>%s</code>' % html.escape(p[1:-1]) if p.startswith('`') else html.escape(p) for p in parts)


def render(md):
    title, intro, sections = '', [], []
    blocks = re.split(r'\n(?=## )', md)
    head = blocks[0].strip().split('\n')
    title = head[0].lstrip('# ').strip()
    intro = ' '.join(l.strip() for l in head[1:] if l.strip())
    for b in blocks[1:]:
        name, _, rest = b.partition('\n')
        parts, pos, out_next = [], 0, False
        for m in re.finditer(r'```(c|text)\n(.*?)```', rest, re.S):
            para = rest[pos:m.start()].strip()
            if para and para != 'Output:':
                parts.append('<p>%s</p>' % inline(' '.join(para.split())))
            code = m.group(2).rstrip('\n')
            if m.group(1) == 'text':
                parts.append('<pre class="out">%s</pre>' % html.escape(code))
            else:
                cls = ' class="file"' if code.startswith('// file:') else ''
                parts.append('<pre%s>%s</pre>' % (cls, code_html(code)))
            pos = m.end()
        para = rest[pos:].strip()
        if para: parts.append('<p>%s</p>' % inline(' '.join(para.split())))
        sections.append('<section><h2>%s</h2>%s</section>' % (html.escape(name[3:].strip()), ''.join(parts)))
    return ('<!DOCTYPE html>\n<html lang="en"><head><meta charset="utf-8"><title>%s</title><style>%s</style></head>\n'
            '<body><header><h1>%s</h1><p>%s</p></header>\n<main>\n%s\n</main></body></html>\n'
            % (html.escape(title), CSS, html.escape(title), inline(intro), '\n'.join(sections)))


def to_png():
    """the page as an image: 2246 px wide (A4 landscape at 2x), trimmed and down to 16 colours (~170 KB)"""
    for name in ('google-chrome', 'chromium', 'chromium-browser', 'chrome', 'msedge'):
        exe = shutil.which(name)
        if exe:
            subprocess.run([exe, '--headless', '--disable-gpu', '--no-sandbox', '--hide-scrollbars',
                            '--window-size=1123,794', '--force-device-scale-factor=2', '--screenshot=' + OUT_PNG,
                            'file://' + OUT_HTML.replace(os.sep, '/')], check=True, capture_output=True)
            try:
                from PIL import Image, ImageChops
                im = Image.open(OUT_PNG).convert('RGB')
                box = ImageChops.difference(im, Image.new('RGB', im.size, (255, 255, 255))).getbbox()
                if box: im = im.crop((0, 0, im.size[0], min(im.size[1], box[3] + 12)))
                im.quantize(colors=16, method=Image.Quantize.MEDIANCUT, dither=Image.Dither.NONE).save(OUT_PNG, optimize=True, compress_level=9)
            except ImportError:
                pass                                   # (as Chrome made it: larger)
            return exe
    return None


def main():
    md = open(SRC, encoding='utf-8').read()
    open(OUT_HTML, 'w', encoding='utf-8', newline='\n').write(render(md))
    print('wrote', OUT_HTML)
    if '--html' in sys.argv: return
    exe = to_png()
    print('wrote %s (%s)' % (OUT_PNG, os.path.basename(exe)) if exe else 'no Chrome/Chromium: html only')


if __name__ == '__main__':
    main()
