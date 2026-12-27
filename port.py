#!/usr/bin/env python3
"""Добавляет порт Samsung Galaxy A03 Core (m168, SC9863A) в дерево edk2-sprd.
За основу берётся UMS512, всё SoC-зависимое заменяется/выкидывается."""
import re, shutil, sys
from pathlib import Path

root = Path(sys.argv[1]).resolve()
here = Path(__file__).resolve().parent

def read(p): return (root / p).read_text(errors="replace").replace("\r\n", "\n")
def write(p, s):
    f = root / p; f.parent.mkdir(parents=True, exist_ok=True); f.write_text(s)
def rename(s): return s.replace("ums512", "sc9863a").replace("UMS512", "SC9863A")
def sub(s, old, new):
    assert old in s, f"не нашёл {old!r}: апстрим изменился?"
    return s.replace(old, new)

SRC, DST = "Silicon/Spreadtrum/ums512", "Silicon/Spreadtrum/sc9863a"
PSRC, PDST = "Platform/Spreadtrum/ums512", "Platform/Spreadtrum/sc9863a"

# --- библиотеки SoC ---
for d in ("Include", "Library"):
    for f in (root / SRC / d).rglob("*"):
        if f.is_file():
            write(f"{DST}/{f.relative_to(root / SRC)}", rename(read(f.relative_to(root))))
write(f"{DST}/sc9863a.dec", rename(read(f"{SRC}/ums512.dec")))
write(f"{DST}/platform.sh.inc", "# boot.img собирает CI\n")

# карта памяти под 2 ГБ и резервы из стокового DTB
mm = "Library/PlatformMemoryMapLib/PlatformMemoryMapLib.c"
write(f"{DST}/{mm}", (here / "files/PlatformMemoryMapLib.c").read_text())

# никакого DVFS: клок-драйвера для SharkL3 пока нет
write(f"{DST}/Library/SpdPlatformDevicesLib/SpdPlatformDevicesLib.c",
      "#include <Uefi.h>\n\nVOID EFIAPI PlatformSetup (VOID) {\n}\n")

# свой драйвер экрана (DPU r2p0 @ 0x63000000)
drv = f"{DST}/Drivers/SprdDisplayDxe"
write(f"{drv}/SprdDisplayDxe.inf", rename(read(f"{SRC}/Drivers/SprdDisplayDxe/SprdDisplayDxe.inf")))
write(f"{drv}/SprdDisplayDxe.c", (here / "files/SprdDisplayDxe.c").read_text())

# --- ACPI: только статические таблицы, DSDT пока нет ---
for name in ("MADT", "GTDT", "FADT", "FACS", "DBG2"):
    s = rename(read(f"{SRC}/AcpiTables/BuiltIn/{name}.asl"))
    s = s.replace('"SC9863A  "', '"SC9863A "')
    if name == "MADT":
        s = sub(s, "0000000012", "0000000014")   # GICD 0x14000000, GICR 0x14040000
    write(f"{DST}/AcpiTables/BuiltIn/{name}.asl", s)

# --- платформа ---
keep_out = re.compile(r"Silicon/Spreadtrum/sc9863a/Drivers/(?!SprdDisplayDxe)|Drivers/SprdButtonDxe")
for n in ("ums512.dsc", "ums512.fdf", "dxe.dsc.inc", "dxe.fdf.inc", "Apriori.fdf.inc"):
    s = rename(read(f"{PSRC}/{n}"))
    s = "\n".join(l for l in s.split("\n") if not keep_out.search(l)) + "\n"
    if n == "ums512.dsc":
        s = sub(s, "PcdSystemMemorySize|0xFDFA0000", "PcdSystemMemorySize|0x80000000")
        s = sub(s, "PcdGicDistributorBase|0x12000000", "PcdGicDistributorBase|0x14000000")
        s = sub(s, "PcdGicRedistributorsBase|0x12040000", "PcdGicRedistributorsBase|0x14040000")
        s = sub(s, "PcdClusterCount|2", "PcdClusterCount|1")
        # верх пула UEFI отдаём под лог: PrePi выделяет память с верха пула!
        s = sub(s, "PcdUefiMemPoolSize|0x2E000000", "PcdUefiMemPoolSize|0x2DF00000")
        t = (here / "files/PlatformMemoryMapLib.c").read_text()
        heap = re.search(r'"DXE Heap", (0x\w+), (0x\w+)', t)
        ring = re.search(r'"M168 Log Ring", (0x\w+), (0x\w+)', t)
        assert int(heap[1], 16) + int(heap[2], 16) == 0xA0000000 + 0x2DF00000 == int(ring[1], 16), "пул/heap/лог разъехались"
        s = sub(s, "PcdDeviceTreeStore|0x84150000", "PcdDeviceTreeStore|0x82200000")  # 0x84150000 занят WCN
    write(f"{PDST}/{rename(n)}", s)

# --- устройство ---
dev = "Platform/Samsung/sc9863a/m168"
write(f"{dev}/m168.dsc", (here / "files/m168.dsc").read_text())
write(f"{dev}/m168.fdf.inc", (here / "files/m168.fdf.inc").read_text())
write("configs/sc9863a.conf", "FD_BASE=0xCE000000\nFD_SIZE=0x02000000\n")
write("configs/devices/m168.conf",
      'SOC_PLATFORM="SC9863A"\nVENDOR_NAME="Samsung"\nPLATFORM_NAME="m168"\nCHIP_VERSION="SharkL3"\nLOW_RAM=TRUE\n')

# --- кнопки, eMMC (только чтение) и загрузчик раздела boot ---
for n in ("ButtonDxe", "BootAndroid"):
    for ext in ("c", "inf"):
        write(f"{DST}/Drivers/{n}/{n}.{ext}", (here / f"files/{n}.{ext}").read_text())

emmc = f"{DST}/Drivers/SprdEmmcDxe"
hdr = (here / "files/M168Log.h").read_text()
for n in ("SprdEmmcDxe", "ButtonDxe"):
    write(f"{DST}/Drivers/{n}/M168Log.h", hdr)
write(f"{emmc}/M168Log.c", (here / "files/M168Log.c").read_text())

# всё, что идёт в DEBUG/serial, копируем в RAM-кольцо
lib = "Silicon/Spreadtrum/SprdPkg/Library/FrameBufferSerialPortLib/FrameBufferSerialPortLib.c"
s = read(lib)
if "M168RingPut" not in s:
    sig = "SerialPortWrite(IN UINT8 *Buffer, IN UINTN NumberOfBytes)\n{\n"
    s = sub(s, sig, sig + "  M168RingPut (Buffer, NumberOfBytes);\n"
            "#ifndef M168_SCREEN_DEBUG\n  return NumberOfBytes;   // DEBUG только в лог, не на экран\n#endif\n")
    at = s.rindex("UINTN\nEFIAPI\n", 0, s.index(sig))
    s = s[:at] + """STATIC VOID M168RingPut (CONST UINT8 *Buf, UINTN Len)
{
  volatile UINT32 *H = (volatile UINT32 *)0xCDF00000UL;   // magic, cursor, wrapped, boots
  volatile UINT8  *D = (volatile UINT8 *)0xCDF00200UL;
  UINT32          Max = 0x00100000 - 512, Cur;

  if (H[0] != 0x384D4752U || H[1] >= Max) {
    H[1] = 0; H[2] = 0; H[3] = 0; H[0] = 0x384D4752U;
  }
  Cur = H[1];
  while (Len-- > 0) {
    D[Cur++] = *Buf++;
    if (Cur == Max) { Cur = 0; H[2] = 1; }
  }
  H[1] = Cur;
}

""" + s[at:]
    write(lib, s)
for n in ("SprdEmmcDxe.c", "SprdEmmcDxe.h", "SprdEmmcDxe.inf", "SprdSdhci.c"):
    s = read(f"{SRC}/Drivers/SprdEmmcDxe/{n}")
    if n.endswith(".h"):
        s = re.sub(r"(#define SDHCI_BASE\s+)0x\w+", r"\g<1>0x20600000", s)
        # частота источника неизвестна: берём с запасом, чтобы делитель вышел больше
        s = re.sub(r"(#define EMMC_BASE_RATE\s+)\d+", r"\g<1>400000000", s)
    if n == "SprdSdhci.c":
        a = s.index("EFI_STATUS\nSprdClockInit"); b = s.index("EFI_STATUS\nSprdSdhciReset")
        s = s[:a] + "EFI_STATUS\nSprdClockInit (VOID)\n{\n  return EFI_SUCCESS;  // клоки уже включил U-Boot\n}\n\n" + s[b:]
    if n == "SprdEmmcDxe.c":
        s = sub(s, "mMedia.ReadOnly         = FALSE;", "mMedia.ReadOnly         = TRUE;")
        a = s.index("EmmcWriteBlocksProto (")
        b = s.index("{", a); c = s.index("\n}", b)
        s = s[:b] + "{\n  return EFI_WRITE_PROTECTED;" + s[c:]
        # логгер зовёт transfer напрямую; чтение поднимает TPL, чтобы таймер не влез посередине
        s = sub(s, "STATIC EFI_STATUS\nEmmcDoTransfer (", "EFI_STATUS\nEmmcDoTransfer (")
        s = sub(s, "  return EmmcDoTransfer (Lba, BufferSize, Buffer, TRUE);",
                "  EFI_TPL    Old = gBS->RaiseTPL (TPL_CALLBACK);\n"
                "  EFI_STATUS St  = EmmcDoTransfer (Lba, BufferSize, Buffer, TRUE);\n"
                "  gBS->RestoreTPL (Old);\n  return St;")
        s = sub(s, "STATIC EFI_BLOCK_IO_PROTOCOL  mBlockIo;", "VOID M168LogStart (VOID);\nSTATIC EFI_BLOCK_IO_PROTOCOL  mBlockIo;")
        a = s.index("SprdEmmcDxeEntryPoint (")
        e = s.rindex("  return Status;\n}")
        assert e > a
        s = s[:e] + "  if (!EFI_ERROR (Status)) {\n    M168LogStart ();\n  }\n\n" + s[e:]
    if n == "SprdEmmcDxe.inf":
        s = sub(s, "  SprdEmmcDxe.c\n", "  SprdEmmcDxe.c\n  M168Log.c\n  M168Log.h\n")
        s = sub(s, "  gEfiEventExitBootServicesGuid\n", "  gEfiEventExitBootServicesGuid\n  gEfiEventReadyToBootGuid\n")
    write(f"{emmc}/{n}", s)

p = f"{PDST}/dxe.fdf.inc"
write(p, read(p) + "".join(f"\n  INF {DST}/Drivers/{n}" for n in
      ("ButtonDxe/ButtonDxe.inf", "SprdEmmcDxe/SprdEmmcDxe.inf", "BootAndroid/BootAndroid.inf")) + "\n")
p = f"{PDST}/sc9863a.dsc"
write(p, read(p) + f"\n[Components.common]\n  {DST}/Drivers/ButtonDxe/ButtonDxe.inf\n"
      f"  {DST}/Drivers/SprdEmmcDxe/SprdEmmcDxe.inf\n  {DST}/Drivers/BootAndroid/BootAndroid.inf\n")

bm = "Platform/RenegadePkg/Library/PlatformBootManagerLib/PlatformBm.c"
s = read(bm)
if "a03c0de01682" not in s:
    mark = "&gUefiShellFileGuid, L\"UEFI Shell\", LOAD_OPTION_ACTIVE);"
    s = sub(s, mark, mark + """
  {
    STATIC EFI_GUID BootAndroid = {0x9a6b1c44, 0x2e1f, 0x4b7a,
      {0x8c, 0x35, 0xa0, 0x3c, 0x0d, 0xe0, 0x16, 0x82}};  // a03c0de01682
    PlatformRegisterFvBootOption(&BootAndroid, L"Linux (cache/boot)", LOAD_OPTION_ACTIVE);
  }""")
    write(bm, s)
print("порт m168 добавлен")
