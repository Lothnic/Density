"""libfilm.so (ARM64) -> C++, one C++ function per function of the library.

Registers are local variables. Around a call the argument registers go through the Ctx, results come back the same way,
and callee-saved registers simply stay in the caller's locals. Which registers a function really reads and writes is
worked out over the whole library first, so only those are moved; the same pass checks that every function keeps to the
normal calling rules, because the translation relies on them.
"""
import re, sys, os, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from arm import load_dis, Elf, functions, plt_map
from emit import emit, cond, X, W, R as RG
import imports

SPB = 1 << 31
def xb(n): return 1 << n
def vb(n): return 1 << (32 + n)
ALLREG = (1 << 64) - 1
ARGS = sum(xb(k) for k in range(9)) | sum(vb(k) for k in range(8))
RETS = xb(0) | xb(1) | vb(0) | vb(1) | vb(2) | vb(3)
LINK = xb(29) | xb(30) | SPB
PASS = ARGS | LINK
CLOB = sum(xb(k) for k in range(19)) | sum(vb(k) for k in range(8)) | sum(vb(k) for k in range(16, 32))
SAVED = sum(xb(k) for k in range(19, 29)) | sum(vb(k) for k in range(8, 16))
JUMPTO, GETCONTEXT = 0x178184, 0x178214     # register restore and save of the library's own unwinder

TOK = re.compile(r'\b([xv])(\d+)\b|\bsp\b')
DEF = re.compile(r'\b(?:([xv])(\d+)|(sp)) = ')


def names(mask):
    return [('sp' if k == 31 else f'x{k}') if k < 32 else f'v{k-32}' for k in range(64) if mask >> k & 1]


def slot(n): return 'c->x[31]' if n == 'sp' else f'c->{n[0]}[{n[1:]}]'


def usedef(t):
    u = d = 0; at = set()
    for m in DEF.finditer(t):
        at.add(m.start())
        d |= SPB if m.group(3) else (xb if m.group(1) == 'x' else vb)(int(m.group(2)))
    for m in TOK.finditer(t):
        if m.start() in at: continue
        if m.group(0) == 'sp': u |= SPB
        else: u |= (xb if m.group(1) == 'x' else vb)(int(m.group(2)))
    return u, d


class Block:
    __slots__ = ('a', 'end', 'ins', 'text', 'use', 'use0', 'de', 'kind', 'arg', 'succ', 'pad', 'live', 'steps')


class Func:
    __slots__ = ('a', 'b', 'sites', 'ins', 'blocks', 'order', 'tables', 'W', 'R', 'raw', 'labels', 'name')


class Lib:
    def __init__(s, so, dis):
        s.least = False
        s.elf = Elf(so); s.ins = load_dis(dis); s.at = {i.a: k for k, i in enumerate(s.ins)}
        s.plt = plt_map(s.elf, s.ins)
        t = s.elf.sec['.text']; s.t0, s.t1 = t['addr'], t['addr'] + t['size']
        rng = {a: (a, b, l) for a, b, l in functions(s.elf)}
        rng[JUMPTO] = (JUMPTO, GETCONTEXT, []); rng[GETCONTEXT] = (GETCONTEXT, 0x1782b0, [])
        s.sym = {v: n for n, sh, v, z, i in s.elf.sym if sh and i & 15 == 2}
        starts = sorted(rng)
        # anything called or stored as a pointer must be a known start
        s.odd = []
        for i in s.ins:
            if i.m == 'bl' and i.a < s.t1 and i.o[0][1] < s.t1 and i.o[0][1] not in rng: s.odd.append(('call into the middle', i))
        for o, ty, sy, ad in s.elf.rel:
            v = ad if ty == 1027 else s.elf.sym[sy][2] + ad if ty == 257 and s.elf.sym[sy][1] else 0
            if s.t0 <= v < s.t1 and v not in rng: s.odd.append(('pointer into the middle', hex(o), hex(v)))
        s.fn = {}
        for a in starts:
            f = Func(); f.a, f.b, f.sites = rng[a]; f.name = s.sym.get(a, ''); f.W = f.R = 0
            k0 = s.at[f.a]; k1 = k0
            while k1 < len(s.ins) and s.ins[k1].a < f.b: k1 += 1
            f.ins = s.ins[k0:k1]; s.fn[a] = f
        s.imp = imports.order(s.elf)

    # ---- jump tables -----------------------------------------------------------------------------------------------
    def constants(s, f):
        """Constants held in registers at each block start, following the known edges."""
        val = {f.a: {}}; work = [f.a]
        def step(st, i):
            m, o = i.m, i.o
            if m in ('adr', 'adrp'): st[o[0]] = o[1][1]; return
            if m == 'add' and o[0][0] == 'x' and o[1][0] == 'x' and o[2][0] == 'i' and len(o) == 3 and o[1] in st:
                st[o[0]] = st[o[1]] + o[2][1]; return
            if m == 'orr' and o[0][0] == 'x' and o[1] == ('x', 31) and o[2][0] == 'x' and len(o) == 3 and o[2] in st:
                st[o[0]] = st[o[2]]; return
            if m in ('bl', 'blr'):
                for k in range(19): st.pop(('x', k), None)
                return
            if m[:2] == 'st' or m in ('b', 'ret', 'br', 'cbz', 'cbnz', 'tbz', 'tbnz') or m[:2] == 'b.': return
            for q in o[:2 if m in ('ldp', 'ldpsw') else 1]:
                if q[0] in 'xw' and len(q) == 2: st.pop(('x', q[1]), None)
            for q in o:
                if q[0] == 'mem' and q[3] != 'off' and q[1][0] == 'x': st.pop(q[1], None)
        s.step = step
        while work:
            a = work.pop(); b = f.blocks[a]; st = dict(val[a])
            for i in b.ins: step(st, i)
            for t in b.succ + ([b.pad] if b.pad else []):
                if t not in val: val[t] = dict(st); work.append(t)
                else:
                    old = val[t]; new = {k: v for k, v in old.items() if st.get(k) == v}
                    if len(new) != len(old): val[t] = new; work.append(t)
        return val

    def table(s, f, b, val):
        """Targets of the indirect branch that ends block b, or None for a tail call."""
        i = b.ins[-1]; r = i.o[0]; st = dict(val.get(b.a, {})); before = []
        for q in b.ins[:-1]:
            before.append((q, dict(st))); s.step(st, q)
        def last(reg, n):
            for k in range(n - 1, -1, -1):
                q = before[k][0]
                if q.o and q.o[0][0] in 'xw' and len(q.o[0]) == 2 and q.o[0][1] == reg[1] and q.m[:2] != 'st': return k
            return None
        k = last(r, len(before))
        if k is None: return None
        q, sq = before[k]
        if q.m != 'add' or q.o[2][0] not in 'xw': return None
        base = sq.get(q.o[1]); sh = q.o[3][2] if len(q.o) > 3 else 0
        j = last(q.o[2], k)
        if base is None or j is None: return None
        l, sl = before[j]
        if l.m not in ('ldrb', 'ldrh', 'ldrsw', 'ldrsb', 'ldrsh') or l.o[1][0] != 'mem': return None
        tb = sl.get(l.o[1][1])
        if tb is None: return None
        n, sg = {'ldrb': (1, False), 'ldrh': (2, False), 'ldrsw': (4, True), 'ldrsb': (1, True), 'ldrsh': (2, True)}[l.m]
        # the bound: nearest "compare index with N, leave if higher" above the branch
        size = 2048; at = s.at[i.a]; s.unbound = getattr(s, 'unbound', [])
        for k in range(at - 1, max(s.at[f.a], at - 60), -1):
            if s.ins[k].m in ('b.hi', 'b.ls'):
                for z in range(k - 1, max(s.at[f.a], k - 8), -1):
                    q = s.ins[z]
                    if q.m == 'subs' and q.o[0][1] == 31 and q.o[2][0] == 'i': size = q.o[2][1] + 1; break
                    if q.m in ('subs', 'adds', 'ands', 'ccmp'): break
                break
        out = []
        for e in range(size):
            v = int.from_bytes(s.elf.read(tb + e * n, n), 'little', signed=sg)
            t = base + (v << sh)
            if t & 3 or not f.a <= t < f.b: s.unbound.append((hex(i.a), size, e)); break
            out.append(t)
        return sorted(set(out)) or None

    # ---- blocks ----------------------------------------------------------------------------------------------------
    def build(s, f):
        f.tables = {}; pads = {}
        for a, b, p in f.sites:
            for k in range(a, b, 4): pads[k] = p
        while True:
            lead = {f.a} | {p for _, _, p in f.sites}
            for i in f.ins:
                m = i.m
                if m == 'b' or m[:2] == 'b.' or m in ('cbz', 'cbnz', 'tbz', 'tbnz'):
                    t = i.o[-1][1]
                    if f.a <= t < f.b: lead.add(t)
                    lead.add(i.a + 4)
                elif m in ('bl', 'blr', 'br', 'ret', 'brk', 'udf'): lead.add(i.a + 4)
            for t in f.tables.values(): lead |= set(t)
            f.blocks = {}; f.order = []; cur = None
            for i in f.ins:
                if i.a in lead or cur is None:
                    cur = Block(); cur.a = i.a; cur.ins = []; f.blocks[i.a] = cur; f.order.append(cur)
                cur.ins.append(i); cur.end = i.a + 4
            for b in f.order: s.finish(f, b, pads)
            val = s.constants(f); new = 0
            for b in f.order:
                if b.ins[-1].m == 'br' and b.ins[-1].a not in f.tables and b.a in val:
                    t = s.table(f, b, val)
                    if t: f.tables[b.ins[-1].a] = t; new += 1
            if not new: break
        f.labels = set()
        for b in f.order:
            if b.pad: f.labels.add(b.pad)
            if b.kind in ('goto', 'if', 'switch'): f.labels |= set(b.arg if b.kind == 'switch' else [b.arg])
        # keep only what can be reached
        seen = {f.a}; work = [f.a]
        while work:
            b = f.blocks[work.pop()]
            for t in b.succ + ([b.pad] if b.pad else []):
                if t not in seen: seen.add(t); work.append(t)
        f.order = [b for b in f.order if b.a in seen]

    def finish(s, f, b, pads):
        """Kind of the last instruction and where it leads."""
        i = b.ins[-1]; m = i.m; b.pad = None; b.arg = None; nx = i.a + 4; b.succ = []
        thru = [nx] if nx < f.b else []
        if m == 'ret': b.kind = 'ret'; assert i.o == [('x', 30)]
        elif m == 'b' and f.a <= i.o[0][1] < f.b: b.kind = 'goto'; b.arg = i.o[0][1]; b.succ = [b.arg]
        elif m == 'b': b.kind = 'tail'; b.arg = s.target(i.o[0][1])
        elif m[:2] == 'b.' or m in ('cbz', 'cbnz', 'tbz', 'tbnz'):
            b.kind = 'if'; b.arg = i.o[-1][1]; assert f.a <= b.arg < f.b, i; b.succ = [b.arg] + thru
        elif m in ('bl', 'blr'):
            b.kind = 'call'; b.arg = s.target(i.o[0][1]) if m == 'bl' else ('reg', i.o[0]); b.pad = pads.get(i.a); b.succ = thru
        elif m == 'br':
            t = f.tables.get(i.a)
            if t: b.kind = 'switch'; b.arg = t; b.succ = list(t)
            else: b.kind = 'tail'; b.arg = ('reg', i.o[0])
        elif m in ('brk', 'udf'): b.kind = 'stop'
        else: b.kind = 'next'; b.succ = thru

    def target(s, t):
        """('fn', address) inside the library or ('imp', name) outside."""
        if t in s.plt:
            n, v = s.plt[t]
            return ('fn', v) if v else ('imp', n)
        return ('fn', t)

    # ---- register sets ---------------------------------------------------------------------------------------------
    def sets(s, t):
        """(registers read, registers written) by the thing called."""
        if t[0] == 'fn': f = s.fn[t[1]]; return f.R, f.W
        if t[0] == 'reg': return (LINK if s.least else ARGS | LINK), RETS
        sg = imports.SIG[t[1]]
        if sg == '*': return (LINK if s.least else ARGS | LINK), xb(0) | vb(0)
        r, a = sg.split(':'); u = nx = nv = 0
        for ch in a:
            if ch == 'x': u |= xb(nx); nx += 1
            else: u |= vb(nv); nv += 1
        return u, {'x': xb(0), 's': vb(0), 'd': vb(0), '-': 0}[r]

    def prepare(s, f):
        """Texts and register use of the straight parts."""
        for b in f.order:
            last = None; b.text = []; b.use = b.use0 = b.de = 0; b.steps = []
            body = b.ins if b.kind in ('next', 'stop') else b.ins[:-1]
            for i in body:
                t, last = emit(i, last)
                if not t: continue
                u, d = usedef(t); b.text.append((i.a, t)); b.steps.append((i, u, d))
                b.use |= u & ~b.de
                if not (i.m in ('stp', 'str', 'stur') and i.o[-1][0] == 'mem' and i.o[-1][1] in (('sp',), ('x', 29))) and f.a != GETCONTEXT: b.use0 |= u & ~b.de
                b.de |= d
            i = b.ins[-1]
            if b.kind == 'if':
                m = i.m
                if m[:2] == 'b.': e = cond(m[2:], last)
                elif m in ('cbz', 'cbnz'): e = f'({"!" if m == "cbz" else "!!"}({RG(i.o[0])}))'
                else: e = f'({"!" if m == "tbz" else ""}(({X(i.o[0])}) >> {i.o[1][1]} & 1))'
                b.text.append((i.a, f'if {e if e[0] == "(" else "(" + e + ")"} goto L_{b.arg:x};'))
                u, _ = usedef(e); b.steps.append((i, u, 0)); b.use |= u & ~b.de; b.use0 |= u & ~b.de
            elif b.kind == 'switch' or (b.kind in ('call', 'tail') and b.arg[0] == 'reg'):
                u = xb(i.o[0][1]); b.steps.append((i, u, 0)); b.use |= u & ~b.de; b.use0 |= u & ~b.de

    def solve(s):
        """Fixpoint over the whole library: W = result registers a function may change, R = registers it reads."""
        fs = list(s.fn.values()); ch = True; n = 0
        while ch:
            ch = False; n += 1
            for f in fs:
                w = 0
                for b in f.order:
                    w |= b.de & RETS
                    if b.kind in ('call', 'tail'): w |= s.sets(b.arg)[1] & RETS
                if w != f.W: f.W = w; ch = True
        ch = True; k = 0; users = {}
        for f in fs: f.R = 0
        for f in fs:
            for b in f.order:
                if b.kind in ('call', 'tail') and b.arg[0] == 'fn': users.setdefault(b.arg[1], set()).add(f.a)
        work = set(s.fn)
        while work:
            f = s.fn[work.pop()]; k += 1
            if s.live(f): work |= users.get(f.a, set())
        return n, k

    def live(s, f):
        for b in f.order: b.live = 0
        ch = True; f.raw = 0
        while ch:
            ch = False
            for b in reversed(f.order):
                out = 0
                for t in b.succ: out |= f.blocks[t].live
                if b.kind == 'call':
                    r, w = s.sets(b.arg); out &= ~CLOB if b.arg[0] != 'imp' else ~(CLOB & ~(RETS & ~w)); out |= r | (xb(30) if 0 else 0)
                    out &= ~xb(30)
                    if b.pad: out |= f.blocks[b.pad].live & ~(xb(0) | xb(1))
                elif b.kind == 'tail':
                    r, w = s.sets(b.arg); out = r | (f.W & ~w)
                elif b.kind == 'ret': out = f.W
                l = (b.use0 if s.least else b.use) | (out & ~b.de)
                if l != b.live: b.live = l; ch = True
        f.raw = f.blocks[f.a].live; r = f.raw & PASS
        if r != f.R: f.R = r; return True
        return False

    # ---- checks ----------------------------------------------------------------------------------------------------
    def check(s, f):
        """Reports code that reads a register it cannot know, or reads (not saves) a caller's register."""
        out = []
        dirty = {f.a: CLOB & ~ARGS}; mine = {f.a: SAVED}; work = [f.a]
        while work:
            a = work.pop(); b = f.blocks[a]; d, o = dirty[a], mine[a]
            for i, u, w in b.steps: d &= ~w; o &= ~w
            if b.kind == 'call': d = (d & ~s.sets(b.arg)[1]) | (CLOB & ~RETS)
            for t in b.succ + ([b.pad] if b.pad else []):
                dd = d & ~(xb(0) | xb(1)) if t == b.pad and t not in b.succ else d
                nd, no = dirty.get(t, 0) | dd, mine.get(t, 0) | o
                if t not in dirty or nd != dirty[t] or no != mine[t]: dirty[t], mine[t] = nd, no; work.append(t)
        for b in f.order:
            d, o = dirty[b.a], mine[b.a]
            for i, u, w in b.steps:
                if u & d: out.append((hex(f.a), repr(i), 'unknown value in', names(u & d)))
                if u & o and not i.m[:2] == 'st': out.append((hex(f.a), repr(i), "caller's register", names(u & o)))
                d &= ~w; o &= ~w
            if b.kind in ('call', 'tail'):
                r = s.sets(b.arg)[0]
                if b.arg[0] == 'fn' and r & d: out.append((hex(f.a), repr(b.ins[-1]), 'unknown argument', names(r & d)))
        return out

    # ---- output ----------------------------------------------------------------------------------------------------
    def code(s, f):
        o = []; used = 0
        for b in f.order:
            lab = f'L_{b.a:x}: ' if b.a in f.labels else ''
            if lab: o.append(lab + ';')
            for a, t in b.text:
                o.append('    ' + t + f'  // {a:x}')
                u, d = usedef(t); used |= u | d
            i = b.ins[-1]; nx = i.a + 4
            if b.kind == 'ret':
                o.append('    ' + ''.join(f'{slot(r)} = {r}; ' for r in names(f.W)) + f'RET({i.a:#x});'); used |= f.W | xb(30) | SPB
            elif b.kind == 'goto': o.append(f'    goto L_{b.arg:x};')
            elif b.kind == 'switch':
                r = f'x{i.o[0][1]}'; used |= xb(i.o[0][1])
                o.append(f'    switch ({r} - BASE) {{ ' + ' '.join(f'case {t:#x}: goto L_{t:x};' for t in b.arg) + f' default: bad_jump(c, {f.a:#x}, {r}); }}')
            elif b.kind == 'call':
                live = 0
                for t in b.succ: live |= f.blocks[t].live
                t, u = s.call(b, f'x30 = BASE + {nx:#x}ull; ', live, i); used |= u | xb(30) | SPB
                if b.pad:
                    t = f'TRY({t}, {b.pad:x})'; used |= xb(0) | xb(1)
                o.append('    ' + t + f'  // {i.a:x}')
                if not b.succ: o.append(f'    guest_trap(c, {nx:#x});')
            elif b.kind == 'tail':
                r, w = s.sets(b.arg); keep = f.W & ~w; used |= keep
                t, u = s.call(b, ''.join(f'{slot(n)} = {n}; ' for n in names(keep)), w & f.W if b.arg[0] == 'imp' else 0, i); used |= u | SPB | xb(30)
                if b.arg[0] == 'imp': t += ' ' + ''.join(f'{slot(n)} = {n}; ' for n in names(w & f.W))
                o.append('    ' + t + f' RET({i.a:#x});')
            elif b.kind == 'next' and not b.succ: o.append(f'    guest_trap(c, {nx:#x});')
            # a block whose successor in memory was dropped or is not next needs nothing: order is kept
        u = f.a == GETCONTEXT and ALLREG or used
        head = [f'void f_{f.a:x}(Ctx *c) {{  // {f.name}']
        xs = [n for n in names(u) if n[0] != 'v']; vs = [n for n in names(u) if n[0] == 'v']
        ini = lambda n: slot(n) if (f.R >> (31 if n == 'sp' else int(n[1:]) + (32 if n[0] == 'v' else 0))) & 1 or n == 'sp' or n == 'x30' else '0' if n[0] != 'v' else '{}'
        if xs: head.append('    u64 ' + ', '.join(f'{n} = {ini(n)}' for n in xs) + ';')
        if vs: head.append('    V ' + ', '.join(f'{n} = {ini(n)}' for n in vs) + ';')
        head.append(f'    LOCALS ENTER({f.a:#x})')
        return '\n'.join(head + o + ['}'])

    def call(s, b, before, live, i):
        """Text of a call and the registers it mentions."""
        t = b.arg; r, w = s.sets(t); used = r & ALLREG
        if t[0] == 'imp' and imports.SIG[t[1]] != '*':
            ret, a = imports.SIG[t[1]].split(':'); nx = nv = 0; p = []
            for ch in a:
                if ch == 'x': p.append(f'x{nx}'); nx += 1
                else: p.append(f'{"F0" if ch == "s" else "D0"}(v{nv})'); nv += 1
            e = f'i_{t[1]}({", ".join(p)})'
            if ret == 'x': e = f'x0 = {e}' if live & xb(0) else f'(void){e}'; used |= xb(0)
            elif ret in 'sd': e = f'v0 = {"FS" if ret == "s" else "DS"}({e})' if live & vb(0) else f'(void){e}'; used |= vb(0)
            return before + e + ';', used
        st = ''.join(f'{slot(n)} = {n}; ' for n in names((r & PASS) | LINK if t[0] != 'fn' else (r | SPB | xb(30))))
        used |= LINK if t[0] != 'fn' else 0
        g = f'f_{t[1]:x}(c);' if t[0] == 'fn' else f'w_{t[1]}(c);' if t[0] == 'imp' else f'call_address(c, x{t[1][1]});'
        if t[0] == 'reg': used |= xb(t[1][1])
        rl = ''.join(f' {n} = {slot(n)};' for n in names(w & live)); used |= w & live
        # the pointer is read before x30 changes
        if t[0] == 'reg' and before.startswith('x30'): g = f'call_address(c, t_);'; before = f'{{ u64 t_ = x{t[1][1]}; ' + before; rl += ' }'
        return before + st + g + ' CALLED()' + rl, used


def main():
    so, dis, out, parts = sys.argv[1], sys.argv[2], sys.argv[3], int(sys.argv[4])
    t0 = time.time(); L = Lib(so, dis)
    for f in L.fn.values(): L.build(f); L.prepare(f)
    # first with calls through pointers reading nothing: what is then read is certain, and must be known
    L.least = True; L.solve(); bad = []
    for f in L.fn.values():
        if f.a not in (JUMPTO, GETCONTEXT): bad += L.check(f)
    L.least = False; n, k = L.solve()
    tails = [b.ins[-1] for f in L.fn.values() for b in f.order if b.kind == 'tail' and b.arg[0] == 'reg']
    print('tables without a sure size', L.unbound)
    print(len(tails), 'tail calls through pointers;', sum(1 for i in L.ins if i.m == 'br' and i.a < L.t1), 'indirect branches in all')
    print(f'{len(L.fn)} functions, {sum(len(f.tables) for f in L.fn.values())} jump tables, {sum(len(f.order) for f in L.fn.values())} blocks, '
          f'{n} rounds, {k} visits, {time.time()-t0:.1f} s')
    print(len(L.odd), 'odd references', L.odd[:10]); print(len(bad), 'broken rules')
    for x in bad[:40]: print('  ', *x)
    os.makedirs(out, exist_ok=True)
    fs = [f for f in L.fn.values() if f.a != JUMPTO]; tot = sum(len(f.ins) for f in fs); groups = [[] for _ in range(parts)]; at = 0
    for f in fs: groups[min(parts - 1, at * parts // tot)].append(f); at += len(f.ins)
    with open(f'{out}/functions.h', 'w') as h:
        h.write('#pragma once\n#include "guest.h"\n#include "host.h"\n')
        for f in L.fn.values(): h.write(f'void f_{f.a:x}(Ctx *);\n')
    for g, fl in enumerate(groups):
        with open(f'{out}/part{g:02d}.cpp', 'w') as h:
            h.write('#include "functions.h"\n\n' + '\n\n'.join(L.code(f) for f in fl) + '\n')
    with open(f'{out}/table.cpp', 'w') as h:
        h.write(f'#include "functions.h"\n\nextern const u64 textStart = {L.t0:#x}, textEnd = {L.t1:#x};\nstruct Entry {{ u32 at; Fn f; const char *name; }};\nextern const Entry entries[] = {{\n')
        for f in L.fn.values(): h.write(f'    {{ {f.a:#x}, f_{f.a:x}, "{f.name}" }},\n')
        h.write(f'}};\nextern const int entryCount = {len(L.fn)};\n')
        h.write('extern const Fn importTable[] = {\n')
        for nm, k in sorted(L.imp.items(), key=lambda z: z[1]): h.write(f'    {"nullptr" if nm in imports.DATA else "w_" + nm},  // {k}\n')
        h.write(f'}};\nextern const char *const importNames[] = {{ {", ".join(chr(34) + nm + chr(34) for nm, k in sorted(L.imp.items(), key=lambda z: z[1]))} }};\nextern const int importCount = {len(L.imp)};\n')
    with open(f'{out}/import_wrappers.h', 'w') as h:
        for nm in L.imp:
            if nm in imports.DATA: continue
            sg = imports.SIG[nm]
            if sg == '*': h.write(f'void w_{nm}(Ctx *);\n'); continue
            ret, a = sg.split(':'); nx = nv = 0; p = []
            for ch in a:
                if ch == 'x': p.append(f'c->x[{nx}]'); nx += 1
                else: p.append(f'{"F0" if ch == "s" else "D0"}(c->v[{nv}])'); nv += 1
            e = f'i_{nm}({", ".join(p)})'
            e = {'x': f'c->x[0] = {e}', 's': f'c->v[0] = FS({e})', 'd': f'c->v[0] = DS({e})', '-': e}[ret]
            h.write(f'static inline void w_{nm}(Ctx *c) {{ {e}; }}\n')
    print(f'written, {time.time()-t0:.1f} s')


if __name__ == '__main__': main()
