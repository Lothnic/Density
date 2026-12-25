"""Reads the disassembly of libfilm.so into plain Python tuples.

Operands become:
  ('x',n) ('w',n)            general registers, n=31 is the zero register
  ('sp',)                    stack pointer
  ('b'|'h'|'s'|'d'|'q', n)   scalar float registers
  ('v', n, '4s')             whole vector
  ('ve', n, 's', i)          one lane
  ('list', [ops], lane)      register list of ld1..st4, lane or None
  ('i', value) ('f', value)  constants
  ('sh', kind, amount)       lsl lsr asr ror msl and the extends uxtw sxtw uxtb ...
  ('mem', base, off, mode)   off is ('i',n) or (reg, kind, amount); mode off/pre/post
  ('a', value)               code or data address
  ('c', cond) ('sys', name)
"""
import re, struct, bisect

LINE = re.compile(r'^\s*([0-9a-f]+):\s+([0-9a-f]{8})\s+(\S+)\s*(.*?)\s*(?:<[^>]*>)?\s*(?://.*)?$')
CONDS = {'eq','ne','hs','lo','mi','pl','vs','vc','hi','ls','ge','lt','gt','le','al','cs','cc'}
SHIFTS = {'lsl','lsr','asr','ror','msl','uxtb','uxth','uxtw','uxtx','sxtb','sxth','sxtw','sxtx'}


def split_ops(s):
    out, depth, cur = [], 0, ''
    for ch in s:
        if ch in '[{':
            depth += 1
        elif ch in ']}':
            depth -= 1
        if ch == ',' and depth == 0:
            out.append(cur.strip()); cur = ''
        else:
            cur += ch
    if cur.strip():
        out.append(cur.strip())
    return out


def reg(t):
    if t == 'sp': return ('sp',)
    if t == 'xzr': return ('x', 31)
    if t == 'wzr': return ('w', 31)
    m = re.fullmatch(r'([xwbhsdq])(\d+)', t)
    if m: return (m.group(1), int(m.group(2)))
    m = re.fullmatch(r'v(\d+)\.(\d*)([bhsd])(?:\[(\d+)\])?', t)
    if m:
        if m.group(4) is not None:
            return ('ve', int(m.group(1)), m.group(3), int(m.group(4)))
        if m.group(2) == '':
            return ('ve', int(m.group(1)), m.group(3), None)
        return ('v', int(m.group(1)), m.group(2) + m.group(3))
    return None


def imm(t):
    t = t[1:]
    if re.fullmatch(r'-?0x[0-9a-fA-F]+', t): return ('i', int(t, 16))
    if re.fullmatch(r'-?\d+', t): return ('i', int(t))
    return ('f', float(t))


def operand(t):
    r = reg(t)
    if r: return r
    if t.startswith('#'): return imm(t)
    if t.startswith('0x'): return ('a', int(t, 16))
    if t.startswith('{'):
        m = re.fullmatch(r'\{\s*(.*?)\s*\}(?:\[(\d+)\])?', t)
        return ('list', [reg(p.strip()) for p in m.group(1).split(',')], None if m.group(2) is None else int(m.group(2)))
    if t.startswith('['):
        m = re.fullmatch(r'\[(.*?)\](!?)', t)
        p = [q.strip() for q in m.group(1).split(',')]
        base = reg(p[0]); mode = 'pre' if m.group(2) else 'off'
        if len(p) == 1: return ('mem', base, ('i', 0), mode)
        if p[1].startswith('#'): return ('mem', base, imm(p[1]), mode)
        kind, amt = 'lsl', 0
        if len(p) > 2:
            q = p[2].split()
            kind = q[0]; amt = int(q[1][1:]) if len(q) > 1 else 0
        return ('mem', base, (reg(p[1]), kind, amt), mode)
    q = t.split()
    if q[0] in SHIFTS:
        return ('sh', q[0], int(q[1][1:]) if len(q) > 1 else 0)
    if t in CONDS: return ('c', t)
    return ('sys', t)


class Ins:
    __slots__ = ('a', 'w', 'm', 'o', 't')
    def __init__(s, a, w, m, o, t): s.a, s.w, s.m, s.o, s.t = a, w, m, o, t
    def __repr__(s): return f'{s.a:x}: {s.m} {s.t}'


def parse_line(l):
    m = LINE.match(l)
    if not m: return None
    a, w, mn, t = int(m.group(1), 16), int(m.group(2), 16), m.group(3), m.group(4)
    ops = [operand(q) for q in split_ops(t)]
    # post-index memory: "[x0], #16" arrives as two operands
    if len(ops) >= 2 and ops[-2][0] == 'mem' and ops[-1][0] in ('i', 'x'):
        b = ops[-2]
        off = ops[-1] if ops[-1][0] == 'i' else (ops[-1], 'lsl', 0)
        ops = ops[:-2] + [('mem', b[1], off, 'post')]
    # llvm-objdump -M no-aliases prints a shift on unscaled register offsets, so take extend and shift from the bits
    if (w >> 27 & 7) == 7 and (w >> 24 & 3) == 0 and (w >> 21 & 1) and (w >> 10 & 3) == 2:
        opt = w >> 13 & 7; size = w >> 30; q = (w >> 26 & 1) and (w >> 23 & 1)
        b = ops[-1]; rm = w >> 16 & 31
        ops[-1] = ('mem', b[1], (('x' if opt & 1 else 'w', rm), {2: 'uxtw', 3: 'lsl', 6: 'sxtw', 7: 'sxtx'}[opt], (4 if q else size) if w >> 12 & 1 else 0), 'off')
    return Ins(a, w, mn, ops, t)


def load_dis(path):
    out = []
    for l in open(path):
        i = parse_line(l)
        if i: out.append(i)
    return out


class Elf:
    def __init__(s, path):
        s.d = open(path, 'rb').read(); d = s.d
        shoff, = struct.unpack_from('<Q', d, 40); n, ndx = struct.unpack_from('<HH', d, 60)
        raw = [struct.unpack_from('<IIQQQQIIQQ', d, shoff + 64 * i) for i in range(n)]
        names = raw[ndx][4]
        s.sec = {}
        for r in raw:
            e = d.index(b'\0', names + r[0])
            s.sec[d[names + r[0]:e].decode()] = dict(type=r[1], addr=r[3], off=r[4], size=r[5], ent=r[9])
        phoff, = struct.unpack_from('<Q', d, 32); pn, = struct.unpack_from('<H', d, 56)
        s.seg = []
        for i in range(pn):
            t, fl, off, va, pa, fs, ms, al = struct.unpack_from('<IIQQQQQQ', d, phoff + 56 * i)
            if t == 1: s.seg.append((va, off, fs, ms, fl))
        ds, st = s.sec['.dynsym'], s.sec['.dynstr']
        s.sym = []
        for i in range(ds['size'] // 24):
            nm, info, oth, shn, val, sz = struct.unpack_from('<IBBHQQ', d, ds['off'] + 24 * i)
            e = d.index(b'\0', st['off'] + nm)
            s.sym.append((d[st['off'] + nm:e].decode(), shn, val, sz, info))
        s.rel = []
        for sec in ('.rela.dyn', '.rela.plt'):
            r = s.sec[sec]
            for i in range(r['size'] // 24):
                o, inf, ad = struct.unpack_from('<QQq', d, r['off'] + 24 * i)
                s.rel.append((o, inf & 0xffffffff, inf >> 32, ad))
        s.got = {}
        for o, t, sy, ad in s.rel:
            if t in (1025, 1026):   # GLOB_DAT, JUMP_SLOT
                s.got[o] = s.sym[sy]
    def read(s, va, n):
        for a, off, fs, ms, fl in s.seg:
            if a <= va < a + fs: return s.d[off + va - a: off + va - a + n]
        raise ValueError(hex(va))


def functions(elf):
    """Function ranges from .eh_frame, with the address of the exception table of each."""
    eh = elf.sec['.eh_frame']; d = elf.d
    p, end = eh['off'], eh['off'] + eh['size']; delta = eh['addr'] - eh['off']
    def uleb(p):
        r = s = 0
        while True:
            b = d[p]; p += 1; r |= (b & 127) << s; s += 7
            if b < 128: return r, p
    def sleb(p):
        r = s = 0
        while True:
            b = d[p]; p += 1; r |= (b & 127) << s; s += 7
            if b < 128:
                if b & 64: r -= 1 << s
                return r, p
    def enc(p, e, relto=None):
        if e == 0xff: return None, p
        f = e & 15; at = p
        if f == 0: v, = struct.unpack_from('<Q', d, p); p += 8
        elif f == 1: v, p = uleb(p)
        elif f == 2: v, = struct.unpack_from('<H', d, p); p += 2
        elif f == 3: v, = struct.unpack_from('<I', d, p); p += 4
        elif f == 4: v, = struct.unpack_from('<Q', d, p); p += 8
        elif f == 9: v, p = sleb(p)
        elif f == 10: v, = struct.unpack_from('<h', d, p); p += 2
        elif f == 11: v, = struct.unpack_from('<i', d, p); p += 4
        elif f == 12: v, = struct.unpack_from('<q', d, p); p += 8
        else: raise ValueError(hex(e))
        if v and (e & 0x70) == 0x10: v += at + delta
        return v, p
    cies, out = {}, []
    while p < end:
        ln, = struct.unpack_from('<I', d, p); st = p + 4
        if ln == 0: break
        nx = st + ln
        idd, = struct.unpack_from('<I', d, st)
        if idd == 0:
            q = st + 5; e = d.index(b'\0', q); aug = d[q:e].decode(); q = e + 1
            _, q = uleb(q); _, q = sleb(q); _, q = uleb(q)
            fe, le = 0, 0xff
            if aug.startswith('z'):
                _, q = uleb(q)
                for ch in aug[1:]:
                    if ch == 'R': fe = d[q]; q += 1
                    elif ch == 'L': le = d[q]; q += 1
                    elif ch == 'P':
                        pe = d[q]; q += 1; _, q = enc(q, pe)
            cies[p] = (fe, le, aug)
        else:
            fe, le, aug = cies[st - idd]
            q = st + 4
            a, q = enc(q, fe); n, q = enc(q, fe & 15)
            lsda = None
            if aug.startswith('z'):
                _, q = uleb(q)
                if le != 0xff: lsda, q = enc(q, le)
            out.append((a, a + n, lsda or None))
        p = nx
    # call-site tables
    res = []
    for a, b, l in sorted(out):
        sites = []
        if l:
            sect = elf.sec['.gcc_except_table']; q = l - sect['addr'] + sect['off']
            dl = sect['addr'] - sect['off']
            lpe = d[q]; q += 1; lps = a
            if lpe != 0xff: lps, q = enc(q, lpe)
            tte = d[q]; q += 1
            if tte != 0xff: _, q = uleb(q)
            cse = d[q]; q += 1; n, q = uleb(q); e = q + n
            while q < e:
                s0, q = enc(q, cse & 15); n0, q = enc(q, cse & 15); lp, q = enc(q, cse & 15); act, q = uleb(q)
                if lp: sites.append((a + s0, a + s0 + n0, lps + lp))
        res.append((a, b, sites))
    return res


def plt_map(elf, ins):
    """PLT stub address -> (symbol name, local address or 0)."""
    p = elf.sec['.plt']; lo, hi = p['addr'], p['addr'] + p['size']
    by = {i.a: i for i in ins if lo <= i.a < hi}
    out = {}
    for a in sorted(by):
        i = by[a]
        if i.m == 'adrp':
            page = i.o[1][1]; j = by.get(a + 4)
            if j and j.m == 'ldr' and j.o[1][0] == 'mem':
                slot = page + j.o[1][2][1]
                if slot in elf.got:
                    s = elf.got[slot]; out[a] = (s[0], s[2] if s[1] else 0)
    return out
