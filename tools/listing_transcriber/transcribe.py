"""Mechanical, instruction-order transcription of a ReXGlue-decoded TU3 listing
into C++ statements over src/listing_machine.hpp.

Usage: python transcribe.py CONFIG.json OUT.inc

Each guest instruction becomes one C++ statement (or a comment when it only
moves a statically known pointer), tagged with its address and text. Vector
arithmetic goes through the injected backend; nothing is simplified or
reordered. Branches become labelled gotos. Guest pointers are resolved at
generation time into (region, byte offset) pairs; runtime integers (mode
words, CR6, CTR) stay runtime. The generator refuses anything it cannot
place: an unknown mnemonic, a read of an undefined register, an unaligned
vector access, a pointer of unknown provenance, or an address outside a
configured region. Constants are read from the private image (.rdata only);
writable globals must be listed in the config with their provenance.

The listing, image and generated evidence stay private; only the generated
C++ (which is a transcription, like the hand translations) is committed."""
import json, re, struct, sys
from pathlib import Path

VEC_ALIAS = {
    'vaddfp': 'add', 'vsubfp': 'sub', 'vmulfp': 'mul', 'vmaddfp': 'madd', 'vmaddcfp': 'madd',
    'vnmsubfp': 'nmsub', 'vmsum3fp': 'dot3', 'vmsum4fp': 'dot4', 'vmaxfp': 'max', 'vminfp': 'min', 'vrefp': 'refp',
    'vrsqrtefp': 'rsqrte', 'vor': 'bor', 'vxor': 'bxor', 'vand': 'band', 'vnor': 'bnor', 'vslw': 'slw',
    'vmrghw': 'mrghw', 'vmrglw': 'mrglw', 'vcmpeqfp': 'cmpeqfp', 'vcmpgtfp': 'cmpgtfp',
    'vcmpgefp': 'cmpgefp', 'vcmpequw': 'cmpequw', 'vsel': 'sel', 'vperm': 'perm', 'vsldoi': 'sldoi',
    'vspltw': 'spltw', 'vspltisw': 'spltisw', 'vspltisb': 'spltisb', 'vcsxwfp': 'csxwfp',
    'vpermwi': 'permwi', 'vrlimi': 'rlimi', 'vandc': 'bandc', 'lvx': 'lvx', 'stvx': 'stvx', 'lvlx': 'lvlx',
}
BINARY = {'add', 'sub', 'mul', 'max', 'min', 'bor', 'bxor', 'band', 'bandc', 'bnor', 'slw', 'mrghw', 'mrglw', 'dot3', 'dot4',
          'cmpeqfp', 'cmpgtfp', 'cmpgefp', 'cmpequw'}
TERNARY = {'madd', 'nmsub', 'sel', 'perm'}
UNARY = {'refp', 'rsqrte'}


class Refuse(Exception):
    pass


def parse(path):
    out = []
    for line in Path(path).read_text().splitlines():
        if not line or line.startswith('#'):
            continue
        m = re.match(r'([0-9A-F]{8})\s+(\S+)\s*(.*)$', line)
        if not m:
            raise Refuse('Unparsed line: ' + line)
        out.append((int(m.group(1), 16), m.group(2), [x.strip() for x in m.group(3).split(',')] if m.group(3) else [], line.strip()))
    return out


def s16(x):
    return x - 0x10000 if x & 0x8000 else x


class Gen:
    def __init__(self, cfg, root):
        self.cfg = cfg
        self.image = (root / cfg['image']).read_bytes()
        meta = json.loads((root / cfg['image_meta']).read_text())
        self.rdata = [(s['address'], s['address'] + s['size']) for s in meta['sections'] if s['name'] == '.rdata']
        self.globals = {int(k, 16): v for k, v in cfg.get('globals', {}).items()}
        self.regions = cfg['regions']                      # name -> {expr, bytes}
        self.pointer_fields = {r: {int(k): v for k, v in f.items()} for r, f in cfg.get('pointer_fields', {}).items()}
        sc = cfg.get('skip_calls', [])
        # list of addresses, or {address: [clobbered GPRs]} for save/restore helpers
        self.skip_calls = {int(k, 16): (sc[k] if isinstance(sc, dict) else []) for k in sc}
        self.inline_calls = {int(k, 16): root / v for k, v in cfg.get('inline_calls', {}).items()}
        self.ret_branches = {int(k, 16) for k in cfg.get('return_branches', [])}
        # {address: "graph"}: 82481E10-style PointGraph evaluation, f1 = graph(r3 count, r4 xs, r5 ys, f1)
        self.host_calls = {int(k, 16): v for k, v in cfg.get('host_calls', {}).items()}
        self.lines = []
        self.labels = set()
        self.label_suffix = ''

    # ---- static state ----------------------------------------------------
    def fresh_state(self):
        g = {int(k[1:]): ('ptr', v, 0) for k, v in self.cfg['arguments'].items()}
        g[1] = ('ptr', 'stack', self.cfg['stack_entry'])
        return {'g': g, 'vdef': set(), 'fdef': set(), 'slots': {}, 'saved': set()}

    def word(self, a):
        return struct.unpack('>I', self.image[a - 0x82000000:a - 0x82000000 + 4])[0]

    def const_vector(self, a):
        if a % 16:
            raise Refuse('Unaligned constant %08X' % a)
        if a in self.globals:
            gv = self.globals[a]
            return 'V{%s}' % ', '.join('0x%08Xu' % int(w, 16) for w in gv['words']), gv['why']
        if not any(lo <= a < hi for lo, hi in self.rdata):
            raise Refuse('Constant %08X is not .rdata and has no configured provenance' % a)
        return 'V{%s}' % ', '.join('0x%08Xu' % self.word(a + 4 * i) for i in range(4)), '.rdata %08X' % a

    def const_word(self, a):
        if a % 4:
            raise Refuse('Unaligned constant word %08X' % a)
        base = a - a % 16
        if base in self.globals:
            return int(self.globals[base]['words'][(a - base) // 4], 16), self.globals[base]['why']
        if not any(lo <= a < hi for lo, hi in self.rdata):
            raise Refuse('Constant %08X is not .rdata and has no configured provenance' % a)
        return self.word(a), '.rdata %08X' % a

    def gpr(self, st, n):
        if n not in st['g']:
            raise Refuse('Read of undefined r%d' % n)
        return st['g'][n]

    def addr(self, st, ra, rb=None, disp=0):
        parts = []
        if ra != 0:
            parts.append(self.gpr(st, ra))
        if rb is not None:
            parts.append(self.gpr(st, rb))
        ptrs = [p for p in parts if p[0] == 'ptr']
        consts = [p for p in parts if p[0] == 'const']
        if len(ptrs) + len(consts) != len(parts):
            raise Refuse('Address from runtime integer')
        k = disp + sum(c[1] for c in consts)
        if len(ptrs) > 1:
            raise Refuse('Pointer + pointer')
        if ptrs:
            return ('ptr', ptrs[0][1], ptrs[0][2] + k)
        return ('abs', k & 0xFFFFFFFF)

    def region_expr(self, a, size):
        _, reg, off = a
        if reg not in self.regions:
            raise Refuse('Unknown region ' + reg)
        r = self.regions[reg]
        if off < r.get('min', 0) or off + size > r['bytes']:
            raise Refuse('Access %s+%d (%d bytes) outside region' % (reg, off, size))
        return r['expr'], off

    def vreg(self, st, tok, write=False):
        n = int(tok[1:])
        if write:
            st['vdef'].add(n)
        elif n not in st['vdef']:
            raise Refuse('Read of undefined v%d' % n)
        return 'v[%d]' % n

    def freg(self, st, tok, write=False):
        n = int(tok[1:])
        if write:
            st['fdef'].add(n)
        elif n not in st['fdef']:
            raise Refuse('Read of undefined f%d' % n)
        return 'f[%d]' % n

    def emit(self, text, line):
        self.lines.append('    %-72s // %s' % (text, line))

    @staticmethod
    def merge(a, b):
        if a is None or b is None:
            return a if b is None else b
        g = {}
        for k in set(a['g']) & set(b['g']):
            x, y = a['g'][k], b['g'][k]
            if x == y:
                g[k] = x
            elif x[0] != 'ptr' and y[0] != 'ptr':
                g[k] = ('val',)   # both paths assigned r[k] at runtime
        slots = {k: v for k, v in a['slots'].items() if b['slots'].get(k) == v}
        return {'g': g, 'vdef': a['vdef'] & b['vdef'], 'fdef': a['fdef'] & b['fdef'], 'slots': slots, 'saved': a['saved'] | b['saved']}

    # ---- one function ------------------------------------------------------
    def run(self, listing, st, inline=False):
        insns = parse(listing)
        if not insns:
            raise Refuse('Empty listing ' + str(listing))
        targets = set()
        for a, m, ops, _ in insns:
            if m in ('b', 'beq', 'bne', 'blt', 'bgt', 'ble', 'bge', 'bdzf', 'bdnzf') and ops:
                t = int(ops[-1], 16)
                if t not in self.ret_branches:
                    targets.add(t)
        pending = {}
        live = True
        returned = None   # merged state of every inlined blr
        early_returns = 0
        self.inline_id = getattr(self, 'inline_id', 0) + (1 if inline else 0)
        my_id = self.inline_id
        for a, m, ops, text in insns:
            if a in targets:
                st = self.merge(st if live else None, pending.pop(a, None))
                if st is None:
                    raise Refuse('Unreachable label %08X' % a)
                self.lines.append('L_%08X_%d:' % (a, my_id) if inline else 'L_%08X:' % a)
                self.labels.add(a)
                live = True
            if not live:
                raise Refuse('Dead code at %08X' % a)
            self.label_suffix = '_%d' % my_id if inline else ''
            r = self.step(st, a, m, ops, text, pending, inline)
            if r == 'return':
                import copy
                returned = self.merge(returned, copy.deepcopy(st))
                live = False
                if a != insns[-1][0]:
                    self.lines.append('    goto L_RET_%d;' % my_id)
                    early_returns += 1
                continue
            live = bool(r)
        if pending:
            raise Refuse('Branch targets outside listing: ' + ', '.join('%08X' % k for k in pending))
        if inline:
            if returned is None:
                raise Refuse('Inlined callee never returns')
            if early_returns:
                self.lines.append('L_RET_%d:' % my_id)
            self.label_suffix = ''
            return returned
        return st

    def branch(self, st, pending, target):
        import copy
        pending[target] = self.merge(pending.get(target), copy.deepcopy(st))

    def step(self, st, a, m, ops, text, pending, inline):
        import copy
        g = st['g']
        base = m[:-1] if m.endswith('.') else m
        record = m.endswith('.')
        stem = base[:-3] if base.endswith('128') else base
        # ---- integer / control ----
        if m == 'mflr':
            g[int(ops[0][1:])] = ('val',); self.emit('/* link register (not modelled) */', text); return True
        if m == 'bl':
            t = int(ops[0], 16)
            if t in self.skip_calls:
                for reg in self.skip_calls[t]:
                    g.pop(int(reg[1:]), None)   # clobbered: later reads must redefine
                self.emit('/* register save/restore helper (no data effect) */', text); return True
            if t in self.host_calls and self.host_calls[t] == 'part_basis':
                # 82AE0A40 (out r3, in r4): reviewed host helper Machine::part_basis.
                dst, src = self.gpr(st, 3), self.gpr(st, 4)
                if dst[0] != 'ptr' or src[0] != 'ptr':
                    raise Refuse('part_basis needs static pointers')
                eo, oo = self.region_expr(dst, 64); ei, oi = self.region_expr(src, 64)
                self.emit('m.part_basis(%s, %d, %s, %d);' % (eo, oo, ei, oi), text + ' ; host 82AE0A40')
                if dst[1] == 'stack':
                    self.clear_slots(st, dst, 64)
                for n in (3, 4, 5, 6, 7, 8, 9, 10, 11, 12):
                    g.pop(n, None)
                st['vdef'] -= set(range(64))   # callee writes v0..v63
                return True
            if t in self.host_calls:
                if self.host_calls[t] != 'graph':
                    raise Refuse('Unknown host call kind')
                count = self.gpr(st, 3)
                if count[0] != 'const':
                    raise Refuse('Graph count must be static')
                xs, ys = self.gpr(st, 4), self.gpr(st, 5)
                if xs[0] != 'ptr' or ys[0] != 'ptr':
                    raise Refuse('Graph tables must be static pointers')
                ex, ox = self.region_expr(xs, 4 * count[1]); ey, oy = self.region_expr(ys, 4 * count[1])
                src = self.freg(st, 'f1')
                self.emit('%s = m.graph(%d, %s, %d, %s, %d, %s);' % (self.freg(st, 'f1', True), count[1], ex, ox, ey, oy, src),
                          text + ' ; host PointGraph 82481E10')
                for n in (3, 4, 5, 6, 7, 8, 9, 10, 11, 12):
                    g.pop(n, None)   # volatile GPRs clobbered by the callee
                return True
            if t in self.inline_calls:
                self.lines.append('    // ---- inlined callee %08X ----' % t)
                outer = self.label_suffix
                after = self.run(self.inline_calls[t], st, inline=True)
                self.label_suffix = outer
                st.clear(); st.update(after)
                self.lines.append('    // ---- end of callee %08X ----' % t)
                return True
            raise Refuse('Unhandled call %08X' % t)
        if m == 'mtlr':
            self.emit('/* link register restore (not modelled) */', text); return True
        if m == 'blr':
            if not inline:
                self.emit('return;', text); return False
            self.emit('/* return to caller */', text); return 'return'
        if m == 'b':
            t = int(ops[0], 16)
            if t in self.ret_branches:
                self.emit('return;', text); return False
            self.emit('goto L_%08X%s;' % (t, self.label_suffix), text); self.branch(st, pending, t); return False
        if m in ('beq', 'bne', 'blt', 'bgt', 'ble', 'bge'):
            cr, t = ops[0], int(ops[1], 16)
            if cr != 'cr6':
                raise Refuse('Only cr6 branches are modelled')
            cond = {'beq': 'm.cr6.eq', 'bne': '!m.cr6.eq', 'blt': 'm.cr6.lt', 'bgt': 'm.cr6.gt',
                    'ble': '!m.cr6.gt', 'bge': '!m.cr6.lt'}[m]
            self.emit('if (%s) goto L_%08X%s;' % (cond, t, self.label_suffix), text); self.branch(st, pending, t); return True
        if m in ('bdzf', 'bdnzf'):
            bit, t = ops[0], int(ops[1], 16)
            mm = re.match(r'4\*cr6\+(lt|gt|eq|so)', bit)
            if not mm:
                raise Refuse('Unhandled bdzf condition')
            ctr = '== 0u' if m == 'bdzf' else '!= 0u'
            self.emit('if (--m.ctr %s && !m.cr6.%s) goto L_%08X%s;' % (ctr, mm.group(1), t, self.label_suffix), text)
            self.branch(st, pending, t); return True
        if m == 'mtctr':
            self.need_val(st, ops[0]); self.emit('m.ctr = r[%s];' % ops[0][1:], text); return True
        if m == 'mfocrf':
            if ops[1] != '2':
                raise Refuse('Only CR6 field reads are modelled')
            g[int(ops[0][1:])] = ('val',); self.emit('r[%s] = m.cr6_field();' % ops[0][1:], text); return True
        if m in ('cmpwi', 'cmplwi'):
            v = self.gpr(st, int(ops[1][1:]))
            if v[0] != 'ptr':
                self.need_val(st, ops[1])
            fn = 'compare_signed' if m == 'cmpwi' else 'compare_unsigned'
            if ops[0] != 'cr6':
                raise Refuse('Only cr6 compares are modelled')
            if v[0] == 'ptr':
                # Configured assumption, never inferred: this loaded pointer is non-null.
                if m != 'cmplwi' or int(ops[2], 0) != 0 or v[1] not in self.cfg.get('assume_nonnull', {}):
                    raise Refuse('Pointer compare without a configured non-null assumption: ' + ops[1])
                self.emit('m.cr6 = compare_unsigned(1u, 0); /* ASSUMED non-null %s: %s */' % (v[1], self.cfg['assume_nonnull'][v[1]]), text)
                return True
            self.emit('m.cr6 = %s(r[%s], %s);' % (fn, ops[1][1:], int(ops[2], 0)), text); return True
        if m == 'li':
            d = int(ops[0][1:]); k = int(ops[1], 0)
            g[d] = ('const', k); self.emit('r[%d] = 0x%08Xu;' % (d, k & 0xFFFFFFFF), text); return True
        if m == 'lis':
            d = int(ops[0][1:]); k = (int(ops[1], 0) << 16) & 0xFFFFFFFF
            g[d] = ('const', k); self.emit('r[%d] = 0x%08Xu;' % (d, k), text); return True
        if m == 'addi':
            d, s, k = int(ops[0][1:]), int(ops[1][1:]), int(ops[2], 0)
            src = self.gpr(st, s) if s else ('const', 0)
            if src[0] == 'ptr':
                g[d] = ('ptr', src[1], src[2] + k); self.emit('/* r%d = %s+%d */' % (d, src[1], src[2] + k), text)
            elif src[0] == 'const':
                g[d] = ('const', (src[1] + k) & 0xFFFFFFFF); self.emit('r[%d] = 0x%08Xu;' % (d, g[d][1]), text)
            else:
                g[d] = ('val',); self.emit('r[%d] = r[%d] + 0x%08Xu;' % (d, s, k & 0xFFFFFFFF), text)
            return True
        if m == 'mr':
            d, s = int(ops[0][1:]), int(ops[1][1:])
            g[d] = self.gpr(st, s)
            if g[d][0] == 'ptr':
                self.emit('/* r%d = %s+%d */' % (d, g[d][1], g[d][2]), text)
            elif g[d][0] == 'const':
                self.emit('r[%d] = 0x%08Xu;' % (d, g[d][1]), text)
            else:
                self.emit('r[%d] = r[%d];' % (d, s), text)
            return True
        if m == 'add':
            d, x, y = (int(o[1:]) for o in ops)
            gx, gy = self.gpr(st, x), self.gpr(st, y)
            if gx[0] == 'val' or gy[0] == 'val':
                raise Refuse('Runtime add')
            g[d] = self.addr(st, x, y); g[d] = g[d] if g[d][0] == 'ptr' else ('const', g[d][1])
            self.emit('/* r%d = %s */' % (d, g[d]), text); return True
        if m == 'rlwinm':
            d, s, sh, mb, me = int(ops[0][1:]), int(ops[1][1:]), int(ops[2]), int(ops[3]), int(ops[4])
            self.need_val(st, ops[1], allow_const=True)
            g[d] = ('val',); self.emit('r[%d] = rotate_mask(r[%d], %d, %d, %d);' % (d, s, sh, mb, me), text); return True
        if m in ('lwz', 'ld'):
            d = int(ops[0][1:]); mm = re.match(r'(-?\d+)\(r(\d+)\)', ops[1])
            ea = self.addr(st, int(mm.group(2)), None, int(mm.group(1)))
            if ea[0] != 'ptr':
                raise Refuse('Absolute integer load')
            if ea[1] == 'stack' and ea[2] in st.get('gsaved', set()):
                g.pop(d, None)
                self.emit('/* restore caller register r%d (not modelled) */' % d, text); return True
            if m == 'ld':
                if ea[1] != 'stack' or ea[2] not in st['slots']:
                    raise Refuse('ld of non-spilled value')
                g[d] = st['slots'][ea[2]]
                if g[d][0] == 'const':
                    self.emit('r[%d] = 0x%08Xu;' % (d, g[d][1]), text)
                else:
                    self.emit('/* r%d reloaded: %s */' % (d, g[d]), text)
                return True
            pf = self.pointer_fields.get(ea[1], {})
            if ea[2] in pf:
                g[d] = ('ptr', pf[ea[2]], 0); self.emit('/* r%d = &%s */' % (d, pf[ea[2]]), text); return True
            expr, off = self.region_expr(ea, 4)
            g[d] = ('val',); self.emit('r[%d] = ldw(%s, %d);' % (d, expr, off), text); return True
        if m in ('stw', 'std'):
            s = int(ops[0][1:]); mm = re.match(r'(-?\d+)\(r(\d+)\)', ops[1])
            ea = self.addr(st, int(mm.group(2)), None, int(mm.group(1)))
            if s not in g and ea[0] == 'ptr' and ea[1] == 'stack':
                st['gsaved'] = st.get('gsaved', set()) | {ea[2]}   # caller's non-volatile GPR
                self.emit('/* save caller register r%d (not modelled) */' % s, text); return True
            if ea[0] != 'ptr':
                raise Refuse('Absolute store')
            src = self.gpr(st, s)
            if m == 'std':
                if ea[1] != 'stack' or src[0] == 'val':
                    raise Refuse('Only static pointer/constant spills via std are modelled')
                st['slots'][ea[2]] = src; self.emit('/* spill %s */' % (src,), text); return True
            self.clear_slots(st, ea, 4)
            expr, off = self.region_expr(ea, 4)
            if src[0] == 'ptr':
                if src[2] != 0 or src[1] not in self.cfg.get('address_of', {}):
                    raise Refuse('Storing a pointer without a configured guest address')
                self.emit('stw(%s, %d, %s);' % (expr, off, self.cfg['address_of'][src[1]]), text)
            else:
                self.emit('stw(%s, %d, r[%d]);' % (expr, off, s), text)
            return True
        if m in ('lfs', 'stfs'):
            mm = re.match(r'(-?\d+)\(r(\d+)\)', ops[1])
            ea = self.addr(st, int(mm.group(2)), None, int(mm.group(1)))
            if ea[0] == 'abs':
                if m != 'lfs':
                    raise Refuse('Absolute float store')
                w, why = self.const_word(ea[1])
                self.emit('%s = 0x%08Xu;' % (self.freg(st, ops[0], True), w), text + ' ; ' + why); return True
            expr, off = self.region_expr(ea, 4)
            if m == 'lfs':
                self.emit('%s = ldw(%s, %d);' % (self.freg(st, ops[0], True), expr, off), text)
            else:
                self.clear_slots(st, ea, 4)
                self.emit('stw(%s, %d, %s);' % (expr, off, self.freg(st, ops[0])), text)
            return True
        if m in ('fsubs', 'fadds', 'fmuls', 'fdivs'):
            fn = {'fsubs': 'fsubs', 'fadds': 'fadds', 'fmuls': 'fmuls', 'fdivs': 'fdivs'}[m]
            self.emit('%%s = m.%s(%%s, %%s);' % fn % (self.fpair(st, ops)), text); return True
        if m in ('fmadds', 'fsel'):
            a_, c_, b_ = self.freg(st, ops[1]), self.freg(st, ops[2]), self.freg(st, ops[3])
            self.emit('%s = m.%s(%s, %s, %s);' % (self.freg(st, ops[0], True), m, a_, c_, b_), text); return True
        if m in ('fneg', 'fabs'):
            src = self.freg(st, ops[1]); self.emit('%s = m.%s(%s);' % (self.freg(st, ops[0], True), m, src), text); return True
        if m == 'fcmpu':
            if ops[0] != 'cr6':
                raise Refuse('Only cr6 fcmpu is modelled')
            x, y = self.freg(st, ops[1]), self.freg(st, ops[2])
            self.emit('m.cr6 = m.fcmpu(%s, %s);' % (x, y), text); return True
        if m == 'lfsx':
            ea = self.addr(st, int(ops[1][1:]), int(ops[2][1:]))
            expr, off = self.region_expr(ea, 4)
            self.emit('%s = ldw(%s, %d);' % (self.freg(st, ops[0], True), expr, off), text); return True
        if m == 'stb':
            mm = re.match(r'(-?\d+)\(r(\d+)\)', ops[1])
            ea = self.addr(st, int(mm.group(2)), None, int(mm.group(1)))
            expr, off = self.region_expr(ea, 1)
            src = self.gpr(st, int(ops[0][1:]))
            if src[0] == 'ptr':
                raise Refuse('Byte store of a pointer')
            self.emit('stb(%s, %d, r[%s]);' % (expr, off, ops[0][1:]), text); return True
        if m == 'fmr':
            src = self.freg(st, ops[1]); self.emit('%s = %s;' % (self.freg(st, ops[0], True), src), text); return True
        if m == 'stwu':
            mm = re.match(r'(-\d+)\(r1\)$', ops[1])
            if ops[0] != 'r1' or not mm:
                raise Refuse('Unexpected stwu')
            p = self.gpr(st, 1); g[1] = ('ptr', p[1], p[2] + int(mm.group(1)))
            self.emit('/* stack frame: r1 = stack+%d */' % g[1][2], text); return True
        if m in ('dcbt',):
            self.emit('/* cache hint */', text); return True
        if m == 'dcbzl':
            ea = self.addr(st, int(ops[0][1:]), int(ops[1][1:]))
            if ea[0] != 'ptr' or ea[2] % 128:
                raise Refuse('dcbzl of unaligned or absolute line')
            expr, off = self.region_expr(ea, 128)
            self.clear_slots(st, ea, 128)
            self.emit('zero_line(%s, %d);' % (expr, off), text); return True
        # ---- vector ----
        if stem not in VEC_ALIAS:
            raise Refuse('Unknown mnemonic %s at %08X' % (m, a))
        op = VEC_ALIAS[stem]
        if op in ('lvx', 'lvlx'):
            ea = self.addr(st, int(ops[1][1:]), int(ops[2][1:]))
            if ea[0] == 'abs' and op == 'lvlx' and ea[1] % 16:
                # lvlx: words from EA to the block end, left-justified, zero fill
                words = [self.const_word(a_)[0] for a_ in range(ea[1], ea[1] - ea[1] % 16 + 16, 4)]
                why = self.const_word(ea[1])[1]
                words += [0] * (4 - len(words))
                self.emit('%s = V{%s};' % (self.vreg(st, ops[0], True), ', '.join('0x%08Xu' % w for w in words)), text + ' ; ' + why + ' (lvlx)')
                return True
            if ea[0] == 'abs':
                c, why = self.const_vector(ea[1])
                self.emit('%s = %s;' % (self.vreg(st, ops[0], True), c), text + ' ; ' + why); return True
            if ea[2] % 16:
                if op != 'lvlx' or ea[2] % 4:
                    raise Refuse('Unaligned vector load %s' % (ea,))
                # lvlx: bytes EA..end of the 16-byte block, left-justified, zero fill
                base = ea[2] - ea[2] % 16
                expr, _ = self.region_expr(('ptr', ea[1], base), 16)
                self.emit('%s = lvlx(%s, %d);' % (self.vreg(st, ops[0], True), expr, ea[2]), text); return True
            if ea[1] == 'stack' and ea[2] in st['saved']:
                st['vdef'].discard(int(ops[0][1:]))
                self.emit('/* restore caller register %s (not modelled) */' % ops[0], text); return True
            expr, off = self.region_expr(ea, 16)
            self.emit('%s = ldv(%s, %d);' % (self.vreg(st, ops[0], True), expr, off), text); return True
        if op == 'stvx':
            ea = self.addr(st, int(ops[1][1:]), int(ops[2][1:]))
            if int(ops[0][1:]) not in st['vdef'] and ea[0] == 'ptr' and ea[1] == 'stack':
                st['saved'].add(ea[2])   # caller's non-volatile register
                self.emit('/* save caller register %s (not modelled) */' % ops[0], text); return True
            if ea[0] != 'ptr' or ea[2] % 16:
                raise Refuse('Bad vector store %s' % (ea,))
            expr, off = self.region_expr(ea, 16)
            self.clear_slots(st, ea, 16)
            self.emit('stv(%s, %d, %s);' % (expr, off, self.vreg(st, ops[0])), text); return True
        if op in BINARY:
            x, y = self.vreg(st, ops[1]), self.vreg(st, ops[2])
            self.emit('%s = m.%s(%s, %s);' % (self.vreg(st, ops[0], True), op, x, y), text)
        elif op in TERNARY:
            x, y, z = self.vreg(st, ops[1]), self.vreg(st, ops[2]), self.vreg(st, ops[3])
            self.emit('%s = m.%s(%s, %s, %s);' % (self.vreg(st, ops[0], True), op, x, y, z), text)
        elif op in UNARY:
            x = self.vreg(st, ops[1])
            self.emit('%s = m.%s(%s);' % (self.vreg(st, ops[0], True), op, x), text)
        elif op in ('spltw', 'csxwfp', 'permwi'):
            x = self.vreg(st, ops[1])
            self.emit('%s = m.%s(%s, %d);' % (self.vreg(st, ops[0], True), op, x, int(ops[2], 0)), text)
        elif op in ('spltisw', 'spltisb'):
            self.emit('%s = m.%s(%d);' % (self.vreg(st, ops[0], True), op, int(ops[1], 0)), text)
        elif op == 'rlimi':
            d = self.vreg(st, ops[0]); x = self.vreg(st, ops[1])
            self.emit('%s = m.rlimi(%s, %s, %d, %d);' % (d, d, x, int(ops[2]), int(ops[3])), text)
        elif op == 'sldoi':
            x, y = self.vreg(st, ops[1]), self.vreg(st, ops[2])
            self.emit('%s = m.sldoi(%s, %s, %d);' % (self.vreg(st, ops[0], True), x, y, int(ops[3])), text)
        else:
            raise Refuse('Unplaced vector op ' + op)
        if record:
            if not op.startswith('cmp'):
                raise Refuse('Record form of non-compare')
            self.emit('m.cr6 = record_cr6(%s);' % self.vreg(st, ops[0]), '(record form)')
        return True

    def fpair(self, st, ops):
        x, y = self.freg(st, ops[1]), self.freg(st, ops[2])
        return self.freg(st, ops[0], True), x, y

    def need_val(self, st, tok, allow_const=True):
        v = self.gpr(st, int(tok[1:]))
        if v[0] == 'ptr':
            raise Refuse('Pointer used as integer: ' + tok)

    @staticmethod
    def clear_slots(st, ea, size):
        if ea[1] == 'stack':
            for k in list(st['slots']):
                if ea[2] - 8 < k < ea[2] + size:
                    del st['slots'][k]


def main():
    # transcribe.py CONFIG OUT [--root DIR]: --root replaces the config's listing folder
    # (research/private/tu3), e.g. a build folder's own listings (tools/prepare_generated_code.py --work).
    cfg_path, out = Path(sys.argv[1]), Path(sys.argv[2])
    cfg = json.loads(cfg_path.read_text())
    root = cfg_path.parent if not cfg.get('root') else (cfg_path.parent / cfg['root']).resolve()
    if len(sys.argv) == 5 and sys.argv[3] == '--root':
        root = Path(sys.argv[4]).resolve()
    gen = Gen(cfg, root)
    try:
        gen.run(root / cfg['listing'], gen.fresh_state())
    except Refuse as e:
        sys.exit('REFUSED: %s' % e)
    if out.exists():
        sys.exit('Refusing to overwrite %s' % out)
    header = ['// GENERATED by tools/listing_transcriber/transcribe.py from the private ReXGlue',
              '// listing of TU3 %s. One statement per guest instruction, native order.' % cfg['function'],
              '// Do not edit by hand; regenerate and review the diff instead.']
    out.write_text('\n'.join(header + gen.lines) + '\n')
    print('wrote %d lines, %d labels' % (len(gen.lines), len(gen.labels)))


if __name__ == '__main__':
    main()
