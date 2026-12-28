#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""Bell Ahlo 1: the PC side of the Windows install. Needs adb, fastboot and a rooted, unlocked phone on slot A.

  python ahlo.py check               only looks: is this phone laid out like the one this was made on?
  python ahlo.py backup DIR          copies every partition except super and userdata to the PC, and compares them
  python ahlo.py split DIR           makes room for Windows. ERASES ANDROID'S DATA. DIR is the backup
  python ahlo.py unsplit DIR         puts the old partition table back. ERASES ANDROID'S DATA AND WINDOWS
  python ahlo.py bootfiles FILES     puts Windows' boot files (from get_bootfiles.ps1) into the unused modem_b
  python ahlo.py undo-bootfiles      fills modem_b with zeros again

Options: --android-gb N   what Android keeps, 32 if left out
"""
import argparse, hashlib, os, struct, subprocess, sys, tempfile, time, uuid, zlib

SEC = 512
SLOTS = 104
WINDOWS_ID = uuid.UUID('308aabd9-c6bb-42d7-93c5-88943ed04be4')   # install.cmd looks for this one
BASIC_DATA = uuid.UUID('ebd0a0a2-b9e5-4433-87c0-68b6b72699c7')
# Start and size in sectors. The UEFI finds these by place, so they have to match exactly
PLACES = {'modem_a': (15616000, 614400), 'modem_b': (16230400, 614400), 'recovery_a': (1806336, 204800), 'recovery_b': (2011136, 204800), 'misc': (17499424, 2048)}
LAYOUT = '9a46f5a8eed076a2e27814e41ffe6e60802e275431f01725702bcaac30ec2170'
USERDATA = 19005824
NEVER = ('super', 'userdata', 'windows')       # not in the backup: too big, or not needed
EMPTY_300MB = '17a88af83717f68b8bd97873ffcf022c8aed703416fe9b08e0fa9e3287692bf0'
DISK = '/dev/block/mmcblk0'
WORK = '/data/local/tmp/ahlo_gpt'


def stop(text):
    sys.exit('STOP: ' + text)


def sha(data):
    return hashlib.sha256(data).hexdigest()


# ---- the partition table, no phone needed ----

def header(h):
    size, crc = struct.unpack_from('<II', h, 12)
    if h[:8] != b'EFI PART' or not 92 <= size <= SEC or zlib.crc32(h[:16] + bytes(4) + h[20:size]) != crc:
        stop('the partition table is damaged')
    me, other, first, last = struct.unpack_from('<QQQQ', h, 24)
    at, count, each, crc = struct.unpack_from('<QIII', h, 72)
    return dict(me=me, other=other, first=first, last=last, at=at, count=count, each=each, crc=crc)


def entry(table, i):
    e = table[i * 128:i * 128 + 128]
    a, z = struct.unpack_from('<QQ', e, 32)
    return e[56:128].decode('utf-16le').rstrip('\0'), a, z, e[:16] == bytes(16)


class Table:
    """first = the first 34 sectors of the disk, last = the last 33"""
    def __init__(self, first, last):
        if len(first) != 34 * SEC or len(last) != 33 * SEC:
            stop('the partition table files have the wrong size')
        self.first, self.last = first, last
        self.p, self.b = header(first[SEC:2 * SEC]), header(last[-SEC:])
        p, b = self.p, self.b
        self.sectors = p['other'] + 1
        self.at = len(last) - (self.sectors - b['at']) * SEC
        self.table = first[2 * SEC:2 * SEC + SLOTS * 128]
        if (p['me'], p['at'], p['count'], p['each']) != (1, 2, SLOTS, 128) or (b['me'], b['other']) != (p['other'], 1):
            stop('the partition table is not built like expected')
        if self.at < 0 or last[self.at:self.at + SLOTS * 128] != self.table:
            stop('the two copies of the partition table differ')
        if any(zlib.crc32(self.table) != h['crc'] for h in (p, b)):
            stop('the partition table is damaged')
        self.parts = {n: (a, z - a + 1) for n, a, z, free in (entry(self.table, i) for i in range(SLOTS)) if not free}
        self.free = [i for i in range(SLOTS) if entry(self.table, i)[3]]

    def layout(self):
        """names and places of everything in front of userdata"""
        rows = sorted((a, n, s) for n, (a, s) in self.parts.items() if n not in ('userdata', 'windows'))
        return sha('\n'.join('%s %d %d' % (n, a, s) for a, n, s in rows).encode())

    def problems(self):
        out = ['%s is not where it should be' % n for n, place in PLACES.items() if self.parts.get(n) != place]
        if self.layout() != LAYOUT:
            out.append('the other partitions are laid out differently')
        if self.parts.get('userdata', (0, 0))[0] != USERDATA:
            out.append('userdata is not where it should be')
        return out

    def build(self, table):
        first, last = bytearray(self.first), bytearray(self.last)
        first[2 * SEC:2 * SEC + len(table)] = table
        last[self.at:self.at + len(table)] = table
        for data, o in ((first, SEC), (last, len(last) - SEC)):
            size = struct.unpack_from('<I', data, o + 12)[0]
            struct.pack_into('<I', data, o + 88, zlib.crc32(table))
            struct.pack_into('<I', data, o + 16, 0)
            struct.pack_into('<I', data, o + 16, zlib.crc32(data[o:o + size]))
        return Table(bytes(first), bytes(last))

    def split(self, gb):
        if 'windows' in self.parts:
            stop('there is a Windows partition already')
        if self.problems() or len(self.free) != 1:
            stop('this phone is laid out differently: ' + ', '.join(self.problems() or ['no single free entry']))
        slot = next(i for i in range(SLOTS) if entry(self.table, i)[0] == 'userdata')
        _, a, old, _ = entry(self.table, slot)
        z = a + (gb << 30) // SEC - 1
        wa = (z + 1 + 2047) // 2048 * 2048
        wz = (self.p['last'] + 1) // 2048 * 2048 - 1
        if gb < 16 or not a < z < old or wz - wa + 1 < (40 << 30) // SEC:
            stop('that does not leave enough room: Android needs 16 GB and Windows 40 GB')
        t = bytearray(self.table)
        struct.pack_into('<Q', t, slot * 128 + 40, z)
        i = self.free[0]
        t[i * 128:i * 128 + 128] = (BASIC_DATA.bytes_le + WINDOWS_ID.bytes_le + struct.pack('<QQQ', wa, wz, 0) +
                                    'windows'.encode('utf-16le').ljust(72, b'\0'))
        new = self.build(bytes(t))
        rows = sorted((a, a + s - 1, n) for n, (a, s) in new.parts.items())
        if any(x[1] >= y[0] for x, y in zip(rows, rows[1:])) or rows[-1][1] > self.p['last']:
            stop('the new layout overlaps, this is a bug')
        return new


# ---- a FAT32 image with the boot files, no phone needed ----

def fat_image(path, source, size, hidden, label):
    """Writes the folder source into a new FAT32 image. hidden = the sector the partition starts at"""
    per, reserved, n = 8, 32, size // SEC
    fat = 1
    while True:
        clusters = (n - reserved - 2 * fat) // per
        need = ((clusters + 2) * 4 + 511) // SEC
        if need <= fat:
            break
        fat = need
    if not 65525 <= clusters < 0x0FFFFFF5:
        stop('wrong size for FAT32')
    boot = bytearray(SEC)
    boot[0:11] = b'\xeb\x58\x90MSDOS5.0'
    struct.pack_into('<HBHBHHBHHHII', boot, 11, SEC, per, reserved, 2, 0, 0, 0xF8, 0, 63, 255, hidden, n)
    struct.pack_into('<IHHIHH', boot, 36, fat, 0, 0, 2, 1, 6)
    boot[64] = 0x80
    boot[66] = 0x29
    struct.pack_into('<I', boot, 67, 0xA4100045)
    boot[71:82] = label.ljust(11).encode()
    boot[82:90] = b'FAT32   '
    boot[510:] = b'\x55\xaa'
    each, links, jobs = per * SEC, [0x0FFFFFF8, 0x0FFFFFFF, 0], []

    def chain(count):
        start = len(links)
        links.extend(start + i + 1 for i in range(count - 1))
        links.append(0x0FFFFFFF)
        return start

    def record(name11, attr, cluster, length):
        return name11 + struct.pack('<BBBHHHHHHHI', attr, 0, 0, 0, 0x5C21, 0x5C21, cluster >> 16, 0, 0x5C21,
                                    cluster & 0xFFFF, length)

    def short(name, used):
        base, dot, ext = name.upper().rpartition('.')
        if not dot:
            base, ext = ext, ''
        keep = 'ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-'
        b, x = ''.join(c for c in base if c in keep), ''.join(c for c in ext if c in keep)[:3]
        exact = b == base and x == ext and 0 < len(b) <= 8
        got = b[:8].ljust(8) + x.ljust(3)
        k = 1
        while got in used or (not exact and k == 1):
            tail = '~%d' % k
            got = b[:8 - len(tail)].ljust(8 - len(tail)).replace(' ', '_') + tail + x.ljust(3)
            exact, k = True, k + 1
        used.add(got)
        return got.encode()

    def folder(path, mine, parent):
        out, used = b'', set()
        if mine != 2:
            out += record(b'.          ', 0x10, mine, 0) + record(b'..         ', 0x10, 0 if parent == 2 else parent, 0)
        else:
            out += record(label.ljust(11).encode(), 8, 0, 0)
        for name in sorted(os.listdir(path), key=str.lower):
            full = os.path.join(path, name)
            s = short(name, used)
            total = 0                                 # checksum of the short name
            for c in s:
                total = (((total & 1) << 7) + (total >> 1) + c) & 0xFF
            if s.decode()[:8].rstrip() + ('.' + s.decode()[8:].rstrip() if s[8:].strip() else '') != name:
                u = name.encode('utf-16le')
                u += b'\0\0' if len(u) % 26 else b''
                u += b'\xff' * (-len(u) % 26)
                pieces = [u[i:i + 26] for i in range(0, len(u), 26)]
                for i in range(len(pieces), 0, -1):
                    p = pieces[i - 1]
                    out += (bytes([i | (0x40 if i == len(pieces) else 0)]) + p[:10] + bytes([0x0F, 0, total]) +
                            p[10:22] + b'\0\0' + p[22:])
            if os.path.isdir(full):
                # a folder needs its size before its entries: long names are at most 20 records each
                room = sum(1 + (len(x) + 12) // 13 for x in os.listdir(full)) + 2
                c = chain((room * 32 + each - 1) // each)
                out += record(s, 0x10, c, 0)
                jobs.append((c, folder(full, c, mine)))
            else:
                data = open(full, 'rb').read()
                c = chain((len(data) + each - 1) // each) if data else 0
                out += record(s, 0x20, c, len(data))
                if data:
                    jobs.append((c, data))
        return out

    room = sum(1 + (len(x) + 12) // 13 for x in os.listdir(source)) + 1
    links[2] = 0x0FFFFFFF
    if room * 32 > each:
        stop('too many files in the first folder')
    jobs.append((2, folder(source, 2, 2)))
    if len(links) > clusters:
        stop('the files do not fit')
    info = bytearray(SEC)
    struct.pack_into('<I', info, 0, 0x41615252)
    struct.pack_into('<III', info, 484, 0x61417272, clusters + 2 - len(links), len(links))
    info[510:] = b'\x55\xaa'
    with open(path, 'wb') as f:
        f.truncate(size)
        for o in (0, 6):
            f.seek(o * SEC)
            f.write(boot + info)
        for k in (0, 1):
            f.seek((reserved + k * fat) * SEC)
            f.write(struct.pack('<%dI' % len(links), *links))
        for c, data in jobs:
            f.seek((reserved + 2 * fat) * SEC + (c - 2) * each)
            f.write(data)


# ---- the phone ----

def run(*args, **kw):
    try:
        return subprocess.run(args, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, **kw)
    except FileNotFoundError:
        stop(args[0] + ' was not found. Put the Android platform tools in your PATH')


SU = None


def root(command, binary=False):
    """Runs one command as root on the phone. No single quotes in command"""
    global SU
    if SU is None:
        for SU in ('su', '/debug_ramdisk/su'):
            if run('adb', 'shell', SU + " -c 'id -u'").stdout.strip() == b'0':
                break
        else:
            stop('no root over adb. Allow "Shell" in Magisk, and connect exactly one phone')
    out = run('adb', 'exec-out' if binary else 'shell', SU + " -c '" + command + "'").stdout
    return out if binary else out.decode(errors='replace').replace('\r', '').strip()


def live_table():
    n = int(root('blockdev --getsz ' + DISK) or 0)
    if n < 100 << 21:
        stop('the internal storage was not found')
    first = root('dd if=%s bs=512 count=34 2>/dev/null' % DISK, True)
    last = root('dd if=%s bs=512 skip=%d count=33 2>/dev/null' % (DISK, n - 33), True)
    t = Table(first, last)
    if t.sectors != n:
        stop('the partition table is for a disk of another size')
    return t


def slot_a():
    if root('getprop ro.boot.slot_suffix') != '_a':
        stop('the phone is not on slot A')


def firmware():
    """The Wi-Fi and speaker firmware has to be the version the UEFI knows"""
    here = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'firmware.txt')
    want = [l.split() for l in open(here) if l.strip() and not l.startswith('#')]
    folder = '/vendor/firmware_mnt/image'
    got = {(l.split()[1].split('/')[-1], l.split()[0]) for l in
           root('find %s -type f -exec sha256sum {} +' % folder).splitlines() if len(l.split()) == 2}
    for what in ('wifi', 'sound'):
        files = [w for w in want if w[0] == what]
        if not files:
            stop('firmware.txt is empty or damaged')
        bad = [w[2] for w in files if (w[2], w[1]) not in got]
        print('%-8s %s' % (what + ':', 'same firmware, should work' if not bad else
                           'OTHER FIRMWARE, will not start (%d of %d files differ). See docs/firmware.md' % (len(bad), len(files))))


def boot_partition():
    h = root('sha256sum /dev/block/by-name/modem_b').split()[:1]
    if h == [EMPTY_300MB]:
        return 'empty'
    head = root('dd if=/dev/block/by-name/modem_b bs=512 count=1 2>/dev/null', True)
    return 'boot files' if head[71:82] == b'AHLOPHONE  ' else 'something else'


def check(args):
    slot_a()
    print('slot:    A')
    t = live_table()
    bad = t.problems()
    print('storage: %.1f GB, %d partitions' % (t.sectors * SEC / 1e9, len(t.parts)))
    print('layout:  ' + ('as expected' if not bad else 'DIFFERENT: ' + ', '.join(bad)))
    print('windows: ' + ('has a partition' if 'windows' in t.parts else 'no partition yet'))
    b = boot_partition()
    print('modem_b: ' + b)
    firmware()
    if bad or b == 'something else':
        stop('do not go on with this phone')
    print('OK')


def backup(args):
    slot_a()
    t = live_table()
    d = args.dir
    os.makedirs(d, exist_ok=True)
    for name, data in (('gpt_first.bin', t.first), ('gpt_last.bin', t.last)):
        p = os.path.join(d, name)
        if os.path.exists(p) and open(p, 'rb').read() != data:
            stop(p + ' is from another layout. Use a new folder')
        open(p, 'wb').write(data)
    sums = []
    todo = sorted(n for n in t.parts if n not in NEVER)
    for i, n in enumerate(todo, 1):
        p = os.path.join(d, n + '.img')
        with open(p, 'wb') as f:
            subprocess.run(['adb', 'exec-out', SU + " -c 'cat /dev/block/by-name/%s'" % n], stdin=subprocess.DEVNULL, stdout=f)
        h = hashlib.sha256()
        with open(p, 'rb') as f:
            while (b := f.read(1 << 22)):
                h.update(b)
        if os.path.getsize(p) != t.parts[n][1] * SEC:
            stop(n + ' came over incomplete. Run it again')
        # some partitions change while Android runs, so a second read decides
        same = root('sha256sum /dev/block/by-name/' + n).split()[:1] == [h.hexdigest()]
        sums.append('%s  %s.img' % (h.hexdigest(), n))
        print('%3d/%d %s%s' % (i, len(todo), n, '' if same else '   (in use by Android, may differ)'))
    open(os.path.join(d, 'sha256.txt'), 'w').write('\n'.join(sums) + '\n')
    print('DONE. Keep this folder private: it holds the IMEI and calibration data')


APPLY = r'''#!/system/bin/sh
# Runs on the phone, so a USB hiccup cannot stop it halfway. Made by ahlo.py
cd WORK || exit 1
M=DISK; E=$(( $(blockdev --getsz $M) - 33 ))
h() { sha256sum | cut -c1-64; }
lp() { dd if=$M bs=512 count=34 2>/dev/null | h; }
lb() { dd if=$M bs=512 skip=$E count=33 2>/dev/null | h; }
fresh() { sync; blockdev --flushbufs $M; echo 3 > /proc/sys/vm/drop_caches; }
put() { dd if=$1 of=$M bs=512 conv=notrunc,fsync 2>/dev/null; }
putlast() { dd if=$1 of=$M bs=512 seek=$E conv=notrunc,fsync 2>/dev/null; }
[ "$(h < new_first.bin)" = NF ] && [ "$(h < new_last.bin)" = NL ] && [ "$(h < old_first.bin)" = OF ] && [ "$(h < old_last.bin)" = OL ] || { echo "files damaged, nothing written"; exit 1; }
[ "$(lp)" = OF ] && [ "$(lb)" = OL ] || { echo "the phone's table is not the expected one, nothing written"; exit 1; }
putlast new_last.bin; fresh
if [ "$(lb)" = NL ]; then
  put new_first.bin; fresh
  [ "$(lp)" = NF ] && [ "$(lb)" = NL ] && { echo "NEW LAYOUT IN PLACE"; exit 0; }
fi
echo "read back wrong, putting the old layout back"
put old_first.bin; putlast old_last.bin; fresh
[ "$(lp)" = OF ] && [ "$(lb)" = OL ] && echo "OLD LAYOUT RESTORED" || echo "RESTORE FAILED - DO NOT RESTART THE PHONE"
exit 1
'''


def write_table(old, new):
    names = dict(NF=sha(new.first), NL=sha(new.last), OF=sha(old.first), OL=sha(old.last), WORK=WORK, DISK=DISK)
    script = APPLY
    for k, v in names.items():
        script = script.replace(k, v)
    root('rm -rf %s; mkdir -p %s; chmod 777 %s' % (WORK, WORK, WORK))
    with tempfile.TemporaryDirectory() as d:
        for name, data in (('new_first.bin', new.first), ('new_last.bin', new.last), ('old_first.bin', old.first),
                           ('old_last.bin', old.last), ('apply.sh', script.encode())):
            p = os.path.join(d, name)
            open(p, 'wb').write(data)
            if run('adb', 'push', p, WORK + '/' + name).returncode:
                stop('could not copy to the phone, nothing written')
    out = root('sh %s/apply.sh' % WORK)
    print(out)
    if 'NEW LAYOUT IN PLACE' not in out:
        stop('the layout was not changed')


def getvar(name):
    for l in run('fastboot', 'getvar', name, timeout=20).stdout.decode(errors='replace').splitlines():
        if l.startswith(name + ':'):
            return l[len(name) + 1:].strip()
    return ''


def partsize(name):
    try:
        return int(getvar('partition-size:' + name), 16)
    except ValueError:
        return 0


def bootloader():
    run('adb', 'reboot', 'bootloader')
    for _ in range(60):
        if b'fastboot' in run('fastboot', 'devices').stdout:
            break
        time.sleep(1)
    else:
        stop('fastboot does not see the phone. Nothing was erased or flashed')
    if getvar('current-slot') != 'a':
        stop('not on slot A. Nothing was erased or flashed')


def erase_android(new):
    bootloader()
    want = new.parts['userdata'][1] * SEC
    if partsize('userdata') != want:
        stop('the bootloader sees another size for userdata. Nothing was erased. '
             'The new layout is in place, so Android will not start until this is done: fastboot reboot bootloader, '
             'then check that "fastboot getvar partition-size:userdata" says 0x%X, '
             'then fastboot erase userdata and fastboot erase metadata' % want)
    for p in ('userdata', 'metadata'):
        if run('fastboot', 'erase', p, timeout=120).returncode:
            stop('erasing %s failed. Run: fastboot erase %s' % (p, p))
        print(p + ' erased')
    run('fastboot', 'reboot')
    print('Android starts like new now. Turn USB debugging and root back on when it is up')


def sure(text):
    print(text)
    if input('Type YES to go on: ').strip() != 'YES':
        stop('nothing was changed')


def saved(d):
    try:
        return Table(*(open(os.path.join(d, n), 'rb').read() for n in ('gpt_first.bin', 'gpt_last.bin')))
    except FileNotFoundError:
        stop('no backup in that folder. Run backup first')


def split(args):
    slot_a()
    old = saved(args.dir)
    t = live_table()
    if (t.first, t.last) != (old.first, old.last):
        stop('the phone does not match the backup')
    missing = [n for n in t.parts if n not in NEVER and not os.path.exists(os.path.join(args.dir, n + '.img'))]
    if missing:
        stop('the backup is incomplete: ' + ', '.join(missing[:5]))
    new = t.split(args.android_gb)
    for n in ('userdata', 'windows'):
        print('%-9s %6.1f GB' % (n, new.parts[n][1] * SEC / (1 << 30)))
    for name, data in (('table_first.bin', new.first), ('table_last.bin', new.last)):
        open(os.path.join(args.dir, name), 'wb').write(data)
    sure('This ERASES everything in Android: apps, photos, settings.')
    write_table(t, new)
    erase_android(new)
    print('make_stick.ps1 needs table_first.bin and table_last.bin from ' + args.dir)


def unsplit(args):
    slot_a()
    old, t = saved(args.dir), live_table()
    if t.first == old.first and t.last == old.last:
        stop('the old table is in place already')
    if t.sectors != old.sectors or t.layout() != old.layout():
        stop('this backup is from another phone')
    sure('This ERASES Android\'s data AND Windows.')
    write_table(t, old)
    erase_android(old)


def flash_modem_b(path):
    bootloader()
    if partsize('modem_b') != PLACES['modem_b'][1] * SEC:
        stop('modem_b has the wrong size, nothing written')
    r = run('fastboot', 'flash', 'modem_b', path, timeout=300)
    if r.returncode:
        stop('flashing failed:\n' + r.stdout.decode(errors='replace'))
    run('fastboot', 'reboot')


def bootfiles(args):
    names = {n.lower() for n in os.listdir(args.dir)}
    if not {'efi', 'boot', 'bootmgr.efi'} <= names or 'sources' in names:
        stop('that folder has to hold efi, boot and bootmgr.efi, and nothing big. Make it with get_bootfiles.ps1')
    slot_a()
    if live_table().problems():
        stop('this phone is laid out differently')
    if boot_partition() == 'something else':
        stop('modem_b is not empty on this phone. Nothing written')
    start, size = PLACES['modem_b']
    with tempfile.TemporaryDirectory() as d:
        p = os.path.join(d, 'modem_b.img')
        fat_image(p, args.dir, size * SEC, start, 'AHLOPHONE')
        flash_modem_b(p)
    print('DONE. Windows can start without the USB stick now')


def undo_bootfiles(args):
    slot_a()
    if boot_partition() != 'boot files':
        stop('modem_b does not hold the boot files, nothing written')
    with tempfile.TemporaryDirectory() as d:
        p = os.path.join(d, 'zero.img')
        with open(p, 'wb') as f:
            f.truncate(PLACES['modem_b'][1] * SEC)
        flash_modem_b(p)
    print('DONE')


def main():
    a = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    s = a.add_subparsers(dest='what', required=True)
    for name, f, folder in (('check', check, 0), ('backup', backup, 1), ('split', split, 1), ('unsplit', unsplit, 1),
                            ('bootfiles', bootfiles, 1), ('undo-bootfiles', undo_bootfiles, 0)):
        p = s.add_parser(name)
        p.set_defaults(run=f)
        if folder:
            p.add_argument('dir')
        if name == 'split':
            p.add_argument('--android-gb', type=int, default=32)
    args = a.parse_args()
    args.run(args)


if __name__ == '__main__':
    main()
