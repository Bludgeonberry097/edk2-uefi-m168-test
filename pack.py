#!/usr/bin/env python3
"""UEFI -> recovery.img (header v2) + .tar для Odin.
Всё кроме ядра берётся из стокового recovery (A032FXXS9CZA1), см. stock/."""
import hashlib, struct, subprocess, sys, tarfile
from pathlib import Path

up, mode, out = Path(sys.argv[1]), sys.argv[2], Path(sys.argv[3])
S = Path(__file__).resolve().parent / "stock"
out.mkdir(exist_ok=True)
PART = 64 * 1024 * 1024  # размер раздела recovery

d = (S / "header.bin").read_bytes()
_, kaddr, _, raddr, _, _, tags, page, ver, osv = struct.unpack_from("<10I", d, 8)
assert d[:8] == b"ANDROID!" and ver == 2
dtb_addr = struct.unpack_from("<Q", d, 1652)[0]
a, p = osv >> 11, osv & 0x7ff
img = out / "recovery.img"
subprocess.check_call([sys.executable, str(up / "tools/mkbootimg.py"),
    "--header_version", "2", "--pagesize", str(page), "--base", "0",
    "--kernel", str(up / "workspace/uefi-m168-kernel"), "--kernel_offset", hex(kaddr),
    "--ramdisk", str(S / "ramdisk"), "--ramdisk_offset", hex(raddr),
    "--recovery_dtbo", str(S / "recovery_dtbo"),
    "--dtb", str(S / "dtb"), "--dtb_offset", hex(dtb_addr),
    "--tags_offset", hex(tags),
    "--os_version", f"{a >> 14}.{(a >> 7) & 0x7f}.{a & 0x7f}",
    "--os_patch_level", f"{2000 + (p >> 4)}-{p & 0xf:02d}",
    "--cmdline", d[64:576].rstrip(b"\0").decode(), "-o", str(img)])

# AVB-футер как у стока. vbmeta-раздел НЕ трогаем.
body = img.read_bytes() + b"SEANDROIDENFORCE"
vb = (S / "avb_vbmeta.bin").read_bytes()
voff = (len(body) + 4095) // 4096 * 4096
assert voff + len(vb) + 64 <= PART, "не влезает в раздел recovery"
footer = bytearray((S / "avb_footer.bin").read_bytes())
struct.pack_into(">QQQ", footer, 12, len(body), voff, len(vb))
full = bytearray(PART)
full[:len(body)] = body
full[voff:voff + len(vb)] = vb
full[-64:] = footer
img.write_bytes(full)

with tarfile.open(out / f"m168-uefi-{mode}.tar", "w", format=tarfile.USTAR_FORMAT) as t:
    t.add(img, arcname="recovery.img")
print("готово:", out, hashlib.sha256(full).hexdigest())
