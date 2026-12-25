"""Chuyển các icon SVG của Lucide (giấy phép ISC) thành src/icons.h.
Dùng: python tools/gen_icons.py <thư mục icons của lucide-static>"""
import math, re, sys, pathlib
import xml.etree.ElementTree as ET

NAMES = """folder-open save save-all printer undo-2 redo-2 mouse-pointer-2 hand scan search highlighter
underline strikethrough spell-check message-square-text type pencil square circle slash move-up-right image signature
eraser rotate-cw rotate-ccw trash-2 file-plus-2 file-output combine images moon sun coffee book-open file maximize
minimize expand panel-left list-tree messages-square files info refresh-cw volume-2 paperclip ruler chevron-left chevron-right
chevron-down x plus minus copy layers lock-open split file-text move-horizontal scroll-text file-input palette grid-2x2
keyboard square-dashed bot settings download scan-text""".split()

NUM = re.compile(r'[-+]?(?:\d*\.\d+|\d+\.?)(?:[eE][-+]?\d+)?')

def tokens(d):
    """Tách lệnh và số; cờ của lệnh cung tròn (a/A) có thể viết dính nhau."""
    out, i, cmd, n = [], 0, '', 0
    while i < len(d):
        c = d[i]
        if c.isalpha():
            cmd, n = c, 0; out.append(c); i += 1; continue
        if c in ' ,\t\r\n': i += 1; continue
        if cmd in 'aA' and n % 7 in (3, 4):
            out.append(float(c)); i += 1; n += 1; continue
        m = NUM.match(d, i); out.append(float(m.group())); i = m.end(); n += 1
    return out

def arc(x1, y1, rx, ry, phi, fa, fs, x2, y2):
    if (x1, y1) == (x2, y2): return []
    if not rx or not ry: return [('L', x2, y2)]
    rx, ry, p = abs(rx), abs(ry), math.radians(phi); c, s = math.cos(p), math.sin(p)
    dx, dy = (x1-x2)/2, (y1-y2)/2
    xp, yp = c*dx+s*dy, -s*dx+c*dy
    l = xp*xp/rx/rx + yp*yp/ry/ry
    if l > 1: rx *= math.sqrt(l); ry *= math.sqrt(l)
    den = rx*rx*yp*yp + ry*ry*xp*xp
    k = math.sqrt(max(0, (rx*rx*ry*ry-den)/den)) * (-1 if fa == fs else 1)
    cxp, cyp = k*rx*yp/ry, -k*ry*xp/rx
    cx, cy = c*cxp-s*cyp+(x1+x2)/2, s*cxp+c*cyp+(y1+y2)/2
    t1 = math.atan2((yp-cyp)/ry, (xp-cxp)/rx); t2 = math.atan2((-yp-cyp)/ry, (-xp-cxp)/rx)
    d = t2-t1
    if fs and d < 0: d += 2*math.pi
    if not fs and d > 0: d -= 2*math.pi
    n = max(1, math.ceil(abs(d)/(math.pi/2)-1e-9)); st = d/n; a = 4/3*math.tan(st/4); out = []
    pt = lambda u, v: (c*rx*u-s*ry*v+cx, s*rx*u+c*ry*v+cy)
    for i in range(n):
        A, B = t1+i*st, t1+(i+1)*st
        out.append(('C', *pt(math.cos(A)-a*math.sin(A), math.sin(A)+a*math.cos(A)),
                    *pt(math.cos(B)+a*math.sin(B), math.sin(B)-a*math.cos(B)), *pt(math.cos(B), math.sin(B))))
    return out

def path(d):
    t, i, out = tokens(d), 0, []
    x = y = sx = sy = 0; cmd = ''; lc = lq = None
    while i < len(t):
        if isinstance(t[i], str): cmd = t[i]; i += 1
        r = cmd.islower(); C = cmd.upper(); ox, oy = (x, y) if r else (0, 0)
        if C == 'Z': out.append(('Z',)); x, y = sx, sy; lc = lq = None; continue
        n = {'M': 2, 'L': 2, 'H': 1, 'V': 1, 'C': 6, 'S': 4, 'Q': 4, 'T': 2, 'A': 7}[C]
        a = t[i:i+n]; i += n; nlc = nlq = None
        if C == 'M': x, y = a[0]+ox, a[1]+oy; sx, sy = x, y; out.append(('M', x, y)); cmd = 'l' if r else 'L'
        elif C == 'L': x, y = a[0]+ox, a[1]+oy; out.append(('L', x, y))
        elif C == 'H': x = a[0]+ox; out.append(('L', x, y))
        elif C == 'V': y = a[0]+oy; out.append(('L', x, y))
        elif C in 'CS':
            if C == 'S': c1 = (2*x-lc[0], 2*y-lc[1]) if lc else (x, y); a = [c1[0]-ox, c1[1]-oy] + a
            p = [a[j]+(ox if j % 2 == 0 else oy) for j in range(6)]
            out.append(('C', *p)); nlc = (p[2], p[3]); x, y = p[4], p[5]
        elif C in 'QT':
            q = (a[0]+ox, a[1]+oy) if C == 'Q' else ((2*x-lq[0], 2*y-lq[1]) if lq else (x, y))
            e = (a[-2]+ox, a[-1]+oy); nlq = q
            out.append(('C', x+2/3*(q[0]-x), y+2/3*(q[1]-y), e[0]+2/3*(q[0]-e[0]), e[1]+2/3*(q[1]-e[1]), *e)); x, y = e
        elif C == 'A':
            e = (a[5]+ox, a[6]+oy); out += arc(x, y, a[0], a[1], a[2], a[3], a[4], *e); x, y = e
        lc, lq = nlc, nlq
    return out

def shape(e):
    g = lambda k, d=0: float(e.get(k, d)); tag = e.tag.split('}')[-1]
    if tag == 'path': return path(e.get('d'))
    if tag == 'line': return [('M', g('x1'), g('y1')), ('L', g('x2'), g('y2'))]
    if tag in ('circle', 'ellipse'):
        rx, ry = (g('r'), g('r')) if tag == 'circle' else (g('rx'), g('ry'))
        return path(f"M{g('cx')-rx} {g('cy')}A{rx} {ry} 0 1 1 {g('cx')+rx} {g('cy')}A{rx} {ry} 0 1 1 {g('cx')-rx} {g('cy')}Z")
    if tag == 'rect':
        x, y, w, h = g('x'), g('y'), g('width'), g('height'); r = g('rx', e.get('ry', 0))
        return path(f"M{x+r} {y}H{x+w-r}A{r} {r} 0 0 1 {x+w} {y+r}V{y+h-r}A{r} {r} 0 0 1 {x+w-r} {y+h}H{x+r}A{r} {r} 0 0 1 {x} {y+h-r}V{y+r}A{r} {r} 0 0 1 {x+r} {y}Z")
    if tag in ('polyline', 'polygon'):
        p = [float(v) for v in NUM.findall(e.get('points'))]
        return [('M' if i == 0 else 'L', p[i], p[i+1]) for i in range(0, len(p), 2)] + ([('Z',)] if tag == 'polygon' else [])
    return []

src = pathlib.Path(sys.argv[1]); ids, rows = [], []
for n in NAMES:
    f = src/(n+'.svg')
    if not f.exists(): sys.exit(f'thiếu icon {n}')
    s = ''.join(c[0]+' '.join(f'{v:.2f}'.rstrip('0').rstrip('.') for v in c[1:]) for e in ET.parse(f).getroot() for c in shape(e))
    ids.append('IC_'+n.replace('-', '_')); rows.append(f'    "{s}",')
out = pathlib.Path(__file__).resolve().parent.parent/'src'/'icons.h'
out.write_text('// Sinh bởi tools/gen_icons.py từ Lucide (ISC). Không sửa tay.\n#pragma once\nenum IconId {\n    IC_none = -1,\n    '
               + ', '.join(ids) + '\n};\nstatic const char* const kIcons[] = {\n' + '\n'.join(rows) + '\n};\n', encoding='utf-8')
print(len(ids), 'icons')
