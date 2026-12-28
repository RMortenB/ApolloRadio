#!/usr/bin/env python3
"""gen_dct4_080.py - generates sbr_dct-080.s, the 68080 SBR QMF banks of ApolloRadio's
float build of FAAD2. Part of ApolloRadio's build of FAAD2; GPL 2 or later, like FAAD2.

    gen_dct4_080.py [--check] [-o sbr_dct-080.s]

It emits one routine per QMF time slot:
  qmf_ana_slot_080      sbr_qmf_analysis_32: window, reorder, DCT-IV, X output
  qmf_dct2x_080         sbr_qmf_synthesis_64: reorder, two DCT-IVs, the double ring
                        buffer write and the window
  qmf_synth32_slot_080  sbr_qmf_synthesis_32 (downsampled SBR): pre-twiddle, DCT4_32 and
                        DST4_32, ring buffer and window

The 64-point DCT-IV is FAAD2's dct4_kernel (pre-modulation, 32-point complex FFT by
decimation in frequency, post-modulation with bit-reverse reordering), done in two
passes: pass 1 = pre-modulation and FFT stages 1-2 as 8 radix-4 blocks, pass 2 = stages
3-5 and the post-modulation on 4 blocks of 8 points in registers. Its coefficients come
from a table that sbr_dct.c builds from its own tables (dct4_080_init), in the order the
code reads them. DCT4_32/DST4_32 are FAAD2's straight-line C (sbr_dct32_gen.txt),
parsed and scheduled.

The loop bodies are list-scheduled for the 68080 FPU (one op per cycle, results after 6
cycles, stores 2 cycles) over fp0-fp7 and e8-e23 (three-operand forms; SR bit 11 needed
on AmigaOS, which the player sets). --check runs the generated code in a small simulator
against Python ports of FAAD2's C.
"""
import math, random, re, sys, argparse

# ---------------------------------------------------------------- FAAD2 tables
def faad_tables(path):
    src = open(path).read()
    def tab(name):
        m = re.search(r'static const real_t %s\[\] = \{(.*?)\};' % name, src, re.S)
        return [float(x) for x in re.findall(r'(?:FRAC|COEF)_CONST\(([-0-9.e]+)\)', m.group(1))]
    # the float build's dct4_64_tab is the second definition (after #else of the fixed-point one)
    ms = list(re.finditer(r'static const real_t dct4_64_tab\[\] = \{(.*?)\};', src, re.S))
    dct = [float(x) for x in re.findall(r'COEF_CONST\(([-0-9.e]+)\)', ms[-1].group(1))]
    return tab('w_array_real'), tab('w_array_imag'), dct

def f32(x):
    import struct
    return struct.unpack('f', struct.pack('f', x))[0]

def rev(x, bits):
    r = 0
    for _ in range(bits):
        r = r << 1 | (x & 1); x >>= 1
    return r

# ---------------------------------------------------------------- reference (port of the C)
def ref_dct4(inr, ini, wr, wi, t):
    R, I = list(inr), list(ini)
    for i in range(32):
        xr, xi = R[i], I[i]
        tmp = (xr + xi) * t[i]
        R[i] = xi * t[i + 64] + tmp
        I[i] = xr * t[i + 32] + tmp
    # fft_dif
    def bf(i, i2, w_r, w_i):
        p1r, p1i, p2r, p2i = R[i], I[i], R[i2], I[i2]
        dr, di = p1r - p2r, p1i - p2i
        R[i], I[i] = p1r + p2r, p1i + p2i
        R[i2], I[i2] = dr * w_r - di * w_i, dr * w_i + di * w_r
    for i in range(16): bf(i, i + 16, wr[i], wi[i])
    for j in range(8):
        bf(j, j + 8, wr[2 * j], wi[2 * j]); bf(j + 16, j + 24, wr[2 * j], wi[2 * j])
    for i in range(0, 32, 8):
        for q in range(4):
            a, b = i + q, i + q + 4
            p1r, p1i, p2r, p2i = R[a], I[a], R[b], I[b]
            R[a], I[a] = p1r + p2r, p1i + p2i
            dr, di = p1r - p2r, p1i - p2i
            if q == 0: R[b], I[b] = dr, di
            elif q == 1: R[b], I[b] = (dr + di) * wr[4], (di - dr) * wr[4]
            elif q == 2: R[b], I[b] = p1i - p2i, p2r - p1r
            else: R[b], I[b] = (dr - di) * wr[12], (dr + di) * wr[12]
    for i in range(0, 32, 4):
        for q in range(2):
            a, b = i + q, i + q + 2
            p1r, p1i, p2r, p2i = R[a], I[a], R[b], I[b]
            R[a], I[a] = p1r + p2r, p1i + p2i
            if q == 0: R[b], I[b] = p1r - p2r, p1i - p2i
            else: R[b], I[b] = p1i - p2i, p2r - p1r
    for i in range(0, 32, 2):
        p1r, p1i, p2r, p2i = R[i], I[i], R[i + 1], I[i + 1]
        R[i], I[i] = p1r + p2r, p1i + p2i
        R[i + 1], I[i + 1] = p1r - p2r, p1i - p2i
    outr, outi = [0.0] * 32, [0.0] * 32
    for i in list(range(16)) + list(range(17, 32)):
        ir = rev(i, 5)
        xr, xi = R[ir], I[ir]
        tmp = (xr + xi) * t[i + 96]
        outr[i] = xi * t[i + 160] + tmp
        outi[i] = xr * t[i + 128] + tmp
    outi[16] = (I[1] - R[1]) * t[16 + 96]
    outr[16] = (R[1] + I[1]) * t[16 + 96]
    return outr, outi

# ---------------------------------------------------------------- table layout
# Must match dct4_080_init() in sbr_dct.c.
P1_STRIDE = 18 * 4      # per pass-1 block: 4 x (c0, c1, c2), w[i], w[i+8], w[2i]
P2_BASE = 2 * 4 + 8 * P1_STRIDE   # after w4, w12 and pass 1
P2_STRIDE = 4 + 24 * 4  # per pass-2 block: out byte offset (long), 8 x (c3, c4, c5)

def build_table(wr, wi, t, ana=False):
    tab = [wr[4], wr[12]]
    for i in range(8):
        for k in range(4):
            e = i + 8 * k
            tab += [t[e], t[e + 32], t[e + 64]]
        tab += [wr[i], wi[i], wr[i + 8], wi[i + 8], wr[2 * i], wi[2 * i]]
    for g in range(4):
        tab.append(('long', rev(g, 2) * 4))
        for q in range(8):
            i = rev(8 * g + q, 5)
            f = (2 if i < 16 else -2) if ana else 1
            if i == 16: tab += [f * t[112], f * -2 * t[112], 0.0]
            else: tab += [f * t[i + 96], f * t[i + 128], f * t[i + 160]]
    return tab

# ---------------------------------------------------------------- DAG
class V:
    __slots__ = ('op', 'srcs', 'mem', 'uses', 'id', 'reg', 'cyc', 'prio', 'done')
    def __init__(s, op, srcs=(), mem=None):
        s.op, s.srcs, s.mem, s.uses = op, list(srcs), mem, []
        s.reg = None; s.cyc = None; s.done = False
        for x in s.srcs: x.uses.append(s)

class Body:
    def __init__(s): s.ops = []
    def n(s, op, *srcs, mem=None):
        v = V(op, srcs, mem); v.id = len(s.ops); s.ops.append(v); return v
    def ld(s, mem): return s.n('ld', mem=mem)
    def add(s, a, b): return s.n('add', a, b)
    def sub(s, a, b): return s.n('sub', a, b)          # a - b
    def mul(s, a, b): return s.n('mul', a, b)
    def mulm(s, a, mem): return s.n('mulm', a, mem=mem)  # a * mem (in place: a must die here)
    def st(s, a, mem): return s.n('st', a, mem=mem)

def twiddle_bf(b, ar, ai, br, bi, wr_, wi_):
    sr, si = b.add(ar, br), b.add(ai, bi)
    dr, di = b.sub(ar, br), b.sub(ai, bi)
    orr = b.sub(b.mul(dr, wr_), b.mul(di, wi_))
    oi = b.add(b.mul(dr, wi_), b.mul(di, wr_))
    return sr, si, orr, oi

def pass1_body(b, ldr, ldi, str_, sti, to=0):
    """One pass-1 block (block index i is in the pointers). ldr(k)/ldi(k): address of the
    real/imag input of element i+8k; str_(k)/sti(k): where its pass-1 result goes;
    to: table offset (from a2) of the block's coefficients."""
    xs = []
    for k in range(4):
        xr, xi = b.ld(ldr(k)), b.ld(ldi(k))
        tmp = b.mulm(b.add(xr, xi), '%d(a2)' % (to + 12 * k))
        R = b.add(b.mulm(xi, '%d(a2)' % (to + 12 * k + 8)), tmp)
        I = b.add(b.mulm(xr, '%d(a2)' % (to + 12 * k + 4)), tmp)
        xs.append([R, I])
    w1a = b.ld('%d(a2)' % (to + 48)), b.ld('%d(a2)' % (to + 52))
    w1b = b.ld('%d(a2)' % (to + 56)), b.ld('%d(a2)' % (to + 60))
    w2 = b.ld('%d(a2)' % (to + 64)), b.ld('%d(a2)' % (to + 68))
    x0r, x0i, x2r, x2i = twiddle_bf(b, *xs[0], *xs[2], *w1a)
    x1r, x1i, x3r, x3i = twiddle_bf(b, *xs[1], *xs[3], *w1b)
    y0r, y0i, y1r, y1i = twiddle_bf(b, x0r, x0i, x1r, x1i, *w2)
    y2r, y2i, y3r, y3i = twiddle_bf(b, x2r, x2i, x3r, x3i, *w2)
    for k, (r_, i_) in enumerate([(y0r, y0i), (y1r, y1i), (y2r, y2i), (y3r, y3i)]):
        b.st(r_, str_(k)); b.st(i_, sti(k))

def pass2_body(b, ldr, ldi, sink, w4, w12, to=0):
    """One pass-2 block of 8 points. ldr(q)/ldi(q): address of point q's input;
    sink(b, q, re, im): consumes post-modulated output q (out index rev3(q)*4 + rev2(g));
    to: table offset (from a2) of the block (its out offset long, then 8 x c3,c4,c5)."""
    R = [b.ld(ldr(q)) for q in range(8)]
    I = [b.ld(ldi(q)) for q in range(8)]
    # stage 3
    for q in range(4):
        a, c = q, q + 4
        p1r, p1i, p2r, p2i = R[a], I[a], R[c], I[c]
        R[a], I[a] = b.add(p1r, p2r), b.add(p1i, p2i)
        if q == 0: R[c], I[c] = b.sub(p1r, p2r), b.sub(p1i, p2i)
        elif q == 2: R[c], I[c] = b.sub(p1i, p2i), b.sub(p2r, p1r)
        else:
            dr, di = b.sub(p1r, p2r), b.sub(p1i, p2i)
            if q == 1: R[c], I[c] = b.mul(b.add(dr, di), w4), b.mul(b.sub(di, dr), w4)
            else: R[c], I[c] = b.mul(b.sub(dr, di), w12), b.mul(b.add(dr, di), w12)
    # stage 4
    for base in (0, 4):
        for q in range(2):
            a, c = base + q, base + q + 2
            p1r, p1i, p2r, p2i = R[a], I[a], R[c], I[c]
            R[a], I[a] = b.add(p1r, p2r), b.add(p1i, p2i)
            if q == 0: R[c], I[c] = b.sub(p1r, p2r), b.sub(p1i, p2i)
            else: R[c], I[c] = b.sub(p1i, p2i), b.sub(p2r, p1r)
    # stage 5
    for a in range(0, 8, 2):
        p1r, p1i, p2r, p2i = R[a], I[a], R[a + 1], I[a + 1]
        R[a], I[a] = b.add(p1r, p2r), b.add(p1i, p2i)
        R[a + 1], I[a + 1] = b.sub(p1r, p2r), b.sub(p1i, p2i)
    # post-modulation
    for q in range(8):
        xr, xi = R[q], I[q]
        c = to + 4 + 12 * q
        tmp = b.mulm(b.add(xr, xi), '%d(a2)' % c)
        orr = b.add(b.mulm(xi, '%d(a2)' % (c + 8)), tmp)
        oi = b.add(b.mulm(xr, '%d(a2)' % (c + 4)), tmp)
        sink(b, q, orr, oi)

def ref_synth_slot(pXr, pXi, wr, wi, t, ring):
    """C sbr_qmf_synthesis_64 up to the window: reorder, 2 x dct4, ring write (ring is
    a list of 2560 floats, written at 0..127 and 1280..1407)."""
    sc = 1.0 / 64
    ir1, ii1, ir2, ii2 = [0.0] * 32, [0.0] * 32, [0.0] * 32, [0.0] * 32
    for k in range(32):
        ir1[k] = sc * pXr[2 * k]; ii1[31 - k] = sc * pXr[2 * k + 1]
        ir2[k] = sc * pXi[63 - 2 * k]; ii2[31 - k] = sc * pXi[63 - (2 * k + 1)]
    or1, oi1 = ref_dct4(ir1, ii1, wr, wi, t)
    or2, oi2 = ref_dct4(ir2, ii2, wr, wi, t)
    for n in range(32):
        for base in (0, 1280):
            ring[base + 2 * n] = or2[n] - or1[n]
            ring[base + 127 - 2 * n] = or2[n] + or1[n]
            ring[base + 2 * n + 1] = oi2[31 - n] + oi1[31 - n]
            ring[base + 127 - (2 * n + 1)] = oi2[31 - n] - oi1[31 - n]

# ---------------------------------------------------------------- scheduler / allocator
LAT = 6          # fadd/fsub result latency (also the "long" latency for register pressure)
# 68080 FPU (measured on the V4, core 12895): fmul results come after 5
# cycles, fadd/fsub after 6, and only one FPU result is written back per cycle: an fmul
# issued the cycle after an fadd would finish with it and stalls 1 cycle. Loads don't
# use that slot. WB=False schedules with the old model (6 for everything, no conflicts).
WB = __import__('os').environ.get('GEN_WB', '1') != '0'   # GEN_WB=0: old model
def lat(v):
    if v.op == 'ld': return 1
    if not WB: return LAT
    return 5 if v.op in ('mul', 'mulm') else 6

def retime(sched):
    """Cycles of an emitted schedule (program order) under the write-back rule: each op
    issues after the previous one (stores 2 cycles), when its sources are ready, and
    one cycle later for every collision with an earlier result."""
    t = 0; done = {}; wb = set()
    for c, v in sched:
        s_ = t
        for x in v.srcs:
            if x in done: s_ = max(s_, done[x])
        if v.op not in ('ld', 'st'):
            L = 5 if v.op in ('mul', 'mulm') else 6
            while s_ + L in wb: s_ += 1
            wb.add(s_ + L); done[v] = s_ + L
        elif v.op == 'ld': done[v] = s_ + 1
        t = s_ + (2 if v.op == 'st' else 1)
    return max([t] + list(done.values()))
RESERVE = 3      # see schedule()
WAR = 0          # min cycles between last read of a register and an in-place write to it

def schedule(body, regs, fixed=(), spill=None, order=False, reserve=None):
    R_ = RESERVE if reserve is None else reserve
    """List scheduling with register allocation. fixed: values already in registers for
    the whole body (constants). Loads are emitted right before their first consumer
    (the 68080 forwards a load to the next instruction for free). Returns [(cycle, V)]."""
    ops = body.ops
    for v in ops:
        v.done = False; v.cyc = None
    for v in reversed(ops):
        cost = 2 if v.op == 'st' else lat(v)
        v.prio = cost + max([u.prio for u in v.uses], default=0)
    fixedregs = [f.reg for f in fixed]
    free = [r for r in regs if r not in fixedregs]
    lastuse = {r: -100 for r in regs}
    remaining = {v: len(v.uses) for v in ops}
    for f in fixed: f.done = True; f.cyc = -100
    out = []
    cyc = 0; idle = 0
    wbused = set()   # cycles in which an FPU result is written back
    pending = [v for v in ops if v.op not in ('ld', 'const')]
    def ready_at(v):
        t = 0
        for s in v.srcs:
            if s.op == 'ld' and not s.done: continue
            if not s.done: return None
            t = max(t, s.cyc + lat(s))
        return t
    def take():
        free.sort(key=lambda r: lastuse[r])
        return free.pop(0)
    while pending:
        best = None; regblocked = False
        for v in pending:
            t = ready_at(v)
            if t is None or t > cyc: continue
            newld = [s for s in v.srcs if s.op == 'ld' and not s.done]
            if v.op == 'mulm':
                if remaining[v.srcs[0]] != 1: continue
                need, donate = len(newld), 0
            elif v.op == 'st':
                need, donate = len(newld), 0
            else:
                need = len(newld) + 1
                donate = 1 if any(remaining[s] == 1 and s not in fixed for s in v.srcs) else 0
            if need > len(free) + donate: regblocked = True; continue
            if WB and v.op != 'st' and cyc + len(newld) + lat(v) in wbused: continue
            # register pressure: ops that load new data must leave RESERVE registers for
            # the ops that consume what is already live
            if newld and idle <= LAT and len(free) + donate - need < R_: continue
            freed = sum(1 for s in set(v.srcs) if remaining[s] == v.srcs.count(s) and s not in fixed)
            net = need - freed
            if order: key = (-v.id,)     # program order, later ops only fill stalls
            else: key = ((net <= 0) if len(free) < R_ * 2 else 0, v.prio, -v.id)
            if best is None or key > best[0]: best = (key, v)
        if best is None and spill and regblocked:
            # spill: store the live value needed last, reload it at each later use
            live = [x for x in ops if x.done and remaining.get(x, 0) > 0 and x not in fixed and x.op != 'st']
            if live:
                vic = min(live, key=lambda x: max(u.prio for u in x.uses if not u.done))
                slot = spill[1] + 4 * spill[2][0]; spill[2][0] += 1
                stv = V('st', [vic], '%d(%s)' % (slot, spill[0])); stv.id = len(ops); stv.prio = 0
                ops.append(stv); remaining[vic] += 1
                for u in [u for u in vic.uses if not u.done and u is not stv]:
                    ldv = V('ld', (), '%d(%s)' % (slot, spill[0])); ldv.id = len(ops); ldv.prio = u.prio + 1
                    ldv.uses.append(u); ops.append(ldv); remaining[ldv] = 1
                    u.srcs = [ldv if x is vic else x for x in u.srcs]
                    remaining[vic] -= 1
                vic.uses = [u for u in vic.uses if u.done or u is stv]
                stv.done = True; stv.cyc = cyc; out.append((cyc, stv)); cyc += 2
                remaining[vic] -= 1
                if remaining[vic] == 0: free.append(vic.reg); lastuse[vic.reg] = cyc
                idle = 0
                continue
        if best is None:
            cyc += 1; idle += 1
            if idle > 50:
                for c_, x in out[-30:]: sys.stderr.write('  %d %s %s %s\n' % (c_, x.op, x.id, x.reg))
                live = [x for x in ops if x.done and remaining[x] > 0 and x not in fixed]
                sys.stderr.write('live: %s\n' % [(x.id, x.op, x.reg, remaining[x], [u.id for u in x.uses if not u.done]) for x in live])
                sys.stderr.write('ready: %s\n' % [(x.id, x.op, [ (q.id, q.op, q.done) for q in x.srcs]) for x in pending if ready_at(x) is not None])
                raise SystemExit('scheduler deadlock: %d free regs, %d ops pending' % (len(free), len(pending)))
            continue
        idle = 0
        v = best[1]
        for s in v.srcs:
            if s.op == 'ld' and not s.done:
                s.reg = take(); s.done = True; s.cyc = cyc; out.append((cyc, s))
                lastuse[s.reg] = cyc; cyc += 1
        for s in v.srcs:
            remaining[s] -= 1
            if remaining[s] == 0 and s not in fixed and not (v.op == 'mulm' and s is v.srcs[0]):
                free.append(s.reg); lastuse[s.reg] = cyc
        if v.op == 'mulm': v.reg = v.srcs[0].reg
        elif v.op != 'st': v.reg = take()
        v.done = True; v.cyc = cyc
        out.append((cyc, v))
        if v.op != 'st':
            wbused.add(cyc + lat(v))
            lastuse[v.reg] = cyc
            if remaining[v] == 0: free.append(v.reg)
        cyc += 2 if v.op == 'st' else 1
        pending.remove(v)
    return out, cyc

# ---------------------------------------------------------------- emit
def ename(r): return r

def emit(sched):
    lines = []
    for c, v in sched:
        if v.op == 'ld': lines.append('fmove.s  %s,%s' % (v.mem, v.reg))
        elif v.op == 'st': lines.append('fmove.s  %s,%s' % (v.srcs[0].reg, v.mem))
        elif v.op == 'mulm': lines.append('fmul.s   %s,%s' % (v.mem, v.reg))
        else:
            a, b_ = v.srcs
            mn = {'add': 'fadd', 'sub': 'fsub', 'mul': 'fmul'}[v.op]
            # fsub x,y,z: z = y - x ; fadd/fmul symmetric
            if v.op == 'sub': lines.append('%s     %s,%s,%s' % (mn, b_.reg, a.reg, v.reg))
            else: lines.append('%s     %s,%s,%s' % (mn, a.reg, b_.reg, v.reg))
    return lines

# ---------------------------------------------------------------- simulator
class Sim:
    """Runs the generated file: the FPU subset the generator emits plus the integer glue."""
    def __init__(s, text):
        s.lines = []; s.labels = {}; s.scope = []; glob = ''
        for l in text.split('\n'):
            l = l.split(';')[0].rstrip()
            if not l.strip(): continue
            if not l[0].isspace():
                lab, _, rest = l.partition(':')
                lab = lab.strip()
                if not lab.startswith('.'): glob = lab
                s.labels[(glob if lab.startswith('.') else '') + lab] = len(s.lines)
                if not rest.strip(): continue
                l = ' ' + rest
            parts = l.split(None, 1)
            if parts[0] in ('machine', 'fpu', 'XDEF', 'section'): continue
            s.lines.append((parts[0], parts[1].replace(' ', '') if len(parts) > 1 else ''))
            s.scope.append(glob)
        s.mem = {}; s.r = {}
    def addr(s, e):
        m = re.match(r'^(-?\d*)\((a\d|sp)\)$', e)
        if m: return (int(m.group(1)) if m.group(1) else 0) + s.r[m.group(2)]
        m = re.match(r'^\((a\d|sp),(d\d)\.l(\*\d)?\)$', e)
        if m: return s.r[m.group(1)] + s.r[m.group(2)] * (int(m.group(3)[1:]) if m.group(3) else 1)
        raise ValueError(e)
    def regs(s, lst):
        out = []
        for part in lst.split('/'):
            m = re.match(r'([ad])(\d)-([ad])(\d)$', part)
            if m: out += ['%s%d' % (m.group(1), i) for i in range(int(m.group(2)), int(m.group(4)) + 1)]
            else: out.append(part)
        return out
    def val(s, e):
        if e.startswith('#'): return int(e[1:])
        m = re.match(r'^\((a\d)\)\+$', e)
        if m: v = s.mem[s.r[m.group(1)]]; s.r[m.group(1)] += 4; return v
        if e in s.r: return s.r[e]
        return s.mem[s.addr(e)]
    def put(s, e, v):
        m = re.match(r'^\((a\d)\)\+$', e)
        if m: s.mem[s.r[m.group(1)]] = v; s.r[m.group(1)] += 4; return
        if re.match(r'^(a\d|d\d|sp)$', e): s.r[e] = v
        else: s.mem[s.addr(e)] = v
    def call(s, entry, args, sp=0x100000):
        for a_ in args[::-1]:
            sp -= 4; s.mem[sp] = a_
        sp -= 4; s.mem[sp] = 'ret'
        s.r['sp'] = sp
        pc = s.labels[entry]
        while True:
            op, a = s.lines[pc]; g = s.scope[pc]; pc += 1
            L = lambda n: s.labels[g + n if n.startswith('.') else n]
            x = re.split(r',(?![^(]*\))', a)
            if op == 'rts':
                assert s.mem[s.r['sp']] == 'ret' and s.r['sp'] == sp; return
            elif op == 'movem.l':
                if x[1] == '-(sp)':
                    for r in s.regs(x[0])[::-1]: s.r['sp'] -= 4; s.mem[s.r['sp']] = s.r.get(r, 0)
                elif x[0] == '(sp)+':
                    for r in s.regs(x[1]): s.r[r] = s.mem[s.r['sp']]; s.r['sp'] += 4
                else:
                    ad = s.addr(x[0])
                    for i, r in enumerate(s.regs(x[1])): s.r[r] = s.mem[ad + 4 * i]
            elif op == 'fmovem.x':
                if x[1] == '-(sp)': s.r['sp'] -= 12 * 6
                else: s.r['sp'] += 12 * 6
            elif op == 'move.l': s.put(x[1], s.val(x[0]))
            elif op == 'exg': s.r[x[0]], s.r[x[1]] = s.r[x[1]], s.r[x[0]]
            elif op == 'lea': s.r[x[1]] = s.addr(x[0])
            elif op == 'add.l': s.r[x[1]] += s.val(x[0])
            elif op == 'sub.l': s.r[x[1]] -= s.val(x[0]); s.cc = s.r[x[1]]
            elif op == 'lsl.l': s.r[x[1]] <<= int(x[0][1:])
            elif op == 'ble.b':
                if s.cc <= 0: pc = L(x[0])
            elif op == 'clr.l': s.put(x[0], 0.0)
            elif op == 'subq.l': s.r[x[1]] -= int(x[0][1:])
            elif op == 'addq.l': s.r[x[1]] += int(x[0][1:])
            elif op == 'moveq':
                m = re.match(r'#(\d+)-1$', x[0])
                s.r[x[1]] = int(m.group(1)) - 1 if m else int(x[0][1:])
            elif op == 'tst.w': s.z = (s.r[x[0]] & 0xffff) == 0
            elif op == 'beq.w':
                if s.z: pc = L(x[0])
            elif op == 'dbf':
                s.r[x[0]] = (s.r[x[0]] & ~0xffff) | ((s.r[x[0]] - 1) & 0xffff)
                if s.r[x[0]] & 0xffff != 0xffff: pc = L(x[1])
            elif op == 'fmove.s':
                if x[0] in FPN: s.mem[s.addr(x[1])] = f32(s.r[x[0]])
                else: s.r[x[1]] = s.mem[s.addr(x[0])]
            elif op == 'fmul.s': s.r[x[1]] *= s.mem[s.addr(x[0])]
            elif op == 'fadd': s.r[x[2]] = s.r[x[0]] + s.r[x[1]]
            elif op == 'fmul': s.r[x[2]] = s.r[x[0]] * s.r[x[1]]
            elif op == 'fsub': s.r[x[2]] = s.r[x[1]] - s.r[x[0]]
            else: raise ValueError((op, a))

# ---------------------------------------------------------------- code generation
REGS = ['fp%d' % i for i in range(8)] + ['e%d' % i for i in range(8, 24)]
FPN = set(REGS)
I15 = ' ' * 15

def body_lines(build, fixed_consts=False, spill=None, order=False, reserve=None):
    b = Body()
    consts = ()
    if fixed_consts:
        w4 = b.n('const'); w12 = b.n('const'); w4.reg, w12.reg = 'fp0', 'fp1'; consts = (w4, w12)
    build(b, *consts)
    regs = [r for r in REGS if r not in ('fp0', 'fp1')] + ['fp0', 'fp1'] if fixed_consts else REGS
    sp = (spill[0], spill[1], [0]) if spill else None
    sch, cyc = schedule(b, regs, fixed=consts, spill=sp, order=order, reserve=reserve)
    if sp:
        sys.stderr.write('  %d spill slots\n' % sp[2][0])
        assert spill[1] + 4 * sp[2][0] <= S32_SCRATCH, 'spill area too small'
    return [I15 + l for l in emit(sch)], retime(sch)   # cycles under the write-back rule

def gen_synthesis(A, report, name='qmf_dct2x_080'):
    """qmf_dct2x_080(pX, ring, tab): sbr_qmf_synthesis_64's reorder, both dct4_kernel calls
    and the double ring buffer write, for one QMF slot."""
    # pass 1, DCT 1: xr = Re pX[2e] (a0 ascending), xi = Re pX[63-2e] (a1 descending)
    l1a, c1a = body_lines(lambda b: pass1_body(b, lambda k: '%d(a0)' % (128 * k), lambda k: '%d(a1)' % (-128 * k),
                                               lambda k: '%d(a6)' % (32 * k), lambda k: '%d(a6)' % (128 + 32 * k)))
    # pass 1, DCT 2: xr = Im pX[63-2e], xi = Im pX[2e]
    l1b, c1b = body_lines(lambda b: pass1_body(b, lambda k: '%d(a1)' % (4 - 128 * k), lambda k: '%d(a0)' % (4 + 128 * k),
                                               lambda k: '%d(a6)' % (256 + 32 * k), lambda k: '%d(a6)' % (384 + 32 * k)))
    def p2a(b, w4, w12):
        def sink(b, q, orr, oi):
            o = rev(q, 3) * 16
            b.st(orr, '%d(a5)' % (512 + o)); b.st(oi, '%d(a5)' % (640 + o))
        pass2_body(b, lambda q: '%d(a0)' % (4 * q), lambda q: '%d(a0)' % (128 + 4 * q), sink, w4, w12)
    l2a, c2a = body_lines(p2a, True)
    def p2b(b, w4, w12):
        def sink(b, q, r2, i2):
            r3 = rev(q, 3)
            r1 = b.ld('%d(a5)' % (512 + 16 * r3)); i1 = b.ld('%d(a5)' % (640 + 16 * r3))
            for v, (reg, off) in ((b.sub(r2, r1), ('a4', 32 * r3)), (b.add(r2, r1), ('a1', 508 - 32 * r3)),
                                  (b.add(i2, i1), ('a1', 252 - 32 * r3)), (b.sub(i2, i1), ('a4', 256 + 32 * r3))):
                b.st(v, '%d(%s)' % (off, reg))
        pass2_body(b, lambda q: '%d(a0)' % (256 + 4 * q), lambda q: '%d(a0)' % (384 + 4 * q), sink, w4, w12)
    l2b, c2b = body_lines(p2b, True)
    VO = (0, 192, 256, 448, 512, 704, 768, 960, 1024, 1216)
    def win(b):   # out[k] = sum v[k + VO[j]] * c[k + 64 j]; a0 = ring + 32 m, a2 = c + 32 m, a4 = out
        for q in range(8):
            prods = [b.mulm(b.ld('%d(a0)' % (4 * q + 4 * VO[j])), '%d(a2)' % (4 * q + 256 * j)) for j in range(10)]
            s_ = b.add(b.add(b.add(prods[0], prods[1]), b.add(prods[2], prods[3])),
                       b.add(b.add(prods[4], prods[5]), b.add(prods[6], prods[7])))
            b.st(b.add(s_, b.add(prods[8], prods[9])), '%d(a4)' % (4 * q))
    lw, cw = body_lines(win)
    report(name, [(l1a, c1a, 8), (l1b, c1b, 8), (l2a, c2a, 4), (l2b, c2b, 4), (lw, cw, 8)])
    A("""
; void qmf_dct2x_080(const qmf_t *pX, real_t *ring, const float *tab, float *scratch,
;                    real_t *out)
; One slot of sbr_qmf_synthesis_64: in_real1..in_imag2 from pX (the 1/64 scale is folded
; into tab), dct4_kernel twice, the double ring buffer write (ring[0..127] and
; ring[1280..1407]) and the window: out[0..63]. tab from dct4_080_init(tab, 1/64, 0),
; the window (qmf_c) right before it; scratch: 768 bytes. sbr_qmf.c keeps ring, window,
; tab and scratch in one allocation (32 KB direct-mapped D-cache: contiguous, they can't
; evict each other).
_%s:
               movem.l  d2-d5/a2-a6,-(sp)
               movem.l  40(sp),d2-d4/a3        ; pX, ring, tab, scratch
               move.l   56(sp),d5              ; out
               exg      d2,d3                  ; d2 = ring, d3 = pX
               fmovem.x fp2-fp7,-(sp)
               moveq    #2-1,d1
.p1n:          move.l   d3,a0                  ; pX
               lea      504(a0),a1             ; pX + 63 complex
               move.l   a3,a6
               move.l   d4,a2
               addq.l   #8,a2                  ; pass 1 coefficients
               moveq    #8-1,d0
               tst.w    d1
               beq.w    .p1b
.p1a:""" % name)
    for l in l1a: A(l)
    A("""               lea      16(a0),a0
               lea      -16(a1),a1
               addq.l   #4,a6
               lea      %d(a2),a2
               dbf      d0,.p1a
               dbf      d1,.p1n
.p1b:""" % P1_STRIDE)
    for l in l1b: A(l)
    A("""               lea      16(a0),a0
               lea      -16(a1),a1
               addq.l   #4,a6
               lea      %d(a2),a2
               dbf      d0,.p1b
               move.l   d4,a2
               fmove.s  (a2),fp0              ; w4 = sqrt(2)/2
               fmove.s  4(a2),fp1             ; w12 = -sqrt(2)/2
               lea      %d(a2),a2             ; pass 2 coefficients
               move.l   a3,a0
               moveq    #4-1,d0
.p2a:          move.l   (a2),d1                ; out offset of this block (bytes)
               lea      (a3,d1.l),a5""" % (P1_STRIDE, P2_BASE))
    for l in l2a: A(l)
    A("""               lea      32(a0),a0
               lea      %d(a2),a2
               dbf      d0,.p2a
               lea      -%d(a2),a2
               move.l   a3,a0
               moveq    #4-1,d0
.p2b:          move.l   (a2),d1
               lea      (a3,d1.l),a5           ; out_real1/out_imag1 of this block
               add.l    d1,d1
               move.l   d2,a4
               add.l    d1,a4                  ; ring + 2 * offset (ascending terms)
               move.l   d2,a1
               sub.l    d1,a1                  ; ring - 2 * offset (descending terms)""" % (P2_STRIDE, 4 * P2_STRIDE))
    for l in l2b: A(l)
    A("""               lea      32(a0),a0
               lea      %d(a2),a2
               dbf      d0,.p2b
               move.l   d2,a0                  ; second ring copy, written in one sequential
               lea      5120(a0),a1            ; run (interleaved with the first copy each
               moveq    #16-1,d0               ; store cost ~13 cycles)
.cp:           move.l   (a0)+,(a1)+
               move.l   (a0)+,(a1)+
               move.l   (a0)+,(a1)+
               move.l   (a0)+,(a1)+
               move.l   (a0)+,(a1)+
               move.l   (a0)+,(a1)+
               move.l   (a0)+,(a1)+
               move.l   (a0)+,(a1)+
               dbf      d0,.cp
               move.l   d2,a0                  ; window
               move.l   d4,a2
               lea      -2560(a2),a2           ; qmf_c copy, before tab
               move.l   d5,a4                  ; out
               moveq    #8-1,d0
.w:""" % P2_STRIDE)
    for l in lw: A(l)
    A("""               lea      32(a0),a0
               lea      32(a2),a2
               lea      32(a4),a4
               dbf      d0,.w
               fmovem.x (sp)+,fp2-fp7
               movem.l  (sp)+,d2-d5/a2-a6
               rts""")

ANA_WIN = P2_BASE + 4 * P2_STRIDE   # analysis table: dct4 part, then 8 x 40 window coefficients
ANA_TABSIZE = ANA_WIN // 4 + 8 * 40
ASCR = 256 + 4 + 256              # analysis scratch: u[0..64], then in_real/in_imag

def ana_window_table(qmf_c):
    """window coefficients in read order: block m, output n = 8m+q, tap j: c[2n+128j],
    negated for n >= 33 (in_real[e] = -u[64-e])"""
    out = []
    for m in range(8):
        for q in range(8):
            n = 8 * m + q
            for j in range(5):
                out.append(qmf_c[2 * n + 128 * j] * (-1 if n >= 33 else 1))
    return out

def ref_ana_slot(x, qmf_c, wr, wi, t, kx):
    """C sbr_qmf_analysis_32 from the window on (x = qmfa->x + x_index after the input copy)"""
    u = [sum(x[n + 64 * j] * qmf_c[2 * n + 128 * j] for j in range(5)) for n in range(64)]
    ir, ii = [0.0] * 32, [0.0] * 32
    ii[31] = u[1]; ir[0] = u[0]
    for n in range(1, 31):
        ii[31 - n] = u[n + 1]; ir[n] = -u[64 - n]
    ii[0] = u[32]; ir[31] = -u[33]
    orr, oi = ref_dct4(ir, ii, wr, wi, t)
    X = [None] * 128   # re, im of 64 complex; analysis writes 0..31
    for n in range(16):
        if 2 * n + 1 < kx:
            X[4 * n], X[4 * n + 1] = 2 * orr[n], 2 * oi[n]
            X[4 * n + 2], X[4 * n + 3] = -2 * oi[31 - n], -2 * orr[31 - n]
        else:
            if 2 * n < kx: X[4 * n], X[4 * n + 1] = 2 * orr[n], 2 * oi[n]
            else: X[4 * n], X[4 * n + 1] = 0.0, 0.0
            X[4 * n + 2], X[4 * n + 3] = 0.0, 0.0
    return X

def gen_analysis_slot(A, report):
    """qmf_ana_slot_080(x, Xrow, tab, kx): sbr_qmf_analysis_32 for one slot from the window on."""
    def win(b):
        for q in range(8):
            prods = [b.mulm(b.ld('%d(a0)' % (4 * q + 256 * j)), '%d(a2)' % (4 * (5 * q + j))) for j in range(5)]
            s_ = b.add(b.add(prods[0], prods[1]), b.add(prods[2], prods[3]))
            b.st(b.add(s_, prods[4]), '%d(a6)' % (4 * q))
    lw, cw = body_lines(win)
    # pass 1: in_real[e] = u'[64-e], in_imag[e] = u'[32-e] (u' = signed u, u'[64] = u[0]); a1 = u' + 256 - 4i
    l1, c1 = body_lines(lambda b: pass1_body(b, lambda k: '%d(a1)' % (-32 * k), lambda k: '%d(a1)' % (-128 - 32 * k),
                                              lambda k: '%d(a6)' % (32 * k), lambda k: '%d(a6)' % (128 + 32 * k)))
    def p2(b, w4, w12):
        def sink(b, q, orr, oi):
            r3 = rev(q, 3)
            if r3 < 4:   # m = 4 r3 + r2g < 16: X[2m] = (or, oi), at a4 = X + 16 r2g
                b.st(orr, '%d(a4)' % (64 * r3)); b.st(oi, '%d(a4)' % (64 * r3 + 4))
            else:        # X[63-2m] = (-oi, -or) (sign in the table), at a5 = X - 16 r2g
                b.st(oi, '%d(a5)' % (504 - 64 * r3)); b.st(orr, '%d(a5)' % (508 - 64 * r3))
        pass2_body(b, lambda q: '%d(a0)' % (4 * q), lambda q: '%d(a0)' % (128 + 4 * q), sink, w4, w12)
    l2, c2 = body_lines(p2, True)
    report('qmf_ana_slot_080', [(lw, cw, 8), (l1, c1, 8), (l2, c2, 4)])
    A("""
; void qmf_ana_slot_080(const real_t *x, qmf_t *Xrow, const float *tab, int kx, float *scratch)
; One slot of sbr_qmf_analysis_32 after the input copy: window into u, the reorder,
; dct4_kernel and X[l+offset][0..31] (2x, the signs and the reorder are folded into tab,
; from dct4_080_init(tab, 1, 1) + the window table qmf_ana_080_init() appends).
; Entries kx..31 are cleared, as in the C. scratch: %d bytes.
_qmf_ana_slot_080:
               movem.l  d2-d4/a2-a6,-(sp)
               movem.l  36(sp),a0/a4/a5         ; x, Xrow, tab
               move.l   48(sp),d4              ; kx
               move.l   52(sp),a3              ; scratch: u'[0..64], in_real, in_imag
               move.l   a4,d2                  ; Xrow
               move.l   a5,d3                  ; tab
               fmovem.x fp2-fp7,-(sp)
               lea      %d(a5),a2              ; window coefficients
               move.l   a3,a6
               moveq    #8-1,d0
.w:""" % (ASCR, ANA_WIN))
    for l in lw: A(l)
    A("""               lea      32(a0),a0
               lea      160(a2),a2
               lea      32(a6),a6
               dbf      d0,.w
               move.l   (a3),256(a3)           ; u'[64] = u[0] (in_real[0])
               lea      256(a3),a1             ; u' + 64 - i
               lea      260(a3),a6             ; in_real, in_imag
               move.l   d3,a2
               addq.l   #8,a2                  ; pass 1 coefficients
               moveq    #8-1,d0
.p1:""")
    for l in l1: A(l)
    A("""               subq.l   #4,a1
               addq.l   #4,a6
               lea      %d(a2),a2
               dbf      d0,.p1
               move.l   d3,a2
               fmove.s  (a2),fp0              ; w4 = sqrt(2)/2
               fmove.s  4(a2),fp1             ; w12 = -sqrt(2)/2
               lea      %d(a2),a2             ; pass 2 coefficients
               lea      260(a3),a0
               moveq    #4-1,d0
.p2:           move.l   (a2),d1                ; rev2(g) * 4
               lsl.l    #2,d1
               move.l   d2,a4
               add.l    d1,a4                  ; X + 16 rev2(g)
               move.l   d2,a5
               sub.l    d1,a5                  ; X - 16 rev2(g)""" % (P1_STRIDE, P2_BASE))
    for l in l2: A(l)
    A("""               lea      32(a0),a0
               lea      %d(a2),a2
               dbf      d0,.p2
               move.l   d2,a0                  ; clear X[kx..31]
               moveq    #32,d0
               sub.l    d4,d0
               ble.b    .nc
               lea      (a0,d4.l*8),a0
               subq.l   #1,d0
.c:            clr.l    (a0)+
               clr.l    (a0)+
               dbf      d0,.c
.nc:           fmovem.x (sp)+,fp2-fp7
               movem.l  (sp)+,d2-d4/a2-a6
               rts""" % P2_STRIDE)

# ---------------------------------------------------------------- 32-band synthesis
def parse_straight(src, name):
    """FAAD2's generated straight-line DCT4_32 / DST4_32 (float build) as a list of
    (lhs, op, a, b) with op in + - * (b of * is a float constant)"""
    m = re.search(r'\nvoid %s\(real_t \*y, real_t \*x\)\n\{(.*?)\n\}' % name, src, re.S)
    body = m.group(1)
    stmts = []
    for lhs, rhs in re.findall(r'^\s*([fy]\d*(?:\[\d+\])?)\s*=\s*(.*?);', body, re.M):
        rhs = rhs.strip()
        mm = re.match(r'MUL_[FCR]\((?:COEF|FRAC|REAL)_CONST\(([-0-9.eE]+)\),\s*(\w+(?:\[\d+\])?)\)$', rhs)
        if mm: stmts.append((lhs, '*', mm.group(2), float(mm.group(1)))); continue
        mm = re.match(r'(\w+(?:\[\d+\])?)\s*([-+])\s*(\w+(?:\[\d+\])?)$', rhs)
        if mm: stmts.append((lhs, mm.group(2), mm.group(1), mm.group(3))); continue
        raise ValueError((name, lhs, rhs))
    return stmts

def eval_straight(stmts, x):
    env = {}; y = [None] * 32
    def get(n):
        if n.startswith('x['): return x[int(n[2:-1])]
        return env[n]
    for lhs, op, a, b in stmts:
        if op == '*': v = b * get(a)
        elif op == '+': v = get(a) + get(b)
        else: v = get(a) - get(b)
        if lhs.startswith('y['): y[int(lhs[2:-1])] = v
        else: env[lhs] = v
    return y

def build_straight(b, stmts, xaddr, consts, cbase, sink):
    """Adds the transform to Body b. xaddr(i): address of x[i] (every read is a new load);
    constants are appended to consts (table at cbase(a2)); sink(b, i, value) for y[i]."""
    uses = {}
    for lhs, op, a, b_ in stmts:
        for n in (a, b_) if op != '*' else (a,):
            uses[n] = uses.get(n, 0) + 1
    env = {}
    def get(n):
        if n.startswith('x['): return b.ld(xaddr(int(n[2:-1])))
        return env[n]
    for lhs, op, a, b_ in stmts:
        if op == '*':
            consts.append(b_)
            mem = '%d(a2)' % (cbase + 4 * (len(consts) - 1))
            src = get(a)
            if a.startswith('x[') or uses[a] == 1: v = b.mulm(src, mem)
            else: v = b.mul(src, b.ld(mem))
        elif op == '+': v = b.add(get(a), get(b_))
        else: v = b.sub(get(a), get(b_))
        if lhs.startswith('y['): sink(b, int(lhs[2:-1]), v)
        else: env[lhs] = v

S32_SCRATCH = 1024   # qmf_synth32_slot_080 scratch: x1, x2, y1 (384 bytes), then spill slots
S32_WIN_OFF = (0, 96, 128, 224, 256, 352, 384, 480, 512, 608)

def s32_layout(src):
    dct = parse_straight(src, 'DCT4_32'); dst = parse_straight(src, 'DST4_32')
    return dct, dst

def ref_synth32_slot(pXr, pXi, tw, dct, dst, qmf_c, ring):
    """C sbr_qmf_synthesis_32 for one slot with v_index 0: ring = 1280 floats (old
    contents in 64..1279); returns the 32 output samples"""
    x1 = [(pXr[k] * tw[k][0] - pXi[k] * tw[k][1]) / 64 for k in range(32)]
    x2 = [(pXi[k] * tw[k][0] + pXr[k] * tw[k][1]) / 64 for k in range(32)]
    y1 = eval_straight(dct, x1); y2 = eval_straight(dst, x2)
    for n in range(32):
        ring[n] = ring[640 + n] = -y1[n] + y2[n]
        ring[63 - n] = ring[640 + 63 - n] = y1[n] + y2[n]
    return [sum(ring[k + S32_WIN_OFF[j]] * qmf_c[2 * k + 64 * j] for j in range(10)) for k in range(32)]

def gen_synth32(A, report, src):
    """qmf_synth32_slot_080(pX, ring, ws, out): one slot of sbr_qmf_synthesis_32.
    ws (floats): [0..63] pre-twiddle (re, im per band, x 1/64), then the DCT4_32 and
    DST4_32 constants, then the window (32 x 10, read order), then 96 floats scratch."""
    dct, dst = s32_layout(src)
    consts = []
    # pre-twiddle -> scratch x1 (a3+0), x2 (a3+128); a0 = pX, a2 = ws
    def pre(b):   # 8 bands per loop pass: a0 = pX, a5 = pre-twiddle, a6 = scratch x1
        for k in range(8):
            re_, im_ = '%d(a0)' % (8 * k), '%d(a0)' % (8 * k + 4)
            tr, ti = '%d(a5)' % (8 * k), '%d(a5)' % (8 * k + 4)
            x1 = b.sub(b.mulm(b.ld(re_), tr), b.mulm(b.ld(im_), ti))
            x2 = b.add(b.mulm(b.ld(im_), tr), b.mulm(b.ld(re_), ti))
            b.st(x1, '%d(a6)' % (4 * k)); b.st(x2, '%d(a6)' % (128 + 4 * k))
    lp, cp = body_lines(pre)
    # DCT4_32: x1 -> y1 (a3+256)
    def bd(b):
        build_straight(b, dct, lambda i: '%d(a3)' % (4 * i), consts, 256,
                       lambda b, i, v: b.st(v, '%d(a3)' % (256 + 4 * i)))
    ld_, cd = body_lines(bd, spill=('a3', 384), reserve=0)
    ndct = len(consts)
    # DST4_32: x2 -> y2, combined with y1 into the ring (a1)
    def bs(b):
        def sink(b, n, y2):
            y1 = b.ld('%d(a3)' % (256 + 4 * n))
            b.st(b.sub(y2, y1), '%d(a1)' % (4 * n))
            y1b = b.ld('%d(a3)' % (256 + 4 * n))
            b.st(b.add(y1b, y2), '%d(a1)' % (4 * (63 - n)))
        build_straight(b, dst, lambda i: '%d(a3)' % (128 + 4 * i), consts, 256, sink)
    ls, cs = body_lines(bs, spill=('a3', 384), reserve=0)
    WIN = 256 + 4 * len(consts)
    # window: 4 blocks of 8 outputs; a0 = ring + 32 m, a2 = window coefficients, a4 = out
    def win(b):
        for q in range(8):
            prods = [b.mulm(b.ld('%d(a0)' % (4 * q + 4 * S32_WIN_OFF[j])), '%d(a2)' % (4 * (10 * q + j))) for j in range(10)]
            s_ = b.add(b.add(b.add(prods[0], prods[1]), b.add(prods[2], prods[3])),
                       b.add(b.add(prods[4], prods[5]), b.add(prods[6], prods[7])))
            b.st(b.add(s_, b.add(prods[8], prods[9])), '%d(a4)' % (4 * q))
    lw, cw = body_lines(win)
    report('qmf_synth32_slot_080', [(lp, cp, 4), (ld_, cd, 1), (ls, cs, 1), (lw, cw, 4)])
    SCR32 = WIN + 4 * 320
    A("""
; void qmf_synth32_slot_080(const qmf_t *pX, real_t *ring, const float *ws, real_t *out)
; One slot of sbr_qmf_synthesis_32 (downsampled SBR): pre-twiddle (x 1/64), DCT4_32 and
; DST4_32 (FAAD2's straight-line code, scheduled), the double ring buffer write and the
; window: out[0..31]. ring = v + v_index. ws: qmf_s32_080_init() in sbr_qmf.c, with
; %d bytes of scratch at the end; it sits next to v (32 KB direct-mapped D-cache).
_qmf_synth32_slot_080:
               movem.l  d2/a2-a6,-(sp)
               movem.l  28(sp),a0-a2/a4        ; pX, ring, ws, out
               fmovem.x fp2-fp7,-(sp)
               move.l   a1,d2                  ; ring
               lea      %d(a2),a3              ; scratch
               move.l   a2,a5                  ; pre-twiddle
               move.l   a3,a6
               moveq    #4-1,d0
.pre:""" % (S32_SCRATCH, SCR32))
    for l in lp: A(l)
    A("""               lea      64(a0),a0
               lea      64(a5),a5
               lea      32(a6),a6
               dbf      d0,.pre""")
    for l in ld_: A(l)
    for l in ls: A(l)
    A("""               move.l   d2,a0                  ; second ring copy (sequential)
               lea      2560(a0),a1
               moveq    #8-1,d0
.cp:           move.l   (a0)+,(a1)+
               move.l   (a0)+,(a1)+
               move.l   (a0)+,(a1)+
               move.l   (a0)+,(a1)+
               move.l   (a0)+,(a1)+
               move.l   (a0)+,(a1)+
               move.l   (a0)+,(a1)+
               move.l   (a0)+,(a1)+
               dbf      d0,.cp
               move.l   d2,a0
               lea      %d(a2),a2             ; window coefficients
               moveq    #4-1,d0
.w:""" % WIN)
    for l in lw: A(l)
    A("""               lea      32(a0),a0
               lea      320(a2),a2
               lea      32(a4),a4
               dbf      d0,.w
               fmovem.x (sp)+,fp2-fp7
               movem.l  (sp)+,d2/a2-a6
               rts""")
    return consts, WIN, SCR32

# ---------------------------------------------------------------- main
def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--check', action='store_true')
    ap.add_argument('-o', default=None)
    ap.add_argument('--src', default=__file__.rsplit('/', 1)[0] + '/sbr_dct.c')
    o = ap.parse_args()
    asm = []
    A = asm.append
    A("""; sbr_dct-080.s - 68080 versions of FAAD2's dct4_kernel (float build, SBR QMF banks)
; Part of ApolloRadio's build of FAAD2; GPL 2 or later, like FAAD2 (see COPYING).
; GENERATED by gen_dct4_080.py: edit the generator, not this file.
;
; dct4_kernel = pre-modulation, 32-point FFT (decimation in frequency), post-modulation
; with bit-reverse reordering, here in two passes: pass 1 = pre-modulation + FFT stages
; 1-2 as 8 radix-4 blocks, pass 2 = stages 3-5 + post-modulation on 4 blocks of 8 points
; in registers. Coefficient tables come from dct4_080_init() in sbr_dct.c. The loop
; bodies are list-scheduled by the generator (one FPU op per cycle, 6-cycle latency).
; Uses fp0-fp7 and e8-e23: the calling task needs SR bit 11 on AmigaOS (player.c sets
; it) so the OS keeps the E registers across task switches.

               machine  68080
               fpu      1
               XDEF     _qmf_dct2x_080,_qmf_ana_slot_080,_qmf_synth32_slot_080,_qmf_s32_080_consts
               section  .text,code""")
    def report(name, parts):
        for i, (l, c, n) in enumerate(parts):
            sys.stderr.write('%s body %d: %d instructions, %d cycles x %d = %d\n' % (name, i + 1, len(l), c, n, c * n))
    gen_synthesis(A, report)
    gen_analysis_slot(A, report)
    s32consts, s32win, s32scr = gen_synth32(A, report, open(o.src.replace('sbr_dct.c', 'sbr_dct32_gen.txt')).read())
    A('')
    A('; DCT4_32 / DST4_32 constants in the order qmf_synth32_slot_080 reads them (ws + 256 bytes);')
    A('; qmf_s32_080_init() copies them into the workspace')
    A('               section  .data,data')
    A('               XDEF     _qmf_s32_080_nconsts')
    A('_qmf_s32_080_nconsts:')
    A('               dc.l     %d' % len(s32consts))
    A('_qmf_s32_080_consts:')
    import struct
    for i in range(0, len(s32consts), 4):
        A('               dc.l     ' + ','.join('$%08x' % struct.unpack('>I', struct.pack('>f', c))[0] for c in s32consts[i:i + 4]))
    text = '\n'.join(asm) + '\n'
    if o.o: open(o.o, 'w').write(text)
    else: sys.stdout.write(text)
    if not o.check: return

    wr, wi, t = faad_tables(o.src)
    def load_tab(sim, base, scale):
        for n, x in enumerate(build_table(wr, wi, t)):
            if isinstance(x, tuple): sim.mem[base + 4 * n] = x[1]
            else:
                if 2 <= n < 2 + 8 * 18 and (n - 2) % 18 < 12: x *= scale
                sim.mem[base + 4 * n] = f32(x)
    sim = Sim(text)
    qmf_c = [float(v) for v in re.findall(r'FRAC_CONST\(\s*([-0-9.eE+]+)', re.search(r'qmf_c\[640\] = \{(.*?)\};', open(o.src.replace('sbr_dct.c', 'sbr_qmf_c.h')).read(), re.S).group(1))]
    assert len(qmf_c) == 640, len(qmf_c)
    worst = 0.0
    for trial in range(100):
        pXr = [f32(random.uniform(-3e5, 3e5)) for _ in range(64)]
        pXi = [f32(random.uniform(-3e5, 3e5)) for _ in range(64)]
        ring = [f32(random.uniform(-3e3, 3e3)) for _ in range(2560)]
        sim.mem = {}
        for i in range(2560): sim.mem[0x10000 + 4 * i] = ring[i]
        ref_synth_slot(pXr, pXi, wr, wi, t, ring)
        VO = (0, 192, 256, 448, 512, 704, 768, 960, 1024, 1216)
        outr = [sum(ring[k + VO[j]] * qmf_c[k + 64 * j] for j in range(10)) for k in range(64)]
        load_tab(sim, 0x5000 + 2560, 1.0 / 64)
        for n in range(640): sim.mem[0x5000 + 4 * n] = f32(qmf_c[n])
        for i in range(64): sim.mem[0x1000 + 8 * i] = pXr[i]; sim.mem[0x1004 + 8 * i] = pXi[i]
        sim.call('_qmf_dct2x_080', [0x1000, 0x10000, 0x5000 + 2560, 0x20000, 0x9000])
        big = max(abs(x) for x in ring)
        for i in range(2560): worst = max(worst, abs(sim.mem[0x10000 + 4 * i] - ring[i]) / big)
        big = max(abs(x) for x in outr)
        for i in range(64): worst = max(worst, abs(sim.mem[0x9000 + 4 * i] - outr[i]) / big)
    sys.stderr.write('check qmf_dct2x_080: 100 random slots, worst error %.3g of the largest output\n' % worst)
    worst = 0.0
    for trial in range(100):
        kx = random.choice([0, 1, 2, 7, 16, 17, 31, 32, random.randint(0, 32)])
        x = [f32(random.uniform(-3e4, 3e4)) for _ in range(320)]
        X = ref_ana_slot(x, qmf_c, wr, wi, t, kx)
        sim.mem = {}
        for n, v in enumerate(build_table(wr, wi, t, ana=True)):
            sim.mem[0x5000 + 4 * n] = v[1] if isinstance(v, tuple) else f32(v)
        for n, v in enumerate(ana_window_table(qmf_c)): sim.mem[0x5000 + ANA_WIN + 4 * n] = f32(v)
        for i in range(320): sim.mem[0x1000 + 4 * i] = x[i]
        sim.call('_qmf_ana_slot_080', [0x1000, 0x8000, 0x5000, kx, 0x20000])
        big = max([abs(v) for v in X if v is not None] + [1.0])
        for i in range(128):
            got = sim.mem.get(0x8000 + 4 * i)
            if (got is None) != (X[i] is None): raise SystemExit('X[%d] (kx %d): written %s, expected %s' % (i, kx, got, X[i]))
            if got is not None: worst = max(worst, abs(got - X[i]) / big)
    sys.stderr.write('check qmf_ana_slot_080: 100 random slots, worst error %.3g of the largest output\n' % worst)
    dct, dst = s32_layout(open(o.src.replace('sbr_dct.c', 'sbr_dct32_gen.txt')).read())
    # the parsed straight-line code against the transform definitions
    xx = [random.uniform(-1, 1) for _ in range(32)]
    yc = eval_straight(dct, xx); ys = eval_straight(dst, xx)
    dc = [sum(xx[n] * math.cos(math.pi / 32 * (n + 0.5) * (k + 0.5)) for n in range(32)) for k in range(32)]
    ds = [sum(xx[n] * math.sin(math.pi / 32 * (n + 0.5) * (k + 0.5)) for n in range(32)) for k in range(32)]
    sys.stderr.write('DCT4_32 / DCT-IV ratio %s..%s, DST4_32 / DST-IV ratio %s..%s\n' % (
        min(a / b for a, b in zip(yc, dc)), max(a / b for a, b in zip(yc, dc)), min(a / b for a, b in zip(ys, ds)), max(a / b for a, b in zip(ys, ds))))
    qsrc = open(o.src.replace('sbr_dct.c', 'sbr_qmf.c')).read()
    twv = [float(v) for v in re.findall(r'FRAC_CONST\(([-0-9.eE]+)\)', re.search(r'qmf32_pre_twiddle\[\] =\s*\{(.*?)\};', qsrc, re.S).group(1))]
    tw = [(twv[2 * k], twv[2 * k + 1]) for k in range(32)]
    worst = 0.0
    for trial in range(50):
        pXr = [f32(random.uniform(-3e5, 3e5)) for _ in range(64)]
        pXi = [f32(random.uniform(-3e5, 3e5)) for _ in range(64)]
        ring = [f32(random.uniform(-3e3, 3e3)) for _ in range(1280)]
        sim.mem = {}
        for i in range(1280): sim.mem[0x10000 + 4 * i] = ring[i]
        outr = ref_synth32_slot(pXr, pXi, tw, dct, dst, qmf_c, ring)
        ws = []
        for k in range(32): ws += [tw[k][0] / 64, tw[k][1] / 64]
        ws += s32consts
        for k in range(32):
            for j in range(10): ws.append(qmf_c[2 * k + 64 * j])
        for n, v in enumerate(ws): sim.mem[0x30000 + 4 * n] = f32(v)
        for i in range(64): sim.mem[0x1000 + 8 * i] = pXr[i]; sim.mem[0x1004 + 8 * i] = pXi[i]
        sim.call('_qmf_synth32_slot_080', [0x1000, 0x10000, 0x30000, 0x8000])
        big = max(abs(v) for v in outr)
        for i in range(32): worst = max(worst, abs(sim.mem[0x8000 + 4 * i] - outr[i]) / big)
        bigr = max(abs(v) for v in ring)
        for i in range(1280): worst = max(worst, abs(sim.mem[0x10000 + 4 * i] - ring[i]) / bigr)
    sys.stderr.write('check qmf_synth32_slot_080: 50 random slots, worst error %.3g of the largest output\n' % worst)

if __name__ == '__main__':
    main()
