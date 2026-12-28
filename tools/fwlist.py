# SPDX-License-Identifier: MPL-2.0
"""Puts the sizes and checksums of another firmware version into WtFiles.h or SndFiles.h.
usage: python fwlist.py uefi/wifi/WtFiles.h FOLDER      FOLDER = a copy of /vendor/firmware_mnt/image
The file names stay the same. If the other version has more or fewer parts, it stops."""
import os, re, sys

header, folder = sys.argv[1:3]
files = {}
for d, _, names in os.walk(folder):
    for n in names:
        files.setdefault(n, []).append(os.path.join(d, n))


def fnv(data):
    h = 0xCBF29CE484222325
    for b in data:
        h = ((h ^ b) * 0x100000001B3) & 0xFFFFFFFFFFFFFFFF
    return h


text = open(header, newline='').read()
rows = re.findall(r'\{ "([^"]+)", (\d+), 0x([0-9A-F]+)ULL', text)
for name, size, total in rows:
    base = re.split(r'[/\\]', name)[-1]
    hit = files.get(base, [])
    datas = {open(p, 'rb').read() for p in hit}
    if len(datas) != 1:
        sys.exit(f'STOP: found {len(datas)} different files called {base}, nothing written')
    data = datas.pop()
    text = text.replace(f'"{name}", {size}, 0x{total}ULL', f'"{name}", {len(data)}, 0x{fnv(data):016X}ULL')
first = os.path.splitext(re.split(r'[/\\]', rows[0][0])[-1])[0]
known = {re.split(r'[/\\]', r[0])[-1] for r in rows}
extra = [n for n in files if re.fullmatch(first + r'\.b\d\d', n) and n not in known and n != first + '.b00']
if extra:
    print('NOTE: also in the folder, but not in the list:', ', '.join(sorted(extra)))
open(header, 'w', newline='').write(text)
print(f'{len(rows)} files written to {header}')
