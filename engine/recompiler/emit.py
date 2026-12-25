"""One ARM64 instruction -> C++ statements. Registers are the locals x0..x30, sp, v0..v31 and the flags fn fz fc fv."""

ARR = {'8b': (8, 8, 0), '16b': (16, 8, 1), '4h': (4, 16, 0), '8h': (8, 16, 1), '2s': (2, 32, 0), '4s': (4, 32, 1), '1d': (1, 64, 0), '2d': (2, 64, 1)}
FULL = {8: 16, 16: 8, 32: 4, 64: 2}
EB = {'b': 8, 'h': 16, 's': 32, 'd': 64}


def ut(b): return f'u{b}x{FULL[b]}'
def st(b): return f's{b}x{FULL[b]}'
def ft(b): return f'f{b}x{FULL[b]}'


def X(o):
    if o[0] == 'sp': return 'sp'
    return '0ull' if o[1] == 31 else f'x{o[1]}'


def W(o):
    if o[0] == 'sp': return '(u32)sp'
    return '0u' if o[1] == 31 else f'(u32)x{o[1]}'


def R(o): return X(o) if o[0] in ('x', 'sp') else W(o)
def V(o): return f'v{o[1]}'


def setx(o, e):
    if o[0] == 'sp': return f'sp = {e};'
    if o[1] == 31: return f'(void)({e});'
    return f'x{o[1]} = {e};'


def setw(o, e):
    if o[0] == 'sp': return f'sp = (u32)({e});'
    if o[1] == 31: return f'(void)({e});'
    return f'x{o[1]} = (u32)({e});'


def setr(o, e): return setx(o, e) if o[0] in ('x', 'sp') else setw(o, e)
def is64(o): return o[0] in ('x', 'sp')
def lit(v, w64): return f'{v & (2**64-1):#x}ull' if w64 else f'{v & 0xffffffff:#x}u'


def shifted(o, sh, w64):
    """Second operand with a shift or an extend."""
    t = R(o) if sh is None or sh[1] in ('lsl', 'lsr', 'asr', 'ror') else None
    bits = 64 if w64 else 32; u, s = f'u{bits}', f's{bits}'
    if sh is None: return t
    k, n = sh[1], sh[2]
    if k == 'lsl': return t if n == 0 else f'({t} << {n})'
    if k == 'lsr': return t if n == 0 else f'({t} >> {n})'
    if k == 'asr': return t if n == 0 else f'({u})(({s})({t}) >> {n})'
    if k == 'ror': return f'ROR{bits}({t}, {n})'
    src = X(o)
    e = {'uxtb': f'({u})(u8)({src})', 'uxth': f'({u})(u16)({src})', 'uxtw': f'({u})(u32)({src})', 'uxtx': f'({u})({src})',
         'sxtb': f'({u})({s})(s8)({src})', 'sxth': f'({u})({s})(s16)({src})', 'sxtw': f'({u})({s})(s32)({src})', 'sxtx': f'({u})({src})'}[k]
    return e if n == 0 else f'({e} << {n})'


def op2(o, k, w64):
    """Operand k and an optional shift after it."""
    if o[k][0] == 'i':
        v = o[k][1]
        if len(o) > k + 1: v <<= o[k + 1][2]
        return lit(v, w64)
    return shifted(o[k], o[k + 1] if len(o) > k + 1 else None, w64)


# ---- conditions ----------------------------------------------------------------------------------------------------
GEN = {'eq': 'fz', 'ne': '!fz', 'hs': 'fc', 'cs': 'fc', 'lo': '!fc', 'cc': '!fc', 'mi': 'fn', 'pl': '!fn', 'vs': 'fv', 'vc': '!fv',
       'hi': '(fc && !fz)', 'ls': '(!fc || fz)', 'ge': '(fn == fv)', 'lt': '(fn != fv)', 'gt': '(!fz && fn == fv)', 'le': '(fz || fn != fv)', 'al': '1'}
SUB = {'eq': '{a} == {b}', 'ne': '{a} != {b}', 'hs': '{a} >= {b}', 'lo': '{a} < {b}', 'hi': '{a} > {b}', 'ls': '{a} <= {b}',
       'ge': '{sa} >= {sb}', 'lt': '{sa} < {sb}', 'gt': '{sa} > {sb}', 'le': '{sa} <= {sb}'}
FCM = {'eq': '{a} == {b}', 'ne': '!({a} == {b})', 'mi': '{a} < {b}', 'pl': '!({a} < {b})', 'lo': '{a} < {b}', 'hs': '!({a} < {b})', 'ls': '{a} <= {b}',
       'hi': '!({a} <= {b})', 'ge': '{a} >= {b}', 'lt': '!({a} >= {b})', 'gt': '{a} > {b}', 'le': '!({a} > {b})', 'vs': '__builtin_isunordered({a}, {b})',
       'vc': '!__builtin_isunordered({a}, {b})'}


def cond(c, last):
    """last tells which compare set the flags inside this block, so the plain comparison can be used."""
    c = {'cs': 'hs', 'cc': 'lo'}.get(c, c)
    if last in ('sub32', 'sub64') and c in SUB:
        b = last[3:]
        return '(' + SUB[c].format(a=f'(u{b})ca', b=f'(u{b})cb', sa=f'(s{b})ca', sb=f'(s{b})cb') + ')'
    if last in ('f32', 'f64') and c in FCM:
        p = 'sf' if last == 'f32' else 'df'
        return '(' + FCM[c].format(a=p + 'a', b=p + 'b') + ')'
    return GEN[c]


def flags_sub(a, b, w64):
    n = 64 if w64 else 32
    return f'{{ ca = {a}; cb = {b}; FLAGS_SUB{n}(); }}'


def flags_add(a, b, w64):
    n = 64 if w64 else 32
    return f'{{ ca = {a}; cb = {b}; FLAGS_ADD{n}(); }}'


def fp0(o): return {'s': 'F0', 'd': 'D0'}[o[0]] + f'(v{o[1]})'
def setfp(o, e): return f'v{o[1]} = {"FS" if o[0] == "s" else "DS"}({e});'


def modimm(w):
    """Constant of movi, mvni, fmov, orr and bic (vector) from the instruction bits."""
    q, op, cm = w >> 30 & 1, w >> 29 & 1, w >> 12 & 15
    i8 = (w >> 16 & 7) << 5 | (w >> 5 & 31)
    if cm < 8: v = i8 << (8 * (cm >> 1)); v |= v << 32
    elif cm < 12: v = i8 << (8 * (cm >> 1 & 1)); v |= v << 16; v |= v << 32
    elif cm == 12: v = i8 << 8 | 0xff; v |= v << 32
    elif cm == 13: v = i8 << 16 | 0xffff; v |= v << 32
    elif cm == 14 and op == 0: v = int.from_bytes(bytes([i8] * 8), 'little')
    elif cm == 14: v = sum(0xff << (8 * k) for k in range(8) if i8 >> k & 1)
    elif op == 0:
        s = (i8 >> 7) << 31 | ((0x3e if not i8 >> 6 & 1 else 0) | 0) ; e = i8 >> 6 & 1
        exp = ((1 - e) << 7) | ((0x7c if e else 0)) | (i8 >> 4 & 3)
        v = (i8 >> 7) << 31 | exp << 23 | (i8 & 15) << 19; v |= v << 32
    else:
        e = i8 >> 6 & 1
        exp = ((1 - e) << 10) | (0x3fc if e else 0) | (i8 >> 4 & 3)
        v = (i8 >> 7) << 63 | exp << 52 | (i8 & 15) << 48
    v &= 2**64 - 1
    inv = op == 1 and cm != 14 and cm != 15
    return v, (v if q else 0), inv


def vq(o, e):
    """Assign a vector result, clearing the top half for 64-bit forms."""
    return f'v{o[1]} = {"" if ARR[o[2]][2] else "LO"}((V)({e}));'


def shuf(b, a, c, idx):
    t = ut(b)
    return f'__builtin_shufflevector(({t}){a}, ({t}){c}, {", ".join(map(str, idx))})'


def lane(o):
    b = EB[o[2]]
    return f'(({ut(b)})v{o[1]})[{o[3]}]'


class Unsupported(Exception): pass


BIN = {'add': '+', 'sub': '-', 'mul': '*'}
LOG = {'and': '({a} & {b})', 'orr': '({a} | {b})', 'eor': '({a} ^ {b})', 'bic': '({a} & ~{b})', 'orn': '({a} | ~{b})'}


def emit(i, last=None):
    """Returns (C++ text, new value of 'last')."""
    m, o = i.m, i.o
    keep = last
    if m == 'hint': return '', keep

    # ---- vector forms first ----
    if o and o[0][0] == 'v' and m not in ('ld1', 'st1'):
        return vec(i), keep

    # ---- integer arithmetic ----
    if m in ('add', 'sub'):
        w = is64(o[0]); a = R(o[1]); b = op2(o, 2, w)
        return setr(o[0], f'{a} {BIN[m]} {b}'), keep
    if m in ('adds', 'subs'):
        w = is64(o[1]) or is64(o[0]); a = R(o[1]); b = op2(o, 2, w); n = 64 if w else 32
        t = flags_sub(a, b, w) if m == 'subs' else flags_add(a, b, w)
        if not (o[0][0] in 'xw' and o[0][1] == 31): t += ' ' + setr(o[0], f'(u{n})ca {"-" if m == "subs" else "+"} (u{n})cb')
        return t, f'sub{n}' if m == 'subs' else None
    if m == 'sbcs':
        return f'{{ u64 a_ = {X(o[1])}, b_ = ~{X(o[2])}; u128 r_ = (u128)a_ + b_ + (fc ? 1 : 0); u64 s_ = (u64)r_; fc = (r_ >> 64) != 0; fv = ((~(a_ ^ b_) & (a_ ^ s_)) >> 63) != 0; fn = (s_ >> 63) != 0; fz = s_ == 0; {setx(o[0], "s_")} }}', None
    if m in ('and', 'orr', 'eor', 'bic', 'orn'):
        w = is64(o[0]); a = R(o[1]); b = op2(o, 2, w)
        return setr(o[0], LOG[m].format(a=a, b=b)), keep
    if m in ('ands', 'bics'):
        w = is64(o[0]); a = R(o[1]); b = op2(o, 2, w); n = 64 if w else 32
        t = f'{{ u{n} r_ = {a} & {"~" if m == "bics" else ""}({b}); fn = (r_ >> {n-1}) != 0; fz = r_ == 0; fc = 0; fv = 0; '
        t += (setr(o[0], 'r_') if o[0][1] != 31 else '') + ' }'
        return t, None
    if m == 'mov' and o[1][0] == 'i':
        return setr(o[0], lit(o[1][1], is64(o[0]))), keep
    if m == 'movk':
        sh = o[2][2] if len(o) > 2 else 0; w = is64(o[0]); mask = (2**64 - 1 if w else 2**32 - 1) & ~(0xffff << sh)
        return setr(o[0], f'({R(o[0])} & {lit(mask, w)}) | {lit(o[1][1] << sh, w)}'), keep
    if m in ('adr', 'adrp'):
        return setx(o[0], f'(BASE + {o[1][1]:#x}ull)'), keep
    if m in ('madd', 'msub'):
        return setr(o[0], f'{R(o[3])} {"+" if m == "madd" else "-"} {R(o[1])} * {R(o[2])}'), keep
    if m in ('smaddl', 'smsubl', 'umaddl', 'umsubl'):
        s = '(u64)(s64)(s32)' if m[0] == 's' else '(u64)(u32)'
        return setx(o[0], f'{X(o[3])} {"+" if "add" in m else "-"} {s}{W(o[1])} * {s}{W(o[2])}'), keep
    if m == 'umulh': return setx(o[0], f'(u64)(((u128){X(o[1])} * {X(o[2])}) >> 64)'), keep
    if m == 'smulh': return setx(o[0], f'(u64)(((s128)(s64){X(o[1])} * (s64){X(o[2])}) >> 64)'), keep
    if m in ('udiv', 'sdiv'):
        return setr(o[0], f'{m}{64 if is64(o[0]) else 32}({R(o[1])}, {R(o[2])})'), keep
    if m in ('lsl', 'lsr', 'asr'):
        n = 64 if is64(o[0]) else 32
        k = str(o[2][1]) if o[2][0] == 'i' else f'({R(o[2])} & {n-1})'
        if m == 'asr': return setr(o[0], f'(u{n})((s{n})({R(o[1])}) >> {k})'), keep
        return setr(o[0], f'(u{n})({R(o[1])}) {"<<" if m == "lsl" else ">>"} {k}'), keep
    if m in ('ubfx', 'sbfx', 'ubfiz', 'sbfiz', 'bfi', 'bfxil'):
        n = 64 if is64(o[0]) else 32; p, w_ = o[2][1], o[3][1]; w = n == 64; mask = (1 << w_) - 1; s = f'(u{n})({R(o[1])})'
        if m == 'ubfx': return setr(o[0], f'({s} >> {p}) & {lit(mask, w)}'), keep
        if m == 'sbfx': return setr(o[0], f'(u{n})((s{n})({s} << {n-p-w_}) >> {n-w_})'), keep
        if m == 'ubfiz': return setr(o[0], f'({s} & {lit(mask, w)}) << {p}'), keep
        if m == 'sbfiz': return setr(o[0], f'(u{n})((s{n})({s} << {n-w_}) >> {n-w_-p})'), keep
        if m == 'bfi': return setr(o[0], f'({R(o[0])} & {lit(~(mask << p), w)}) | (({s} & {lit(mask, w)}) << {p})'), keep
        return setr(o[0], f'({R(o[0])} & {lit(~mask, w)}) | (({s} >> {p}) & {lit(mask, w)})'), keep
    if m in ('sxtb', 'sxth', 'sxtw'):
        n = 64 if is64(o[0]) else 32; b = {'b': 8, 'h': 16, 'w': 32}[m[3]]
        return setr(o[0], f'(u{n})(s{n})(s{b})({X(o[1])})'), keep
    if m == 'extr':
        n = 64 if is64(o[0]) else 32; k = o[3][1]
        return setr(o[0], f'({R(o[2])} >> {k}) | ({R(o[1])} << {n-k})' if k else R(o[2])), keep
    if m in ('clz', 'rbit', 'rev', 'rev16'):
        n = 64 if is64(o[0]) else 32
        return setr(o[0], f'{m}_{n}({R(o[1])})'), keep
    if m in ('csel', 'csinc', 'csinv', 'csneg'):
        c = cond(o[3][1], last); b = R(o[2])
        b = {'csel': b, 'csinc': f'{b} + 1', 'csinv': f'~{b}', 'csneg': f'-({b})'}[m]
        if m == 'csneg': b = f'0 - {R(o[2])}'
        return setr(o[0], f'{c} ? {R(o[1])} : {b}'), keep
    if m in ('ccmp', 'ccmn'):
        w = is64(o[0]); b = lit(o[1][1], w) if o[1][0] == 'i' else R(o[1]); f = o[2][1]
        t = flags_sub(R(o[0]), b, w) if m == 'ccmp' else flags_add(R(o[0]), b, w)
        return f'if ({cond(o[3][1], last)}) {t} else {{ fn = {f>>3&1}; fz = {f>>2&1}; fc = {f>>1&1}; fv = {f&1}; }}', None

    # ---- memory ----
    if m[:2] in ('ld', 'st') and m not in ('ldadd', 'ldaddal', 'stg'):
        t = mem(i)
        if t is not None: return t, keep
    if m in ('ldadd', 'ldaddal', 'swpal', 'casal'):
        n = 64 if is64(o[0]) else 32; a = X(o[2][1])
        if m == 'casal': return setr(o[0], f'cas{n}({a}, {R(o[0])}, {R(o[1])})'), keep
        f = 'swp' if m == 'swpal' else 'ldadd'
        return setr(o[1], f'{f}{n}({a}, {R(o[0])})'), keep

    # ---- scalar floating point ----
    if m in ('fadd', 'fsub', 'fmul', 'fdiv', 'fnmul') :
        a = fp0(o[1]); b = fp0(o[2]) if o[2][0] in 'sd' else laneF(o[2])
        e = f'{a} {dict(fadd="+", fsub="-", fmul="*", fdiv="/", fnmul="*")[m]} {b}'
        return setfp(o[0], f'-({e})' if m == 'fnmul' else e), keep
    if m in ('fmadd', 'fmsub', 'fnmadd', 'fnmsub'):
        f = 'fmaf' if o[0][0] == 's' else 'fma'; a, b, c = fp0(o[1]), fp0(o[2]), fp0(o[3])
        neg = {'fmadd': ('', ''), 'fmsub': ('-', ''), 'fnmadd': ('-', '-'), 'fnmsub': ('', '-')}[m]
        return setfp(o[0], f'__builtin_{f}({neg[0]}{a}, {b}, {neg[1]}{c})'), keep
    if m in ('fmla', 'fmls') and o[0][0] in 'sd':
        f = 'fmaf' if o[0][0] == 's' else 'fma'
        return setfp(o[0], f'__builtin_{f}({"-" if m == "fmls" else ""}{fp0(o[1])}, {laneF(o[2])}, {fp0(o[0])})'), keep
    if m in ('fmax', 'fmin', 'fmaxnm', 'fminnm'):
        return setfp(o[0], f'{m}_({fp0(o[1])}, {fp0(o[2])})'), keep
    if m == 'fabd': return setfp(o[0], f'__builtin_fabsf({fp0(o[1])} - {fp0(o[2])})'), keep
    if m in ('fabs', 'fneg', 'fsqrt', 'frintm', 'frintp', 'frinta'):
        s = 'f' if o[0][0] == 's' else ''; a = fp0(o[1])
        return setfp(o[0], {'fabs': f'__builtin_fabs{s}({a})', 'fneg': f'-{a}', 'fsqrt': f'__builtin_sqrt{s}({a})', 'frintm': f'__builtin_floor{s}({a})',
                            'frintp': f'__builtin_ceil{s}({a})', 'frinta': f'__builtin_round{s}({a})'}[m]), keep
    if m == 'fcvt': return setfp(o[0], f'({"float" if o[0][0] == "s" else "double"}){fp0(o[1])}'), keep
    if m in ('fcmp', 'fccmp'):
        s = o[0][0]; p = 'sf' if s == 's' else 'df'
        b = (f'{o[1][1]!r}' + ('f' if s == 's' else '')) if o[1][0] in 'fi' and o[1][0] != 's' else fp0(o[1])
        if o[1][0] == 'i': b = '0.0f' if s == 's' else '0.0'
        t = f'{{ {p}a = {fp0(o[0])}; {p}b = {b}; FLAGS_F({p}a, {p}b); }}'
        if m == 'fcmp': return t, 'f32' if s == 's' else 'f64'
        f = o[2][1]
        return f'if ({cond(o[3][1], last)}) {t} else {{ fn = {f>>3&1}; fz = {f>>2&1}; fc = {f>>1&1}; fv = {f&1}; }}', None
    if m == 'fcsel': return f'v{o[0][1]} = {cond(o[3][1], last)} ? {"SLO" if o[0][0] == "s" else "LO"}(v{o[1][1]}) : {"SLO" if o[0][0] == "s" else "LO"}(v{o[2][1]});', keep
    if m == 'fmov':
        d, s = o
        if s[0] == 'f' or s[0] == 'i':
            return setfp(d, float(s[1]).hex() + ('f' if d[0] == 's' else '')), keep
        if d[0] in 'sd' and s[0] in 'sd': return f'v{d[1]} = {"SLO" if d[0] == "s" else "LO"}(v{s[1]});', keep
        if d[0] == 's': return f'v{d[1]} = WS({W(s)});', keep
        if d[0] == 'd': return f'v{d[1]} = XS({X(s)});', keep
        if d[0] == 'w': return setw(d, f'W0(v{s[1]})'), keep
        if d[0] == 'x': return setx(d, f'X0(v{s[1]})'), keep
    if m in ('scvtf', 'ucvtf'):
        d, s = o[0], o[1]; T = 'float' if d[0] == 's' else 'double'; g = 's' if m[0] == 's' else 'u'
        if s[0] in 'xw': e = f'({T})({g}{64 if s[0] == "x" else 32})({R(s)})'
        else: e = f'({T})({g}{32 if s[0] == "s" else 64}){"W0" if s[0] == "s" else "X0"}(v{s[1]})'
        return setfp(d, e), keep
    if m[:4] == 'fcvt' and m[4] in 'zmpa':
        d, s = o[0], o[1]; a = fp0(s); f = '' if s[0] == 'd' else 'f'
        if m[4] == 'm': a = f'__builtin_floor{f}({a})'
        elif m[4] == 'p': a = f'__builtin_ceil{f}({a})'
        elif m[4] == 'a': a = f'__builtin_round{f}({a})'
        if len(o) > 2: a = f'((double){a} * {float(2 ** o[2][1])!r})'
        b = 64 if d[0] in 'xd' else 32
        e = f'cvt{"s" if m[5] == "s" else "u"}{b}({a})'
        if d[0] in 'xw': return setr(d, e), keep
        return f'v{d[1]} = {"WS" if b == 32 else "XS"}({e});', keep

    # ---- lanes and reductions with a scalar result ----
    if m == 'mov' and o[1][0] == 've':
        return f'v{o[0][1]} = {"WS" if o[1][2] == "s" else "XS"}({lane(o[1])});', keep
    if m == 'umov': return setr(o[0], lane(o[1])), keep
    if m == 'ins':
        b = EB[o[0][2]]; s = lane(o[1]) if o[1][0] == 've' else f'(u{b})({X(o[1])})'
        return f'{{ {ut(b)} t_ = ({ut(b)})v{o[0][1]}; t_[{o[0][3]}] = {s}; v{o[0][1]} = (V)t_; }}', keep
    if m == 'addv': return f'v{o[0][1]} = WS(addv_4s(v{o[1][1]}));', keep
    if m == 'addp': return f'v{o[0][1]} = XS(v{o[1][1]}[0] + v{o[1][1]}[1]);', keep
    if m == 'faddp': return f'v{o[0][1]} = FS(((f32x4)v{o[1][1]})[0] + ((f32x4)v{o[1][1]})[1]);', keep
    if m in ('smaxv', 'sminv', 'umaxv'): return f'v{o[0][1]} = WS({m}_{o[1][2]}(v{o[1][1]}));', keep
    if m == 'cmgt' and o[0][0] == 'd': return f'v{o[0][1]} = XS((s64)v{o[1][1]}[0] > (s64)v{o[2][1]}[0] ? ~0ull : 0);', keep
    if m == 'movi' and o[0][0] == 'd':
        v, hi, inv = modimm(i.w); return f'v{o[0][1]} = XS({v:#x}ull);', keep

    # ---- system ----
    if m == 'mrs':
        if o[1][1] == 'TPIDR_EL0': return setx(o[0], '(u64)c->tls'), keep
        if o[1][1] == 'NZCV': return setx(o[0], '((u64)fn << 31 | (u64)fz << 30 | (u64)fc << 29 | (u64)fv << 28)'), keep
        return setx(o[0], '0ull'), keep
    if m == 'msr': return f'{{ u64 t_ = {X(o[1])}; fn = t_ >> 31 & 1; fz = t_ >> 30 & 1; fc = t_ >> 29 & 1; fv = t_ >> 28 & 1; }}', None
    if m in ('brk', 'udf', 'stg'): return f'guest_trap(c, {i.a:#x});', keep
    raise Unsupported(repr(i))


def laneF(o):
    b = EB[o[2]]
    return f'(({ft(b)})v{o[1]})[{o[3]}]'


def vec(i):
    m, o = i.m, i.o
    d = o[0]; n, b, q = ARR[d[2]]
    U, S, F = ut(b), st(b), ft(b) if b >= 32 else None
    def v(k): return V(o[k])
    if m in ('movi', 'mvni') or (m == 'fmov' and len(o) == 2 and o[1][0] in 'fi'):
        lo, hi, inv = modimm(i.w)
        if inv: lo ^= 2**64 - 1; hi = hi ^ (2**64 - 1) if i.w >> 30 & 1 else 0
        return f'v{d[1]} = (V){{ {lo:#x}ull, {hi:#x}ull }};'
    if m in ('bic', 'orr') and o[1][0] == 'i':
        lo, hi, _ = modimm(i.w & ~(1 << 29)); inv = m == 'bic'
        c = f'(V){{ {lo:#x}ull, {hi:#x}ull }}'
        return vq(d, f'v{d[1]} & ~{c}' if inv else f'v{d[1]} | {c}')
    if m in ('and', 'orr', 'eor', 'bic', 'orn'):
        return vq(d, LOG[m].format(a=v(1), b=v(2)))
    if m == 'bsl': return vq(d, f'(v{d[1]} & {v(1)}) | (~v{d[1]} & {v(2)})')
    if m == 'bit': return vq(d, f'(v{d[1]} & ~{v(2)}) | ({v(1)} & {v(2)})')
    if m == 'bif': return vq(d, f'(v{d[1]} & {v(2)}) | ({v(1)} & ~{v(2)})')
    if m == 'not': return vq(d, f'~{v(1)}')
    if m in ('add', 'sub', 'mul'):
        r = f'SPL{b}({v(2)}, {o[2][3]})' if o[2][0] == 've' else f'({U}){v(2)}'
        return vq(d, f'({U}){v(1)} {BIN[m]} ({U}){r}')
    if m == 'mla': return vq(d, f'({U})v{d[1]} + ({U}){v(1)} * ({U}){v(2)}')
    if m == 'neg': return vq(d, f'({U}){{}} - ({U}){v(1)}')
    if m == 'abs': return vq(d, f'__builtin_elementwise_abs(({S}){v(1)})')
    if m in ('smax', 'smin', 'umax', 'umin'):
        T = S if m[0] == 's' else U
        return vq(d, f'__builtin_elementwise_{m[1:]}(({T}){v(1)}, ({T}){v(2)})')
    if m[:2] == 'cm':
        T = U if m in ('cmhi', 'cmhs') else S
        r = f'({T}){{}}' if o[2][0] == 'i' else f'({T}){v(2)}'
        if m == 'cmtst': return vq(d, f'(({U}){v(1)} & ({U}){v(2)}) != ({U}){{}}')
        return vq(d, f'({T}){v(1)} {dict(cmeq="==", cmge=">=", cmgt=">", cmhi=">", cmhs=">=", cmlt="<", cmle="<=")[m]} {r}')
    if m[:3] == 'fcm':
        r = f'({F}){{}}' if o[2][0] in 'fi' else f'({F}){v(2)}'
        return vq(d, f'({F}){v(1)} {dict(fcmeq="==", fcmge=">=", fcmgt=">", fcmlt="<", fcmle="<=")[m]} {r}')
    if m in ('fadd', 'fsub', 'fmul', 'fdiv'):
        r = f'({F})SPL{b}({v(2)}, {o[2][3]})' if o[2][0] == 've' else f'({F}){v(2)}'
        return vq(d, f'({F}){v(1)} {dict(fadd="+", fsub="-", fmul="*", fdiv="/")[m]} {r}')
    if m in ('fmla', 'fmls'):
        r = f'({F})SPL{b}({v(2)}, {o[2][3]})' if o[2][0] == 've' else f'({F}){v(2)}'
        return vq(d, f'__builtin_elementwise_fma({"-" if m == "fmls" else ""}({F}){v(1)}, {r}, ({F})v{d[1]})')
    if m in ('fmax', 'fmin', 'fmaxnm', 'fminnm'): return vq(d, f'{m}_(({F}){v(1)}, ({F}){v(2)})')
    if m == 'fabd': return vq(d, f'__builtin_elementwise_abs(({F}){v(1)} - ({F}){v(2)})')
    if m == 'fabs': return vq(d, f'__builtin_elementwise_abs(({F}){v(1)})')
    if m == 'fneg': return vq(d, f'-({F}){v(1)}')
    if m == 'fsqrt': return vq(d, f'__builtin_elementwise_sqrt(({F}){v(1)})')
    if m in ('frintm', 'frintp', 'frinta'): return vq(d, f'__builtin_elementwise_{dict(frintm="floor", frintp="ceil", frinta="round")[m]}(({F}){v(1)})')
    if m == 'scvtf': return vq(d, f'__builtin_convertvector(({S}){v(1)}, {F})')
    if m == 'ucvtf': return vq(d, f'__builtin_convertvector(({U}){v(1)}, {F})')
    if m in ('fcvtzs', 'fcvtzu'): return vq(d, f'{m}_{b}(({F}){v(1)})')
    if m in ('fcvtl', 'fcvtl2'): return f'v{d[1]} = fcvtl_({v(1)}, {2 if m.endswith("2") else 0});'
    if m == 'fcvtn': return f'v{d[1]} = fcvtn_({v(1)});'
    if m == 'fcvtn2': return f'v{d[1]} = fcvtn2_(v{d[1]}, {v(1)});'
    if m in ('ushll', 'sshll', 'shll', 'ushll2', 'sshll2', 'shll2'):
        s = f'HI({v(1)})' if m.endswith('2') else v(1); g = 's' if m[0:2] == 'ss' else 'u'
        k = o[2][1]; e = f'{g}xtl{b//2}({s})'
        return f'v{d[1]} = (V)(({U}){e} << {k});' if k else f'v{d[1]} = {e};'
    if m == 'shl': return vq(d, f'({U}){v(1)} << {o[2][1]}')
    if m == 'ushr': return vq(d, f'({U}){v(1)} >> {o[2][1]}' if o[2][1] < b else f'({U}){{}}')
    if m == 'sshr': return vq(d, f'({S}){v(1)} >> {min(o[2][1], b-1)}')
    if m == 'usra': return vq(d, f'({U})v{d[1]} + (({U}){v(1)} >> {o[2][1]})' if o[2][1] < b else f'v{d[1]}')
    if m == 'ssra': return vq(d, f'({U})v{d[1]} + ({U})(({S}){v(1)} >> {min(o[2][1], b-1)})')
    if m in ('ushl', 'sshl'): return vq(d, f'{m}_{b}({v(1)}, {v(2)})')
    if m == 'xtn': return f'v{d[1]} = xtn_{b}({v(1)});'
    if m == 'uqxtn': return f'v{d[1]} = uqxtn_{b}({v(1)});'
    if m == 'rshrn': return f'v{d[1]} = xtn_{b}((V)((({ut(2*b)}){v(1)} + {1 << (o[2][1]-1)}) >> {o[2][1]}));'
    if m[:5] in ('saddl', 'ssubl', 'uaddl', 'usubl') or m[:5] == 'uaddw':
        g = m[0]; h = m.endswith('2'); x = lambda k: f'({U}){g}xtl{b//2}({"HI(" + v(k) + ")" if h else v(k)})'
        a = f'({U}){v(1)}' if m[4] == 'w' else x(1)
        return f'v{d[1]} = (V)({a} {"+" if "add" in m else "-"} {x(2)});'
    if m[:5] in ('smull', 'smlal', 'umull', 'umlal'):
        g = m[0]; h = m.endswith('2'); x = lambda k: f'({U}){g}xtl{b//2}({"HI(" + v(k) + ")" if h else v(k)})'
        acc = f'({U})v{d[1]} + ' if 'mla' in m else ''
        return f'v{d[1]} = (V)({acc}{x(1)} * {x(2)});'
    if m in ('sabd', 'uabd', 'saba', 'uaba'):
        T = S if m[0] == 's' else U
        e = f'(({U})__builtin_elementwise_max(({T}){v(1)}, ({T}){v(2)}) - ({U})__builtin_elementwise_min(({T}){v(1)}, ({T}){v(2)}))'
        return vq(d, f'({U})v{d[1]} + {e}' if m.endswith('a') else e)
    if m == 'uhadd': return vq(d, f'(({U}){v(1)} & ({U}){v(2)}) + ((({U}){v(1)} ^ ({U}){v(2)}) >> 1)')
    if m == 'uqsub': return vq(d, f'__builtin_elementwise_sub_sat(({U}){v(1)}, ({U}){v(2)})')
    if m == 'dup':
        if o[1][0] == 've': return vq(d, f'SPL{b}({v(1)}, {o[1][3]})')
        return vq(d, f'DUP{b}({X(o[1])})')
    if m in ('zip1', 'zip2'):
        s = n // 2 if m == 'zip2' else 0; L = FULL[b]; idx = []
        for k in range(n // 2): idx += [s + k, L + s + k]
        idx += [0] * (L - len(idx)); return vq(d, shuf(b, v(1), v(2), idx))
    if m in ('uzp1', 'uzp2'):
        s = int(m == 'uzp2'); L = FULL[b]; idx = [k for k in range(s, n, 2)] + [L + k for k in range(s, n, 2)]
        idx += [0] * (L - len(idx)); return vq(d, shuf(b, v(1), v(2), idx))
    if m in ('trn1', 'trn2'):
        s = int(m == 'trn2'); L = FULL[b]; idx = []
        for k in range(s, n, 2): idx += [k, L + k]
        idx += [0] * (L - len(idx)); return vq(d, shuf(b, v(1), v(2), idx))
    if m == 'ext':
        k = o[3][1]; assert q; return vq(d, shuf(8, v(1), v(2), [k + j for j in range(16)]))
    if m in ('rev64', 'rev32', 'rev16'):
        g = int(m[3:]) // b; idx = [(k // g) * g + g - 1 - k % g for k in range(FULL[b])]
        return vq(d, shuf(b, v(1), v(1), idx))
    if m == 'tbl':
        r = o[1][1]; e = ' | '.join(f'tbl1({V(t)}, {v(2)}, {16*k})' for k, t in enumerate(r))
        return vq(d, e)
    raise Unsupported(repr(i))


SZ = {'b': 1, 'h': 2, 'w': 4, 's': 4, 'x': 8, 'd': 8, 'q': 16}


def addr(o):
    """(address expression, statement before, statement after) of a memory operand."""
    _, b, off, mode = o; B = X(b)
    if off[0] == 'i':
        n = off[1]
        if mode == 'off': return (B if n == 0 else f'{B} + {n}' if n > 0 else f'{B} - {-n}'), '', ''
        s = f'{B} = {B} + {n}ll;' if n >= 0 else f'{B} = {B} - {-n}ll;'
        return (B, s, '') if mode == 'pre' else (B, '', s)
    r, k, n = off
    e = shifted(r, ('sh', k, n), True)
    if mode == 'post': return B, '', f'{B} = {B} + {e};'
    return f'{B} + {e}', '', ''


def ldval(o, a):
    k = o[0]
    if k == 'x': return f'LD(u64, {a})'
    if k == 'w': return f'(u64)LD(u32, {a})'
    if k == 'q': return f'LD(V, {a})'
    if k == 'd': return f'XS(LD(u64, {a}))'
    if k == 's': return f'WS(LD(u32, {a}))'
    if k == 'h': return f'WS(LD(u16, {a}))'
    if k == 'b': return f'WS(LD(u8, {a}))'


def stval(o, a):
    k = o[0]
    if k == 'x': return f'ST(u64, {a}, {X(o)});'
    if k == 'w': return f'ST(u32, {a}, {W(o)});'
    if k == 'q': return f'ST(V, {a}, v{o[1]});'
    if k == 'd': return f'ST(u64, {a}, X0(v{o[1]}));'
    if k == 's': return f'ST(u32, {a}, W0(v{o[1]}));'
    if k == 'h': return f'ST(u16, {a}, (u16)W0(v{o[1]}));'
    if k == 'b': return f'ST(u8, {a}, (u8)W0(v{o[1]}));'


def dst(o, e):
    if o[0] in 'xw':
        return f'(void)({e});' if o[1] == 31 else f'x{o[1]} = {e};'
    return f'v{o[1]} = {e};'


def mem(i):
    m, o = i.m, i.o
    if m in ('ldar', 'ldarb', 'ldaxr', 'ldxr'):
        n = {'x': 64, 'w': 32}[o[0][0]] if m != 'ldarb' else 8
        a = X(o[1][1]); t = setx(o[0], f'(u64)LDA(u{n}, {a})')
        if 'x' in m[2:]: t += f' c->excl = {R(o[0])};'
        return t
    if m in ('stlr', 'stlrb'):
        n = {'x': 64, 'w': 32}[o[0][0]] if m == 'stlr' else 8
        return f'STL(u{n}, {X(o[1][1])}, (u{n})({R(o[0])}));'
    if m in ('stlxr', 'stxr'):
        n = 64 if is64(o[1]) else 32
        return setw(o[0], f'stx{n}({X(o[2][1])}, c->excl, {R(o[1])})')
    if o[0][0] == 'list': return struct_mem(i)
    M = o[-1]; a, pre, post = addr(M)
    if m in ('ldr', 'ldur'): return ' '.join(p for p in (pre, (dst(o[0], ldval(o[0], a)) if not post else f'{{ auto t_ = {ldval(o[0], a)}; {post} {dst(o[0], "t_")} }}')) if p)
    if m in ('str', 'stur'): return ' '.join(p for p in (pre, stval(o[0], a), post) if p)
    if m in ('strb', 'sturb', 'strh', 'sturh'):
        n = 8 if m.endswith('b') else 16
        return ' '.join(p for p in (pre, f'ST(u{n}, {a}, (u{n})({X(o[0])}));', post) if p)
    if m in ('ldrb', 'ldurb', 'ldrh', 'ldurh', 'ldrsb', 'ldursb', 'ldrsh', 'ldursh', 'ldrsw', 'ldursw'):
        n = {'b': 8, 'h': 16, 'w': 32}[m[-1]]; s = 's' in m[2:]
        e = f'LD({"s" if s else "u"}{n}, {a})'
        e = f'(u64)(s64){e}' if s and o[0][0] == 'x' else f'(u64)(u32)(s32){e}' if s else f'(u64){e}'
        if post: return f'{{ u64 t_ = {e}; {post} {dst(o[0], "t_")} }}'
        return ' '.join(p for p in (pre, dst(o[0], e)) if p)
    if m in ('ldp', 'ldpsw'):
        z = SZ[o[0][0]] if m == 'ldp' else 4
        f = (lambda r, a: ldval(r, a)) if m == 'ldp' else (lambda r, a: f'(u64)(s64)LD(s32, {a})')
        return f'{{ {pre} u64 a_ = {a}; auto p_ = {f(o[0], "a_")}; auto q_ = {f(o[1], f"a_ + {z}")}; {post} {dst(o[0], "p_")} {dst(o[1], "q_")} }}'
    if m == 'stp':
        z = SZ[o[0][0]]
        if pre:     # the stored registers may be the base itself: take the values first
            return f'{{ u64 a_ = {a} {"+" if M[2][1] >= 0 else "-"} {abs(M[2][1])}; {stval(o[0], "a_")} {stval(o[1], f"a_ + {z}")} {pre} }}'
        return f'{{ u64 a_ = {a}; {stval(o[0], "a_")} {stval(o[1], f"a_ + {z}")} {post} }}'
    raise Unsupported(repr(i))


def struct_mem(i):
    m, o = i.m, i.o; regs = o[0][1]; ln = o[0][2]; M = o[1]; a, pre, post = addr(M)
    N = len(regs)
    if ln is not None:
        b = EB[regs[0][2]]; assert N == 1; r = regs[0][1]
        if m == 'ld1': return f'{{ {ut(b)} t_ = ({ut(b)})v{r}; t_[{ln}] = LD(u{b}, {a}); {post} v{r} = (V)t_; }}'
        if m == 'st1': return f'ST(u{b}, {a}, (({ut(b)})v{r})[{ln}]); {post}'
        raise Unsupported(repr(i))
    n, b, q = ARR[regs[0][2]]; names = [r[1] for r in regs]
    if m == 'ld1r':
        return f'{{ V t_ = DUP{b}(LD(u{b}, {a})); {post} v{names[0]} = {"" if q else "LO"}(t_); }}'
    if m == 'ld1':
        z = 16 if q else 8
        return '{ u64 a_ = %s; %s %s }' % (a, ' '.join(f'v{r} = ' + (f'LD(V, a_ + {16*k});' if q else f'XS(LD(u64, a_ + {8*k}));') for k, r in enumerate(names)), post)
    if m == 'st1':
        return '{ u64 a_ = %s; %s %s }' % (a, ' '.join(f'ST(V, a_ + {16*k}, v{r});' if q else f'ST(u64, a_ + {8*k}, X0(v{r}));' for k, r in enumerate(names)), post)
    k = int(m[2]); assert k == N
    t = ', '.join(f'v{r}' for r in names)
    if m[:2] == 'ld': return f'{{ V t_[{N}]; ldn<{N}, u{b}, {n}>({a}, t_); {post} ' + ' '.join(f'v{r} = t_[{j}];' for j, r in enumerate(names)) + ' }'
    return f'{{ V t_[{N}] = {{ {t} }}; stn<{N}, u{b}, {n}>({a}, t_); {post} }}'
