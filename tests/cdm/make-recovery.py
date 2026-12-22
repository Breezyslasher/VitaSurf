#!/usr/bin/env python3
# A stand-in Chrome OS recovery image for testing VitaSurf's module fetcher
# (vita/cdm/cdm_fetch.c): a GPT disk whose ROOT-A partition is an ext2 (or,
# with "ext4", an extent-mapped) filesystem holding a stand-in module at
# Chrome OS's path, a 64-bit decoy, and a file that only mentions the
# module's name; zipped as Google zips them, with a recovery.json listing
# it among other boards.
#
#   make-recovery.py OUT_DIR MODULE PORT [ext2|ext4|arm64only]
import hashlib, json, os, random, shutil, struct, subprocess, sys, uuid, zipfile, zlib

out, module, port = sys.argv[1], sys.argv[2], int(sys.argv[3])
kind = sys.argv[4] if len(sys.argv) > 4 else 'ext2'
rnd = random.Random(7)
root = os.path.join(out, 'rootdir')
shutil.rmtree(root, ignore_errors=True)
base = os.path.join(root, 'opt/google/chrome/WidevineCdm/_platform_specific')
os.makedirs(os.path.join(base, 'cros_arm64'))
os.makedirs(os.path.join(base, 'cros_arm'))
os.makedirs(os.path.join(root, 'usr/share/doc'))
# a 64-bit module first, as a newer image would have
arm64 = b'\x7fELF\x02\x01\x01' + bytes(9) + struct.pack('<HH', 3, 183) + bytes(rnd.getrandbits(8) for _ in range(200000))
open(os.path.join(base, 'cros_arm64/libwidevinecdm.so'), 'wb').write(arm64)
# the module, made larger than a doubly indirect block's reach; with
# "arm64only", a 64-bit one there too, as a newer image has
body = open(module, 'rb').read() + bytes(rnd.getrandbits(8) for _ in range(5 * 1024 * 1024))
if kind == 'arm64only':
    body = arm64 + bytes(1000)
open(os.path.join(base, 'cros_arm/libwidevinecdm.so'), 'wb').write(body)
open(os.path.join(out, 'expected.so'), 'wb').write(body)
# a file that only names it, with a directory entry's shape around it
open(os.path.join(root, 'usr/share/doc/notes.txt'), 'wb').write(
    b'see ' + struct.pack('<IHBB', 99999999, 28, 17, 1) + b'libwidevinecdm.so here\n' * 50)
for i in range(300):
    open(os.path.join(root, 'usr/share/doc/f%03d.txt' % i), 'wb').write(os.urandom(3000))

fs = os.path.join(out, 'root.img')
if os.path.exists(fs):
    os.remove(fs)
opts = ['-t', 'ext2'] if kind in ('ext2', 'arm64only') else ['-t', 'ext4', '-O', '^64bit,^has_journal']
subprocess.check_call(['mke2fs', '-q', '-F', '-b', '4096'] + opts + ['-d', root, fs, '48M'])
fsdata = open(fs, 'rb').read()

# the disk: a protective MBR, a GPT, STATE, KERN-A and ROOT-A
LBA = 512
state = os.urandom(4 * 1024 * 1024)
kern = os.urandom(1024 * 1024)
parts = [('STATE', state), ('KERN-A', kern), ('ROOT-A', fsdata)]
first = 2048
entries = b''
layout = []
lba = first
for name, data in parts:
    n = (len(data) + LBA - 1) // LBA
    layout.append((lba, data))
    entries += (uuid.uuid4().bytes + uuid.uuid4().bytes + struct.pack('<QQQ', lba, lba + n - 1, 0) +
                name.encode('utf-16-le').ljust(72, b'\0'))
    lba += n
entries = entries.ljust(128 * 128, b'\0')
hdr = struct.pack('<8s4sII4xQQQQ16sQIII', b'EFI PART', b'\0\0\1\0', 92, 0, 1, lba + 33, first, lba,
                  uuid.uuid4().bytes, 2, 128, 128, zlib.crc32(entries))
hdr = hdr[:16] + struct.pack('<I', zlib.crc32(hdr)) + hdr[20:]
disk = bytearray((lba + 34) * LBA)
disk[LBA:LBA + len(hdr)] = hdr
disk[2 * LBA:2 * LBA + len(entries)] = entries
for start, data in layout:
    disk[start * LBA:start * LBA + len(data)] = data

name = 'chromeos_15509.81.0_bob_recovery_stable-channel_test.bin'
z = os.path.join(out, name + '.zip')
with zipfile.ZipFile(z, 'w', zipfile.ZIP_DEFLATED) as zf:
    zf.writestr(name, bytes(disk))
sha1 = hashlib.sha1(open(z, 'rb').read()).hexdigest()
url = 'http://127.0.0.1:%d/go/%s.zip' % (port, name)
listing = [
    {'file': 'chromeos_16000.1.0_eve_recovery_stable-channel_x.bin', 'url': 'http://127.0.0.1:%d/none' % port,
     'sha1': '0' * 40, 'zipfilesize': 999, 'version': '16000.1.0', 'name': 'an x86 board'},
    {'file': 'chromeos_15000.1.0_kevin_recovery_stable-channel_x.bin', 'url': 'http://127.0.0.1:%d/none' % port,
     'sha1': '0' * 40, 'zipfilesize': os.path.getsize(z) + 5, 'version': '15000.1.0',
     'hwidmatch': '^KEVIN .*', 'skus': [{'name': 'x', 'n': 1}]},
    {'file': name, 'url': url, 'sha1': sha1, 'zipfilesize': str(os.path.getsize(z)), 'version': '15509.81.0',
     'name': 'Bob "the test" board'},
]
json.dump(listing, open(os.path.join(out, 'recovery.json'), 'w'), indent=1)
print('image %d MB, zip %d KB, sha1 %s' % (len(disk) >> 20, os.path.getsize(z) >> 10, sha1))
