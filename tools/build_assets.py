import struct, os, json, base64, wave, subprocess, tempfile
from collections import defaultdict

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
EXE_PATH = os.path.join(ROOT, "chicken_ator.EXE")
SRC_DIR = os.path.join(ROOT, "src")
SCRATCH = r"C:\Users\pkart\.gemini\antigravity\brain\5b0bc5c3-440e-4d3c-bedd-fd8069d83c46\scratch"
AUDIO_CACHE = os.path.join(SCRATCH, "audio")
os.makedirs(SRC_DIR, exist_ok=True)
os.makedirs(AUDIO_CACHE, exist_ok=True)


class BitReader:
    def __init__(self, buf, offset=0):
        self.buf = buf; self.byte_pos = offset; self.bit_pos = 0; self.cur = 0
    def read_bits(self, n):
        val = 0
        for _ in range(n):
            if self.bit_pos == 0:
                if self.byte_pos >= len(self.buf): return val
                self.cur = self.buf[self.byte_pos]; self.byte_pos += 1
            bit = (self.cur >> (7 - self.bit_pos)) & 1
            val = (val << 1) | bit
            self.bit_pos = (self.bit_pos + 1) % 8
        return val
    def read_sbits(self, n):
        val = self.read_bits(n)
        if n > 0 and (val & (1 << (n - 1))): val -= (1 << n)
        return val
    def align(self): self.bit_pos = 0


def read_rect(buf, pos):
    br = BitReader(buf, pos); nb = br.read_bits(5)
    vals = [br.read_sbits(nb) for _ in range(4)]; br.align()
    return [round(v / 20.0, 3) for v in vals], br.byte_pos


def read_matrix(buf, pos):
    br = BitReader(buf, pos)
    sx = sy = 1.0; r0 = r1 = 0.0
    if br.read_bits(1):
        nb = br.read_bits(5); sx = br.read_sbits(nb)/65536.0; sy = br.read_sbits(nb)/65536.0
    if br.read_bits(1):
        nb = br.read_bits(5); r0 = br.read_sbits(nb)/65536.0; r1 = br.read_sbits(nb)/65536.0
    nb = br.read_bits(5)
    tx = br.read_sbits(nb)/20.0; ty = br.read_sbits(nb)/20.0
    br.align()
    return [round(sx,5), round(r0,5), round(r1,5), round(sy,5), round(tx,3), round(ty,3)], br.byte_pos


def read_cxform_alpha(buf, pos):
    br = BitReader(buf, pos)
    ha = br.read_bits(1); hm = br.read_bits(1); nb = br.read_bits(4)
    mul = [256, 256, 256, 256]; add = [0, 0, 0, 0]
    if hm: mul = [br.read_sbits(nb) for _ in range(4)]
    if ha: add = [br.read_sbits(nb) for _ in range(4)]
    br.align()
    return [mul, add], br.byte_pos


def read_cstring(buf, pos):
    end = buf.find(b'\x00', pos)
    if end == -1: return buf[pos:].decode('latin1', errors='replace'), len(buf)
    return buf[pos:end].decode('latin1', errors='replace'), end + 1


def read_rgba(buf, pos, wa):
    if wa: return [buf[pos], buf[pos+1], buf[pos+2], buf[pos+3]], pos+4
    return [buf[pos], buf[pos+1], buf[pos+2], 255], pos+3


def parse_tags(buf, pos):
    tags = []
    while pos < len(buf):
        tcl, = struct.unpack("<H", buf[pos:pos+2]); pos += 2
        tt = tcl >> 6; tl = tcl & 0x3F
        if tl == 0x3F: tl, = struct.unpack("<I", buf[pos:pos+4]); pos += 4
        tags.append((tt, buf[pos:pos+tl])); pos += tl
        if tt == 0: break
    return tags


def read_fill_styles(buf, pos, ver):
    cnt = buf[pos]; pos += 1
    if cnt == 0xFF and ver >= 2:
        cnt, = struct.unpack("<H", buf[pos:pos+2]); pos += 2
    styles = []
    wa = (ver >= 3)
    for _ in range(cnt):
        ft = buf[pos]; pos += 1
        if ft == 0x00:
            col, pos = read_rgba(buf, pos, wa)
            styles.append({"t": "solid", "c": col})
        elif ft in (0x10, 0x12):
            mat, pos = read_matrix(buf, pos)
            gc = buf[pos]; pos += 1
            stops = []
            for _ in range(gc):
                rat = buf[pos]; pos += 1
                col, pos = read_rgba(buf, pos, wa)
                stops.append([rat, col])
            styles.append({"t": "linear" if ft == 0x10 else "radial", "m": mat, "s": stops})
        elif ft in (0x40, 0x41, 0x42, 0x43):
            bid, = struct.unpack("<H", buf[pos:pos+2]); pos += 2
            mat, pos = read_matrix(buf, pos)
            styles.append({"t": "bitmap", "ft": ft, "bid": bid, "m": mat})
        else:
            raise ValueError(f"Unknown fill {ft}")
    return styles, pos


def read_line_styles(buf, pos, ver):
    cnt = buf[pos]; pos += 1
    if cnt == 0xFF and ver >= 2:
        cnt, = struct.unpack("<H", buf[pos:pos+2]); pos += 2
    styles = []
    wa = (ver >= 3)
    for _ in range(cnt):
        w, = struct.unpack("<H", buf[pos:pos+2]); pos += 2
        col, pos = read_rgba(buf, pos, wa)
        styles.append({"w": round(w / 20.0, 3), "c": col})
    return styles, pos


def stitch_edges(edges):
    by_start = defaultdict(list)
    for i, e in enumerate(edges):
        by_start[(e[1], e[2])].append(i)
    used = [False] * len(edges)
    loops = []
    for i, e in enumerate(edges):
        if used[i]: continue
        loop = [e]; used[i] = True
        sx, sy = e[1], e[2]; ex, ey = e[-2], e[-1]
        while (ex, ey) != (sx, sy):
            found = None
            for idx in by_start.get((ex, ey), []):
                if not used[idx]: found = idx; break
            if found is None: break
            used[found] = True
            ne = edges[found]; loop.append(ne)
            ex, ey = ne[-2], ne[-1]
        loops.append(loop)
    out_paths = []
    for lp in loops:
        sx = round(lp[0][1] / 20.0, 3); sy = round(lp[0][2] / 20.0, 3)
        segs = []
        for seg in lp:
            if seg[0] == "L": segs.append([round(seg[3]/20.0, 3), round(seg[4]/20.0, 3)])
            else: segs.append([round(seg[3]/20.0, 3), round(seg[4]/20.0, 3), round(seg[5]/20.0, 3), round(seg[6]/20.0, 3)])
        out_paths.append({"x": sx, "y": sy, "s": segs})
    return out_paths


def stitch_line_strips(edges):
    if not edges: return []
    strips = []
    cur = None; cx = cy = None
    for e in edges:
        x0, y0 = e[1], e[2]
        if cur is None or (x0, y0) != (cx, cy):
            if cur is not None: strips.append(cur)
            cur = {"x": round(x0/20.0, 3), "y": round(y0/20.0, 3), "s": []}
        if e[0] == "L":
            cur["s"].append([round(e[3]/20.0, 3), round(e[4]/20.0, 3)])
            cx, cy = e[3], e[4]
        else:
            cur["s"].append([round(e[3]/20.0, 3), round(e[4]/20.0, 3), round(e[5]/20.0, 3), round(e[6]/20.0, 3)])
            cx, cy = e[5], e[6]
    if cur is not None: strips.append(cur)
    return strips


def parse_shape(buf, pos, ver, init_fs, init_ls, allow_new=True):
    br = BitReader(buf, pos)
    fbits = br.read_bits(4); lbits = br.read_bits(4)
    x = y = 0; fs0 = fs1 = ls = 0
    cur_fs = init_fs; cur_ls = init_ls
    groups = []
    fill_edges = defaultdict(list); line_edges = defaultdict(list)

    def flush():
        nonlocal fill_edges, line_edges
        if fill_edges or line_edges:
            fills_out = [{"st": cur_fs[sidx-1], "p": stitch_edges(fill_edges[sidx])} for sidx in sorted(fill_edges)]
            lines_out = [{"st": cur_ls[sidx-1], "p": stitch_line_strips(line_edges[sidx])} for sidx in sorted(line_edges)]
            groups.append({"f": fills_out, "l": lines_out})
            fill_edges = defaultdict(list); line_edges = defaultdict(list)

    while True:
        tf = br.read_bits(1)
        if tf == 0:
            fl = br.read_bits(5)
            if fl == 0: break
            if fl & 0x01:
                mb = br.read_bits(5); x = br.read_sbits(mb); y = br.read_sbits(mb)
            if fl & 0x02: fs0 = br.read_bits(fbits)
            if fl & 0x04: fs1 = br.read_bits(fbits)
            if fl & 0x08: ls = br.read_bits(lbits)
            if (fl & 0x10) and allow_new:
                flush(); br.align(); p = br.byte_pos
                cur_fs, p = read_fill_styles(buf, p, ver)
                cur_ls, p = read_line_styles(buf, p, ver)
                br = BitReader(buf, p)
                fbits = br.read_bits(4); lbits = br.read_bits(4)
                fs0 = fs1 = ls = 0
        else:
            st = br.read_bits(1); nb = br.read_bits(4) + 2
            if st:
                gen = br.read_bits(1)
                if gen: dx = br.read_sbits(nb); dy = br.read_sbits(nb)
                else:
                    v = br.read_bits(1)
                    if v: dx = 0; dy = br.read_sbits(nb)
                    else: dx = br.read_sbits(nb); dy = 0
                nx, ny = x + dx, y + dy
                ef = ("L", x, y, nx, ny); er = ("L", nx, ny, x, y)
            else:
                cdx = br.read_sbits(nb); cdy = br.read_sbits(nb)
                adx = br.read_sbits(nb); ady = br.read_sbits(nb)
                cx, cy = x + cdx, y + cdy; nx, ny = cx + adx, cy + ady
                ef = ("Q", x, y, cx, cy, nx, ny); er = ("Q", nx, ny, cx, cy, x, y)
            if fs0: fill_edges[fs0].append(er)
            if fs1: fill_edges[fs1].append(ef)
            if ls: line_edges[ls].append(ef)
            x, y = nx, ny
    flush(); br.align()
    return groups, br.byte_pos


def read_raw_edges_only(buf, pos):
    br = BitReader(buf, pos)
    fbits = br.read_bits(4); lbits = br.read_bits(4)
    x = y = 0; fs0 = fs1 = ls = 0
    recs = []
    while True:
        tf = br.read_bits(1)
        if tf == 0:
            fl = br.read_bits(5)
            if fl == 0: break
            if fl & 0x01:
                mb = br.read_bits(5); x = br.read_sbits(mb); y = br.read_sbits(mb)
            if fl & 0x02: fs0 = br.read_bits(fbits)
            if fl & 0x04: fs1 = br.read_bits(fbits)
            if fl & 0x08: ls = br.read_bits(lbits)
        else:
            st = br.read_bits(1); nb = br.read_bits(4) + 2
            if st:
                gen = br.read_bits(1)
                if gen: dx = br.read_sbits(nb); dy = br.read_sbits(nb)
                else:
                    v = br.read_bits(1)
                    if v: dx = 0; dy = br.read_sbits(nb)
                    else: dx = br.read_sbits(nb); dy = 0
                nx, ny = x + dx, y + dy
                recs.append(("L", x, y, nx, ny, fs0, fs1, ls))
                x, y = nx, ny
            else:
                cdx = br.read_sbits(nb); cdy = br.read_sbits(nb)
                adx = br.read_sbits(nb); ady = br.read_sbits(nb)
                cx, cy = x + cdx, y + cdy; nx, ny = cx + adx, cy + ady
                recs.append(("Q", x, y, cx, cy, nx, ny, fs0, fs1, ls))
                x, y = nx, ny
    br.align()
    return recs, br.byte_pos


def parse_morph(body):
    _, p = read_rect(body, 2); _, p = read_rect(body, p)
    eo, = struct.unpack("<I", body[p:p+4]); p += 4
    end_abs = p + eo
    fc = body[p]; p += 1
    if fc == 0xFF: fc, = struct.unpack("<H", body[p:p+2]); p += 2
    m_fills = []
    for _ in range(fc):
        ft = body[p]; p += 1
        if ft == 0:
            c1, p = read_rgba(body, p, True); c2, p = read_rgba(body, p, True)
            m_fills.append({"t": "solid", "c1": c1, "c2": c2})
        elif ft in (0x10, 0x12):
            m1, p = read_matrix(body, p); m2, p = read_matrix(body, p)
            gc = body[p]; p += 1
            s1, s2 = [], []
            for _ in range(gc):
                r_a = body[p]; c_a, p = read_rgba(body, p+1, True)
                r_b = body[p]; c_b, p = read_rgba(body, p+1, True)
                s1.append([r_a, c_a]); s2.append([r_b, c_b])
            m_fills.append({"t": "linear" if ft == 0x10 else "radial", "m1": m1, "m2": m2, "s1": s1, "s2": s2})
        elif ft in (0x40, 0x41, 0x42, 0x43):
            bid, = struct.unpack("<H", body[p:p+2]); p += 2
            m1, p = read_matrix(body, p); m2, p = read_matrix(body, p)
            m_fills.append({"t": "bitmap", "ft": ft, "bid": bid, "m1": m1, "m2": m2})
    lc = body[p]; p += 1
    if lc == 0xFF: lc, = struct.unpack("<H", body[p:p+2]); p += 2
    m_lines = []
    for _ in range(lc):
        w1, w2 = struct.unpack("<HH", body[p:p+4]); p += 4
        c1, p = read_rgba(body, p, True); c2, p = read_rgba(body, p, True)
        m_lines.append({"w1": round(w1/20.0,3), "w2": round(w2/20.0,3), "c1": c1, "c2": c2})
    e1, _ = read_raw_edges_only(body, p)
    e2, _ = read_raw_edges_only(body, end_abs)
    assert len(e1) == len(e2)

    def to_quad(e):
        if e[0] == "L":
            x0, y0, x1, y1 = e[1], e[2], e[3], e[4]
            return [x0, y0, (x0+x1)/2.0, (y0+y1)/2.0, x1, y1]
        return [e[1], e[2], e[3], e[4], e[5], e[6]]

    fill_edges_idx = defaultdict(list); line_edges_idx = defaultdict(list); norm_pairs = []
    for idx, (a, b) in enumerate(zip(e1, e2)):
        qa = to_quad(a); qb = to_quad(b)
        norm_pairs.append(([round(v/20.0, 3) for v in qa], [round(v/20.0, 3) for v in qb]))
        fs0, fs1, ls = a[-3], a[-2], a[-1]
        if fs0: fill_edges_idx[fs0].append(idx)
        if fs1: fill_edges_idx[fs1].append(idx)
        if ls: line_edges_idx[ls].append(idx)

    fill_loops = []
    for sidx in sorted(fill_edges_idx):
        dedges = []
        for idx in fill_edges_idx[sidx]:
            a = e1[idx]; sx, sy = a[1], a[2]; ex, ey = a[-5], a[-4]
            if a[-3] == sidx: dedges.append((idx, True, ex, ey, sx, sy))
            if a[-2] == sidx: dedges.append((idx, False, sx, sy, ex, ey))
        by_s = defaultdict(list)
        for k, d in enumerate(dedges): by_s[(d[2], d[3])].append(k)
        used = [False] * len(dedges); loops = []
        for k, d in enumerate(dedges):
            if used[k]: continue
            used[k] = True; lp = [[d[0], 1 if d[1] else 0]]
            sx, sy, ex, ey = d[2], d[3], d[4], d[5]
            while (ex, ey) != (sx, sy):
                nxt = next((c for c in by_s.get((ex, ey), []) if not used[c]), None)
                if nxt is None: break
                used[nxt] = True; nd = dedges[nxt]; lp.append([nd[0], 1 if nd[1] else 0])
                ex, ey = nd[4], nd[5]
            loops.append(lp)
        fill_loops.append({"sidx": sidx-1, "loops": loops})

    line_strips = []
    for sidx in sorted(line_edges_idx):
        strips = []; cur = None; cx = cy = None
        for idx in line_edges_idx[sidx]:
            a = e1[idx]; x0, y0, x1, y1 = a[1], a[2], a[-5], a[-4]
            if cur is None or (x0, y0) != (cx, cy):
                if cur is not None: strips.append(cur)
                cur = [idx]
            else:
                cur.append(idx)
            cx, cy = x1, y1
        if cur is not None: strips.append(cur)
        line_strips.append({"sidx": sidx-1, "strips": strips})
    return {"f": m_fills, "l": m_lines, "p": norm_pairs, "fl": fill_loops, "ls": line_strips}


def extract_timeline(tags, clean_main=False):
    frames = []
    cur = {"place": [], "remove": [], "sounds": []}
    for tt, body in tags:
        if tt == 1:
            frames.append(cur)
            cur = {"place": [], "remove": [], "sounds": []}
        elif tt == 26:
            fl = body[0]; dp, = struct.unpack("<H", body[1:3]); p = 3
            rec = {"d": dp}
            if fl & 1: rec["mv"] = 1
            if fl & 2: rec["cid"], = struct.unpack("<H", body[p:p+2]); p += 2
            if fl & 4: rec["m"], p = read_matrix(body, p)
            if fl & 8: rec["cx"], p = read_cxform_alpha(body, p)
            if fl & 16: rec["rat"], = struct.unpack("<H", body[p:p+2]); p += 2
            if fl & 32: rec["nm"], p = read_cstring(body, p)
            cur["place"].append(rec)
        elif tt == 28:
            dp, = struct.unpack("<H", body[:2])
            cur["remove"].append(dp)
        elif tt == 15:
            sid, = struct.unpack("<H", body[:2])
            sflags = body[2]; p = 3
            srec = {"id": sid, "stop": bool(sflags & 0x20), "noMult": bool(sflags & 0x10), "loops": 1, "env": []}
            if sflags & 1: p += 4
            if sflags & 2: p += 4
            if sflags & 4: srec["loops"], = struct.unpack("<H", body[p:p+2]); p += 2
            if sflags & 8:
                ep = body[p]; p += 1
                for _ in range(ep):
                    pos44, lv, rv = struct.unpack("<IHH", body[p:p+8]); p += 8
                    srec["env"].append([pos44, round(lv/32768.0, 4), round(rv/32768.0, 4)])
            cur["sounds"].append(srec)

    if clean_main:
        # Remove buggy duplicate frozen egg/checker depths (46,48,50,56,58) in F1149..F1888
        for idx in range(len(frames)):
            fno = idx + 1
            if 1149 <= fno <= 1888:
                frames[idx]["place"] = [pl for pl in frames[idx]["place"] if pl["d"] not in (46,48,50,56,58)]
    return frames


def load_pcm_wav(wav_path):
    with wave.open(wav_path, "rb") as w:
        sr = w.getframerate()
        ch = w.getnchannels()
        nf = w.getnframes()
        raw = w.readframes(nf)
    assert ch == 1 and w.getsampwidth() == 2
    return sr, raw


def build():
    with open(EXE_PATH, "rb") as f:
        exe_data = f.read()
    magic, swf_len = struct.unpack("<II", exe_data[-8:])
    assert magic == 0xFA123456
    swf = exe_data[len(exe_data)-8-swf_len : len(exe_data)-8]

    _, pos = read_rect(swf, 8); pos += 4
    main_tags = parse_tags(swf, pos)

    data = {
        "stage": {"w": 550, "h": 400, "fps": 12},
        "shapes": {}, "morphs": {}, "fonts": {}, "texts": {},
        "editTexts": {}, "buttons": {}, "sprites": {}, "bitmaps": {},
        "mainFrames": [], "audio": {}
    }

    jpeg_tables = None
    for tt, body in main_tags:
        if tt == 8: jpeg_tables = body
        elif tt == 6:
            cid, = struct.unpack("<H", body[:2])
            jdata = body[2:]
            t_strip = jpeg_tables[:-2] if jpeg_tables.endswith(b'\xff\xd9') else jpeg_tables
            d_strip = jdata[2:] if jdata.startswith(b'\xff\xd8') else jdata
            full_jpg = t_strip + d_strip
            data["bitmaps"][str(cid)] = base64.b64encode(full_jpg).decode("ascii")
        elif tt in (2, 22, 32):
            ver = {2:1, 22:2, 32:3}[tt]
            cid, = struct.unpack("<H", body[:2])
            rect, p = read_rect(body, 2)
            fs, p = read_fill_styles(body, p, ver)
            ls, p = read_line_styles(body, p, ver)
            groups, _ = parse_shape(body, p, ver, fs, ls)
            data["shapes"][str(cid)] = {"b": rect, "g": groups}
        elif tt == 46:
            cid, = struct.unpack("<H", body[:2])
            data["morphs"][str(cid)] = parse_morph(body)
        elif tt == 10:
            fid, = struct.unpack("<H", body[:2])
            off0, = struct.unpack("<H", body[2:4])
            ng = off0 // 2
            offs = struct.unpack(f"<{ng}H", body[2:2+ng*2])
            glyphs = []
            for o in offs:
                groups, _ = parse_shape(body, 2+o, 1, [{"t": "solid", "c": [255,255,255,255]}], [], allow_new=False)
                paths = []
                for g in groups:
                    for fi in g["f"]: paths.extend(fi["p"])
                glyphs.append(paths)
            data["fonts"][str(fid)] = {"name": "", "glyphs": glyphs}
        elif tt == 13:
            fid, nlen = struct.unpack("<HB", body[:3])
            data["fonts"][str(fid)]["name"] = body[3:3+nlen].decode("latin1")
        elif tt == 48:
            fid, = struct.unpack("<H", body[:2])
            flags = body[2]; nlen = body[4]
            fname = body[5:5+nlen].decode("latin1"); p = 5 + nlen
            ng, = struct.unpack("<H", body[p:p+2]); p += 2
            wide_off = bool(flags & 0x08); p0 = p; offs = []
            for _ in range(ng):
                if wide_off: o, = struct.unpack("<I", body[p:p+4]); p += 4
                else: o, = struct.unpack("<H", body[p:p+2]); p += 2
                offs.append(o)
            glyphs = []
            for o in offs:
                groups, _ = parse_shape(body, p0+o, 2, [{"t": "solid", "c": [255,255,255,255]}], [], allow_new=False)
                paths = []
                for g in groups:
                    for fi in g["f"]: paths.extend(fi["p"])
                glyphs.append(paths)
            data["fonts"][str(fid)] = {"name": fname, "glyphs": glyphs}
        elif tt in (11, 33):
            cid, = struct.unpack("<H", body[:2])
            rect, p = read_rect(body, 2); mat, p = read_matrix(body, p)
            gb = body[p]; ab = body[p+1]; p += 2
            runs = []
            cur_fid = None; cur_col = [0,0,0,255]; cur_h = 12.0; cur_x = 0.0; cur_y = 0.0
            while p < len(body):
                hdr = body[p]; p += 1
                if hdr == 0: break
                if hdr & 0x80:
                    if hdr & 0x08: cur_fid, = struct.unpack("<H", body[p:p+2]); p += 2
                    if hdr & 0x04: cur_col, p = read_rgba(body, p, tt == 33)
                    if hdr & 0x01: xo, = struct.unpack("<h", body[p:p+2]); p += 2; cur_x = xo/20.0
                    if hdr & 0x02: yo, = struct.unpack("<h", body[p:p+2]); p += 2; cur_y = yo/20.0
                    if hdr & 0x08: th, = struct.unpack("<H", body[p:p+2]); p += 2; cur_h = th/20.0
                else:
                    gc = hdr & 0x7F; br = BitReader(body, p); glist = []
                    for _ in range(gc):
                        gi = br.read_bits(gb); ga = br.read_sbits(ab)/20.0
                        glist.append([gi, round(ga, 3)])
                    br.align(); p = br.byte_pos
                    runs.append({"fid": cur_fid, "c": cur_col, "h": round(cur_h,3), "x": round(cur_x,3), "y": round(cur_y,3), "g": glist})
                    cur_x += sum(x[1] for x in glist)
            data["texts"][str(cid)] = {"b": rect, "m": mat, "r": runs}
        elif tt == 37:
            cid, = struct.unpack("<H", body[:2])
            rect, p = read_rect(body, 2); fl, = struct.unpack("<H", body[p:p+2]); p += 2
            fsize = 12.0; col = [0,0,0,255]; align = 0
            if fl & 1: _, fs = struct.unpack("<HH", body[p:p+4]); p += 4; fsize = fs/20.0
            if fl & 4: col, p = read_rgba(body, p, True)
            if fl & 2: p += 2
            if fl & 0x2000: align = body[p]; p += 9
            vn, p = read_cstring(body, p)
            init_txt = ""
            if fl & 0x80: init_txt, p = read_cstring(body, p)
            data["editTexts"][str(cid)] = {"b": rect, "var": vn, "init": init_txt, "size": fsize, "c": col, "align": align, "ro": bool(fl & 8), "border": bool(fl & 0x800)}
        elif tt == 34:
            bid, = struct.unpack("<H", body[:2]); p = 5; recs = []
            while p < len(body):
                bf = body[p]; p += 1
                if bf == 0: break
                cid, dp = struct.unpack("<HH", body[p:p+4]); p += 4
                mat, p = read_matrix(body, p); cx, p = read_cxform_alpha(body, p)
                recs.append({"st": bf, "cid": cid, "d": dp, "m": mat, "cx": cx})
            data["buttons"][str(bid)] = recs
        elif tt == 39:
            spid, fc = struct.unpack("<HH", body[:4])
            data["sprites"][str(spid)] = {"fc": fc, "frames": extract_timeline(parse_tags(body, 4))}

    data["mainFrames"] = extract_timeline(main_tags, clean_main=True)

    # Load audio (Web gets original mp3/wav base64; Native gets lossless 16-bit PCM WAVs)
    SOUND_MAP = {
        2: "sound_2.wav", 22: "sound_22.mp3", 40: "sound_40.mp3", 41: "sound_41.mp3",
        104: "sound_104.mp3", 197: "sound_197.mp3", 220: "sound_220.mp3", 228: "sound_228.mp3",
        230: "sound_230.mp3", 240: "sound_240.mp3", 241: "sound_241.mp3", 242: "sound_242.mp3",
        245: "sound_245.mp3", 249: "sound_249.mp3", 250: "sound_250.mp3", 261: "sound_261.wav",
        285: "sound_285.mp3", 305: "sound_305.mp3", 306: "sound_306.mp3", 307: "sound_307.mp3",
        1001: "stream_MAIN_F31_F328.mp3",
        1002: "stream_MAIN_F533_F594.mp3",
        1003: "stream_MAIN_F614_F669.mp3",
        1004: "stream_MAIN_F682_F720.mp3",
        1005: "stream_MAIN_F3993_F4054.mp3",
    }

    pcm_clips = {}
    for sid, fname in sorted(SOUND_MAP.items()):
        orig_path = os.path.join(AUDIO_CACHE, fname)
        wav_path = os.path.join(AUDIO_CACHE, fname.rsplit(".", 1)[0] + ".wav")
        with open(orig_path, "rb") as af:
            data["audio"][str(sid)] = {
                "mime": "audio/wav" if fname.endswith(".wav") else "audio/mpeg",
                "b64": base64.b64encode(af.read()).decode("ascii")
            }
        sr, pcm = load_pcm_wav(wav_path)
        pcm_clips[sid] = (sr, pcm)

    # Save compact web JSON
    # Compact mainFrames by omitting empty frames as null
    web_data = dict(data)
    compact_main = []
    for fr in data["mainFrames"]:
        if not fr["place"] and not fr["remove"] and not fr["sounds"]:
            compact_main.append(None)
        else:
            compact_main.append(fr)
    web_data["mainFrames"] = compact_main

    web_json_path = os.path.join(SCRATCH, "extracted", "web_bundle.json")
    with open(web_json_path, "w", encoding="utf-8") as f:
        json.dump(web_data, f, separators=(",", ":"))
    print(f"Wrote {web_json_path}: {os.path.getsize(web_json_path)} bytes")

    # Write binary assets.bin for C++ native exe
    bin_path = os.path.join(SRC_DIR, "assets.bin")
    write_binary_pack(bin_path, data, pcm_clips)
    print(f"Wrote {bin_path}: {os.path.getsize(bin_path)} bytes")


def write_binary_pack(path, data, pcm_clips):
    buf = bytearray()
    buf += b"CHKA"
    buf += struct.pack("<I", 1)

    def write_paths(paths):
        buf.extend(struct.pack("<H", len(paths)))
        for p in paths:
            buf.extend(struct.pack("<ffH", p["x"], p["y"], len(p["s"])))
            for seg in p["s"]:
                if len(seg) == 2:
                    buf.extend(struct.pack("<Bff", 0, seg[0], seg[1]))
                else:
                    buf.extend(struct.pack("<Bffff", 1, seg[0], seg[1], seg[2], seg[3]))

    def write_rgba(c):
        buf.extend(struct.pack("<BBBB", c[0], c[1], c[2], c[3]))

    def write_mat(m):
        buf.extend(struct.pack("<6f", *m))

    # 1. Bitmaps
    bmps = sorted(data["bitmaps"].items(), key=lambda x: int(x[0]))
    buf.extend(struct.pack("<I", len(bmps)))
    for k, b64 in bmps:
        raw = base64.b64decode(b64)
        buf.extend(struct.pack("<HI", int(k), len(raw)))
        buf.extend(raw)

    # 2. Sounds (PCM 16-bit mono)
    snds = sorted(pcm_clips.items())
    buf.extend(struct.pack("<I", len(snds)))
    for sid, (sr, pcm) in snds:
        buf.extend(struct.pack("<HII", sid, sr, len(pcm) // 2))
        buf.extend(pcm)

    # 3. Shapes
    shps = sorted(data["shapes"].items(), key=lambda x: int(x[0]))
    buf.extend(struct.pack("<I", len(shps)))
    for k, sh in shps:
        buf.extend(struct.pack("<H4fH", int(k), *sh["b"], len(sh["g"])))
        for g in sh["g"]:
            buf.extend(struct.pack("<H", len(g["f"])))
            for fi in g["f"]:
                st = fi["st"]
                if st["t"] == "solid":
                    buf.append(0); write_rgba(st["c"])
                elif st["t"] in ("linear", "radial"):
                    buf.append(1 if st["t"] == "linear" else 2)
                    write_mat(st["m"])
                    buf.append(len(st["s"]))
                    for rat, col in st["s"]:
                        buf.append(rat); write_rgba(col)
                elif st["t"] == "bitmap":
                    buf.append(3)
                    buf.extend(struct.pack("<H", st["bid"]))
                    write_mat(st["m"])
                write_paths(fi["p"])
            buf.extend(struct.pack("<H", len(g["l"])))
            for li in g["l"]:
                buf.extend(struct.pack("<f", li["st"]["w"]))
                write_rgba(li["st"]["c"])
                write_paths(li["p"])

    # 4. Morphs
    mphs = sorted(data["morphs"].items(), key=lambda x: int(x[0]))
    buf.extend(struct.pack("<I", len(mphs)))
    for k, m in mphs:
        buf.extend(struct.pack("<HH", int(k), len(m["f"])))
        for st in m["f"]:
            if st["t"] == "solid":
                buf.append(0); write_rgba(st["c1"]); write_rgba(st["c2"])
            elif st["t"] in ("linear", "radial"):
                buf.append(1 if st["t"] == "linear" else 2)
                write_mat(st["m1"]); write_mat(st["m2"])
                buf.append(len(st["s1"]))
                for (r1, c1), (r2, c2) in zip(st["s1"], st["s2"]):
                    buf.append(r1); write_rgba(c1); buf.append(r2); write_rgba(c2)
            elif st["t"] == "bitmap":
                buf.append(3); buf.extend(struct.pack("<H", st["bid"]))
                write_mat(st["m1"]); write_mat(st["m2"])
        buf.extend(struct.pack("<H", len(m["l"])))
        for ls in m["l"]:
            buf.extend(struct.pack("<ff", ls["w1"], ls["w2"]))
            write_rgba(ls["c1"]); write_rgba(ls["c2"])
        buf.extend(struct.pack("<I", len(m["p"])))
        for qa, qb in m["p"]:
            buf.extend(struct.pack("<6f6f", *qa, *qb))
        buf.extend(struct.pack("<H", len(m["fl"])))
        for fl in m["fl"]:
            buf.extend(struct.pack("<HH", fl["sidx"], len(fl["loops"])))
            for lp in fl["loops"]:
                buf.extend(struct.pack("<H", len(lp)))
                for eidx, rev in lp:
                    buf.extend(struct.pack("<HB", eidx, rev))
        buf.extend(struct.pack("<H", len(m["ls"])))
        for ls in m["ls"]:
            buf.extend(struct.pack("<HH", ls["sidx"], len(ls["strips"])))
            for strip in ls["strips"]:
                buf.extend(struct.pack("<H", len(strip)))
                for eidx in strip:
                    buf.extend(struct.pack("<H", eidx))

    # 5. Fonts
    fnts = sorted(data["fonts"].items(), key=lambda x: int(x[0]))
    buf.extend(struct.pack("<I", len(fnts)))
    for k, fnt in fnts:
        buf.extend(struct.pack("<HH", int(k), len(fnt["glyphs"])))
        for gp in fnt["glyphs"]:
            write_paths(gp)

    # 6. Texts
    txts = sorted(data["texts"].items(), key=lambda x: int(x[0]))
    buf.extend(struct.pack("<I", len(txts)))
    for k, t in txts:
        buf.extend(struct.pack("<H", int(k)))
        write_mat(t["m"])
        buf.extend(struct.pack("<H", len(t["r"])))
        for r in t["r"]:
            buf.extend(struct.pack("<H", r["fid"]))
            write_rgba(r["c"])
            buf.extend(struct.pack("<fffH", r["h"], r["x"], r["y"], len(r["g"])))
            for gi, adv in r["g"]:
                buf.extend(struct.pack("<Hf", gi, adv))

    # 7. EditTexts
    ets = sorted(data["editTexts"].items(), key=lambda x: int(x[0]))
    buf.extend(struct.pack("<I", len(ets)))
    for k, et in ets:
        vb = et["var"].encode("ascii"); ib = et["init"].encode("ascii")
        buf.extend(struct.pack("<H4fB", int(k), *et["b"], len(vb)))
        buf.extend(vb)
        buf.append(len(ib))
        buf.extend(ib)
        buf.extend(struct.pack("<f", et["size"]))
        write_rgba(et["c"])
        buf.extend(struct.pack("<BBB", et["align"], 1 if et["ro"] else 0, 1 if et["border"] else 0))

    # 8. Buttons
    btns = sorted(data["buttons"].items(), key=lambda x: int(x[0]))
    buf.extend(struct.pack("<I", len(btns)))
    for k, recs in btns:
        buf.extend(struct.pack("<HH", int(k), len(recs)))
        for r in recs:
            buf.extend(struct.pack("<BHH", r["st"], r["cid"], r["d"]))
            write_mat(r["m"])
            buf.extend(struct.pack("<4h4h", *r["cx"][0], *r["cx"][1]))

    def write_frames(frames):
        buf.extend(struct.pack("<I", len(frames)))
        for fr in frames:
            buf.extend(struct.pack("<HHH", len(fr["place"]), len(fr["remove"]), len(fr["sounds"])))
            for pl in fr["place"]:
                fl = 0
                if "mv" in pl: fl |= 1
                if "cid" in pl: fl |= 2
                if "m" in pl: fl |= 4
                if "cx" in pl: fl |= 8
                if "rat" in pl: fl |= 16
                if "nm" in pl: fl |= 32
                buf.extend(struct.pack("<HB", pl["d"], fl))
                if fl & 2: buf.extend(struct.pack("<H", pl["cid"]))
                if fl & 4: write_mat(pl["m"])
                if fl & 8: buf.extend(struct.pack("<4h4h", *pl["cx"][0], *pl["cx"][1]))
                if fl & 16: buf.extend(struct.pack("<H", pl["rat"]))
                if fl & 32:
                    nb = pl["nm"].encode("ascii")
                    buf.append(len(nb)); buf.extend(nb)
            for dp in fr["remove"]:
                buf.extend(struct.pack("<H", dp))
            for s in fr["sounds"]:
                buf.extend(struct.pack("<HBBHB", s["id"], 1 if s["stop"] else 0, 1 if s["noMult"] else 0, s["loops"], len(s["env"])))
                for p44, lv, rv in s["env"]:
                    buf.extend(struct.pack("<Iff", p44, lv, rv))

    # 9. Sprites
    sprs = sorted(data["sprites"].items(), key=lambda x: int(x[0]))
    buf.extend(struct.pack("<I", len(sprs)))
    for k, sp in sprs:
        buf.extend(struct.pack("<HH", int(k), sp["fc"]))
        write_frames(sp["frames"])

    # 10. MainFrames
    write_frames(data["mainFrames"])

    with open(path, "wb") as f:
        f.write(buf)


if __name__ == "__main__":
    build()
