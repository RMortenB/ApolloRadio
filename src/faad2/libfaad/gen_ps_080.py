#!/usr/bin/env python3
"""gen_ps_080.py [-o ps_dec-080.s] [--check]: 68080 kernels for FAAD2's PS decorrelator.

ps_allpass2_080 / ps_allpass1_080: the all-pass chain of ps_decorrelate (ps_dec.c) for two
adjacent subbands / one subband over all time slots: z^-2 * Phi_Fract, then the three links
    t  = state * Q_Fract_allpass - g*r ;  state = r + g*t ;  r = t
without the transient gain (the C side multiplies the output by it afterwards). The 68080 runs
FPU instructions in order, and one subband is a single chain of results (5 cycles for a
product, 6 for a sum), so the C loop mostly waits. Here the two subbands' operations are
list-scheduled together (gen_dct4_080.py's scheduler, fp0-fp7 and e8-e23).

    void ps_allpassN_080(const long *ctx)
    ctx: 0 in, 4 out, 8 d2, 12 s0, 16 s1, 20 s2 (float *, row 0 of the first subband; the second
         is 8 bytes on), 24 consts, 28 stride in bytes from slot to slot and row to row,
         32 td (0/1), 36 t0, 40 t1, 44 t2 (delay line rows), 48 n0, 52 n1, 56 n2 (rows per
         link), 60 cnt (time slots, > 0)
    consts: per subband 11 floats: phi re, im; q[0..2] re, im; g[0..2]

The file is in the old FPU's syntax; fpu12.py makes ps_dec-v12.s from it for V4 cores
from 12969 on. --check runs both kernels in a simulator against a model of the C loop."""
import argparse, random, re, sys, os
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import gen_dct4_080 as G

I = ' ' * 15

def build(b, nstream):
    for k in range(nstream):
        o, c = 8 * k, 44 * k
        cst = lambda i: b.ld('%d(a6)' % (c + 4 * i))
        def cmult(xr, xi, i):
            # (xr + j xi) * conj(c): re = xr*cr + xi*ci, im = xi*cr - xr*ci
            cr, ci = cst(i), cst(i + 1)
            return b.add(b.mul(xr, cr), b.mul(xi, ci)), b.sub(b.mul(xi, cr), b.mul(xr, ci))
        rr, ri = cmult(b.ld('%d(a2)' % o), b.ld('%d(a2)' % (o + 4)), 0)
        for m, a in enumerate(('a3', 'a4', 'a5')):
            tr, ti = cmult(b.ld('%d(%s)' % (o, a)), b.ld('%d(%s)' % (o + 4, a)), 2 + 2 * m)
            g = cst(8 + m)
            tr = b.sub(tr, b.mul(g, rr)); ti = b.sub(ti, b.mul(g, ri))
            b.st(b.add(rr, b.mul(g, tr)), '%d(%s)' % (o, a))
            b.st(b.add(ri, b.mul(g, ti)), '%d(%s)' % (o + 4, a))
            rr, ri = tr, ti
        b.st(rr, '%d(a1)' % o); b.st(ri, '%d(a1)' % (o + 4))

def kernel(nstream, report):
    b = G.Body(); build(b, nstream)
    sch, cyc = G.schedule(b, G.REGS)
    body = [I + l for l in G.emit(sch)]
    report.append('ps_allpass%d_080: %d FPU instructions per time slot, %d cycles under the write-back rule'
                  % (nstream, len(body), G.retime(sch)))
    name = '_ps_allpass%d_080' % nstream
    L = ['; void ps_allpass%d_080(const long *ctx): %d subband%s, see gen_ps_080.py' % (nstream, nstream, 's' * (nstream > 1)),
         name + ':',
         I + 'movem.l  d2-d7/a2-a6,-(sp)',
         I + 'fmovem.x fp2-fp7,-(sp)',
         I + 'lea      -24(sp),sp             ; 0/4/8: bytes per link line, 12/16/20: its rows',
         I + 'move.l   144(sp),a6             ; ctx (24 + 72 + 44 + return address)',
         I + 'move.l   28(a6),d1              ; stride']
    for m, (a, d) in enumerate((('a3', 'd3'), ('a4', 'd4'), ('a5', 'd5'))):
        L += [I + 'move.l   %d(a6),d6              ; n%d' % (48 + 4 * m, m),
              I + 'move.l   d6,%d(sp)' % (12 + 4 * m),
              I + 'move.l   d6,%s' % d,
              I + 'mulu.l   d1,d6',
              I + 'move.l   d6,%d(sp)' % (4 * m),
              I + 'move.l   %d(a6),d7              ; t%d' % (36 + 4 * m, m),
              I + 'sub.l    d7,%s                  ; rows left before the wrap' % d,
              I + 'mulu.l   d1,d7',
              I + 'move.l   %d(a6),%s' % (12 + 4 * m, a),
              I + 'adda.l   d7,%s' % a]
    L += [I + 'move.l   8(a6),a2',
          I + 'move.l   d1,d2                  ; d2: step to the other z^-2 row',
          I + 'tst.l    32(a6)',
          I + 'beq.s    .td0',
          I + 'adda.l   d1,a2',
          I + 'neg.l    d2',
          '.td0:',
          I + 'move.l   60(a6),d0              ; time slots',
          I + 'move.l   (a6),a0',
          I + 'move.l   4(a6),a1',
          I + 'move.l   24(a6),a6              ; constants',
          '.slot:'] + body
    for k in range(nstream):
        L += [I + 'move.l   %d(a0),%d(a2)            ; z^-2 line: this slot\'s input' % (8 * k, 8 * k),
              I + 'move.l   %d(a0),%d(a2)' % (8 * k + 4, 8 * k + 4)]
    L += [I + 'adda.l   d1,a0', I + 'adda.l   d1,a1', I + 'adda.l   d2,a2', I + 'neg.l    d2']
    for m, (a, d) in enumerate((('a3', 'd3'), ('a4', 'd4'), ('a5', 'd5'))):
        L += [I + 'adda.l   d1,%s' % a, I + 'subq.l   #1,%s' % d, I + 'bne.s    .k%d' % m,
              I + 'suba.l   %d(sp),%s' % (4 * m, a), I + 'move.l   %d(sp),%s' % (12 + 4 * m, d), '.k%d:' % m]
    L += [I + 'subq.l   #1,d0', I + 'bne.w    .slot',
          I + 'lea      24(sp),sp', I + 'fmovem.x (sp)+,fp2-fp7', I + 'movem.l  (sp)+,d2-d7/a2-a6', I + 'rts', '']
    return L

def generate(report):
    L = ['; ps_dec-080.s - 68080 kernels for FAAD2\'s PS decorrelator (float build)',
         '; Part of ApolloRadio\'s build of FAAD2; GPL 2 or later, like FAAD2 (see COPYING).',
         '; GENERATED by gen_ps_080.py: edit the generator, not this file.',
         '; Uses fp0-fp7 and e8-e23: the calling task needs SR bit 11 on AmigaOS (player.c).', '',
         I + 'machine  68080', I + 'fpu      1',
         I + 'XDEF     _ps_allpass2_080,_ps_allpass1_080', I + 'section  .text,code', '']
    return '\n'.join(L + kernel(2, report) + kernel(1, report)) + '\n'

# ---------------------------------------------------------------- check
class Sim(G.Sim):
    """gen_dct4_080's simulator with the integer glue of these kernels"""
    def call(s, entry, args, sp=0x100000):
        for a_ in args[::-1]:
            sp -= 4; s.mem[sp] = a_
        sp -= 4; s.mem[sp] = 'ret'
        s.r['sp'] = sp
        pc = s.labels[entry]; n = 0
        while True:
            op, a = s.lines[pc]; g = s.scope[pc]; pc += 1; n += 1
            Lb = lambda nm: s.labels[g + nm if nm.startswith('.') else nm]
            x = re.split(r',(?![^(]*\))', a)
            if op == 'rts':
                assert s.mem[s.r['sp']] == 'ret' and s.r['sp'] == sp; return n
            elif op == 'movem.l':
                if x[1] == '-(sp)':
                    for r in s.regs(x[0])[::-1]: s.r['sp'] -= 4; s.mem[s.r['sp']] = s.r.get(r, 0)
                else:
                    for r in s.regs(x[1]): s.r[r] = s.mem[s.r['sp']]; s.r['sp'] += 4
            elif op == 'fmovem.x': s.r['sp'] += -72 if x[1] == '-(sp)' else 72
            elif op == 'move.l': s.put(x[1], s.val(x[0]))
            elif op == 'lea': s.r[x[1]] = s.addr(x[0])
            elif op in ('adda.l', 'add.l'): s.r[x[1]] += s.val(x[0])
            elif op in ('suba.l',): s.r[x[1]] -= s.val(x[0])
            elif op == 'sub.l': s.r[x[1]] -= s.val(x[0])
            elif op == 'mulu.l': s.r[x[1]] *= s.val(x[0])
            elif op == 'neg.l': s.r[x[0]] = -s.r[x[0]]
            elif op == 'tst.l': s.z = s.val(x[0]) == 0
            elif op == 'subq.l': s.r[x[1]] -= int(x[0][1:]); s.z = s.r[x[1]] == 0
            elif op == 'beq.s':
                if s.z: pc = Lb(x[0])
            elif op in ('bne.s', 'bne.w'):
                if not s.z: pc = Lb(x[0])
            elif op == 'fmove.s':
                if x[0] in G.FPN: s.mem[s.addr(x[1])] = G.f32(s.r[x[0]])
                else: s.r[x[1]] = s.mem[s.addr(x[0])]
            elif op == 'fadd': s.r[x[2]] = s.r[x[0]] + s.r[x[1]]
            elif op == 'fmul': s.r[x[2]] = s.r[x[0]] * s.r[x[1]]
            elif op == 'fsub': s.r[x[2]] = s.r[x[1]] - s.r[x[0]]
            else: raise ValueError((op, a))

def model(inp, d2, ser, c, td, ts, nsd, cnt):
    """the C loop for one subband; inp[n] = (re, im); returns out[n] (before the gain)"""
    out = []; ts = list(ts)
    for n in range(cnt):
        xr, xi = d2[td]; d2[td] = inp[n]
        rr = xr * c[0] + xi * c[1]; ri = xi * c[0] - xr * c[1]
        for m in range(3):
            xr, xi = ser[m][ts[m]]; g = c[8 + m]
            tr = xr * c[2 + 2 * m] + xi * c[3 + 2 * m] - g * rr
            ti = xi * c[2 + 2 * m] - xr * c[3 + 2 * m] - g * ri
            ser[m][ts[m]] = (G.f32(rr + g * tr), G.f32(ri + g * ti))
            rr, ri = tr, ti
            ts[m] = (ts[m] + 1) % nsd[m]
        out.append((G.f32(rr), G.f32(ri)))
        td ^= 1
    return out

def check(text):
    random.seed(11)
    rf = lambda: G.f32(random.uniform(-1, 1))
    for trial in range(60):
        ns = 2 if trial % 2 == 0 else 1
        stride = random.choice((512, 256)); cnt = random.randint(1, 32)
        nsd = (3, 4, 5); ts = [random.randrange(n) for n in nsd]; td = random.randrange(2)
        IN, OUT, D2, S, C, CTX = 0x10000, 0x30000, 0x50000, (0x60000, 0x70000, 0x80000), 0x90000, 0xA0000
        sim = Sim(text)
        inp = [[(rf(), rf()) for n in range(cnt)] for k in range(2)]
        d2 = [[(rf(), rf()) for r in range(2)] for k in range(2)]
        ser = [[[(rf(), rf()) for r in range(nsd[m])] for m in range(3)] for k in range(2)]
        c = [[rf() for i in range(11)] for k in range(2)]
        for k in range(2):
            for n in range(cnt):
                sim.mem[IN + stride * n + 8 * k], sim.mem[IN + stride * n + 8 * k + 4] = inp[k][n]
                sim.mem[OUT + stride * n + 8 * k] = sim.mem[OUT + stride * n + 8 * k + 4] = 'unset'
            for r in range(2): sim.mem[D2 + stride * r + 8 * k], sim.mem[D2 + stride * r + 8 * k + 4] = d2[k][r]
            for m in range(3):
                for r in range(nsd[m]): sim.mem[S[m] + stride * r + 8 * k], sim.mem[S[m] + stride * r + 8 * k + 4] = ser[k][m][r]
            for i in range(11): sim.mem[C + 44 * k + 4 * i] = c[k][i]
        for i, v in enumerate([IN, OUT, D2, S[0], S[1], S[2], C, stride, td] + ts + list(nsd) + [cnt]): sim.mem[CTX + 4 * i] = v
        keys = set(sim.mem)
        sim.call('_ps_allpass%d_080' % ns, [CTX])
        assert set(a for a in sim.mem if a < 0xF0000) == keys, 'wrote outside its arrays'
        for k in range(2):
            if k >= ns:   # the second subband must be untouched by the 1-subband kernel
                assert all(sim.mem[OUT + stride * n + 8] == 'unset' for n in range(cnt))
                assert [sim.mem[D2 + stride * r + 8] for r in range(2)] == [d2[1][r][0] for r in range(2)]
                continue
            dd = [list(d2[k])][0]; ss = [list(x) for x in ser[k]]
            out = model(inp[k], dd, ss, c[k], td, ts, nsd, cnt)
            got = [(sim.mem[OUT + stride * n + 8 * k], sim.mem[OUT + stride * n + 8 * k + 4]) for n in range(cnt)]
            assert got == out, (trial, k, 'out')
            assert [(sim.mem[D2 + stride * r + 8 * k], sim.mem[D2 + stride * r + 8 * k + 4]) for r in range(2)] == dd, (trial, k, 'd2')
            for m in range(3):
                assert [(sim.mem[S[m] + stride * r + 8 * k], sim.mem[S[m] + stride * r + 8 * k + 4]) for r in range(nsd[m])] == ss[m], (trial, k, m)
    print('ps_allpass1/2_080 match the model of the C loop on 60 trials')

if __name__ == '__main__':
    ap = argparse.ArgumentParser()
    ap.add_argument('-o'); ap.add_argument('--check', action='store_true')
    A = ap.parse_args()
    rep = []
    text = generate(rep)
    for r in rep: print(r)
    if A.check: check(text)
    if A.o: open(A.o, 'w').write(text)
