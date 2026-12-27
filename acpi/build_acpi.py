# SPDX-License-Identifier: MPL-2.0
"""Generate minimal SM4450 (Ravelin) ACPI tables from the Ahlo 1 stock device tree.
usage: python -I build_acpi.py ravelin.dtb outdir [reference_GTDT.dsl]"""
import struct, sys, re, os

def fdt(b):
    h = struct.unpack('>10I', b[:40]); p, s = h[2], h[3]; path = []; out = {}
    while True:
        t, = struct.unpack('>I', b[p:p+4]); p += 4
        if t == 1:
            e = b.index(b'\0', p); path.append(b[p:e].decode()); p = (e + 4) & ~3; out['/'.join(path)] = {}
        elif t == 2: path.pop()
        elif t == 3:
            l, n = struct.unpack('>2I', b[p:p+8]); p += 8
            e = b.index(b'\0', s + n); out['/'.join(path)][b[s+n:e].decode()] = b[p:p+l]; p = (p + l + 3) & ~3
        elif t == 9: return out
def cells(v): return struct.unpack('>%dI' % (len(v)//4), v)
def gsi(kind, n): return n + (16 if kind == 1 else 32)      # PPI / SPI

def table(sig, rev, body, oemrev=0x4450, creator=0x20251212):
    t = bytearray(sig + struct.pack('<IBB', 36+len(body), rev, 0) + b'QCOM  QCOMEDK2'
                  + struct.pack('<I', oemrev) + b'INTL' + struct.pack('<I', creator) + body)
    t[9] = -sum(t) & 0xff
    return bytes(t)

def gtdt(ppis, blk, f0, f1, i0, i1, **k):
    b = struct.pack('<QI', 2**64-1, 0) + b''.join(struct.pack('<II', p, 0) for p in ppis)
    b += struct.pack('<QII', 2**64-1, 1, 0x60)
    b += struct.pack('<BHBQII', 0, 0x3c, 0, blk, 1, 0x14)
    b += struct.pack('<IQQIIIII', 0, f0, f1, i0, 0, i1, 0, 2)
    return table(b'GTDT', 2, b, **k)

def madt(cpus, pmu, maint, gicd, gicr, stride, only=None):
    b = struct.pack('<II', 0, 0)
    for i, (mpidr, eff) in enumerate(cpus):
        on = int(only is None or i < only)
        b += struct.pack('<BBHIIIIIQQQQIQQBBH', 0x0b, 0x50, 0, i, i, on, 0, pmu, 0, 0, 0, 0, maint,
                         gicr + i*stride, mpidr, eff, 0, 0)
    b += struct.pack('<BBHIQIB3x', 0x0c, 0x18, 0, 0, gicd, 0, 3)
    return table(b'APIC', 5, b)

def fadt():
    t = bytearray(0x114 - 36)
    def put(off, fmt, *v): struct.pack_into('<'+fmt, t, off-36, *v)
    put(0x2d, 'B', 8)                       # tablet
    put(0x70, 'I', (1 << 20) | (1 << 21))   # hardware reduced, low-power S0
    put(0x81, 'H', 1)                       # PSCI via SMC
    put(0x10c, 'Q', 0x4D4F4351)
    return table(b'FACP', 6, bytes(t))

def pptt(cpus):
    b = b''
    def node(flags, parent, uid):
        nonlocal b
        off = 36 + len(b); b += struct.pack('<BBHIIII', 0, 0x14, 0, flags, parent, uid, 0); return off
    pkg = node(1, 0, 0)
    cl = {e: node(0, pkg, 0) for e in sorted({e for _, e in cpus})}
    for i, (_, e) in enumerate(cpus): node(2, cl[e], i)
    return table(b'PPTT', 1, b)

def dsdt(cpus, emmc, usb):
    o = ['DefinitionBlock ("", "DSDT", 2, "QCOM  ", "SM4450  ", 1)', '{', '    Scope (\\_SB)', '    {']
    for i in range(len(cpus)):
        o.append(f'        Device (CPU{i}) {{ Name (_HID, "ACPI0007") Name (_UID, {i}) Method (_STA) {{ Return (0x0F) }} }}')
    def dev(name, hid, base, size, irq, extra=''):
        o.append(f'''
        Device ({name})
        {{
            Name (_HID, "{hid}")
            Name (_UID, 0)
            Name (_CCA, 0)
            Name (_CRS, ResourceTemplate ()
            {{
                Memory32Fixed (ReadWrite, 0x{base:08X}, 0x{size:08X})
                Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive) {{ 0x{irq:X} }}
            }})
            Method (_STA) {{ Return (0x0F) }}{extra}
        }}''')
    dev('USB0', 'PNP0D15', *usb)
    if emmc: dev('SDC1', 'QCOM24BF', *emmc, '\n            Device (EMMC) { Name (_ADR, 8) Name (_RMV, 0) }')
    return '\n'.join(o + ['    }', '}', ''])

if __name__ == '__main__':
    n = fdt(open(sys.argv[1], 'rb').read()); out = sys.argv[2]
    find = lambda rx: next(v for k, v in n.items() if re.search(rx, k))
    cp = [(k, v) for k, v in n.items() if re.search(r'/cpus/cpu@[0-9a-f]+$', k)]
    caps = sorted({cells(v['capacity-dmips-mhz'])[0] for _, v in cp})
    cpus = [(cells(v['reg'])[-1], caps.index(cells(v['capacity-dmips-mhz'])[0])) for _, v in cp]
    g = find(r'/interrupt-controller@17200000$'); r = cells(g['reg']); stride = cells(g['redistributor-stride'])[-1]
    assert len(cpus)*stride <= r[3], 'redistributors do not fit'
    pmu = cells(find(r'/cpu-pmu$')['interrupts']); mi = cells(g['interrupts'])
    tm = cells(find(r'/soc/timer$')['interrupts']); ppis = [gsi(tm[i], tm[i+1]) for i in range(0, 12, 3)]
    f = find(r'/frame@17421000$'); fr, fi = cells(f['reg']), cells(f['interrupts'])
    blk = cells(find(r'/soc/timer@17420000$')['reg'])[0]
    u = find(r'/sdhci@7C4000$'); ur, ui = cells(u['reg']), cells(u['interrupts'])
    d = find(r'/dwc3@a600000$'); dr, di = cells(d['reg']), cells(d['interrupts'])
    emmc = (ur[0], ur[1], gsi(ui[0], ui[1]))
    usb = (dr[0], dr[1], gsi(di[0], di[1]))
    if len(sys.argv) > 3:
        txt = open(sys.argv[3]).read().split('Raw Table Data')[1]
        ref = bytes.fromhex(''.join(re.findall(r'^\s+[0-9A-F]{4}: ((?:[0-9A-F]{2} )+)', txt, re.M)).replace(' ', ''))
        mine = gtdt([0x1d,0x1e,0x1b,0x1c], 0x17420000, 0x17421000, 0x17422000, 0x28, 0x26, oemrev=0x8635, creator=0x20230628)
        assert mine == ref, 'GTDT generator differs from known-good reference'
        print('self-test: GTDT byte-identical to reference')
    a = (cpus, gsi(pmu[0], pmu[1]), gsi(mi[0], mi[1]), r[0], r[2], stride)
    files = {'APIC.aml': madt(*a), 'APIC_UniCore.aml': madt(*a, only=1), 'FACP.aml': fadt(), 'PPTT.aml': pptt(cpus),
             'GTDT.aml': gtdt(ppis, blk, fr[0], fr[2], gsi(fi[0], fi[1]), gsi(fi[3], fi[4])),
             'DSDT_NoStorage.asl': dsdt(cpus, None, usb).encode(), 'DSDT_eMMC.asl': dsdt(cpus, emmc, usb).encode()}
    for k, v in files.items():
        with open(os.path.join(out, k), 'wb') as h: h.write(v)
    print('cpus', [(hex(m), e) for m, e in cpus]); print('emmc', [hex(x) for x in emmc], 'usb', [hex(x) for x in usb])
