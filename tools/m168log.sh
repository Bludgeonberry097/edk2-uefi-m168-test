#!/system/bin/sh
# Запуск на телефоне от root:
#   su -c 'sh /sdcard/m168log.sh init'     выбрать и пометить раздел под лог
#   su -c 'sh /sdcard/m168log.sh dump'     вытащить лог в /sdcard/m168log.txt
#   su -c 'sh /sdcard/m168log.sh report'   инфа по тачу/SPI для следующего шага
#   su -c 'sh /sdcard/m168log.sh off'      снять метку
B=/dev/block/by-name
OUT=/sdcard

marked() { [ "$(dd if=$B/$1 bs=8 count=1 2>/dev/null | tr -d '\000')" = "M168LOG1" ]; }
find_marked() { for p in debug pad pad2 sysdumpdb; do [ -e $B/$p ] && marked $p && echo $p && return; done; }

case "$1" in
init)
  P=$(find_marked); [ -n "$P" ] && { echo "уже помечен: $P"; exit 0; }
  for p in debug pad pad2 sysdumpdb; do
    [ -e $B/$p ] || continue
    SZ=$(blockdev --getsize64 $B/$p)
    [ "$SZ" -ge 4194304 ] || { echo "$p: мал ($SZ)"; continue; }
    NZ=$(dd if=$B/$p bs=1048576 count=3 2>/dev/null | tr -d '\000' | wc -c)
    [ "$NZ" -eq 0 ] || { echo "$p: не пустой ($NZ байт), не трогаю"; continue; }
    printf 'M168LOG1' | dd of=$B/$p conv=notrunc 2>/dev/null; sync
    echo "готово, лог будет в разделе $p"; exit 0
  done
  echo "пустого раздела нет. Ничего не записано, пришли этот вывод."; exit 1;;
dump)
  P=$(find_marked); [ -n "$P" ] || { echo "нет помеченного раздела"; exit 1; }
  dd if=$B/$P of=$OUT/m168log.bin bs=1048576 count=3 2>/dev/null
  { echo "===== UEFI (если было переполнение, начало в середине) ====="
    dd if=$OUT/m168log.bin bs=512 skip=2049 count=2047 2>/dev/null | tr -d '\000'
    echo; echo "===== RAMOOPS (прошлое ядро) ====="
    dd if=$OUT/m168log.bin bs=1048576 skip=2 count=1 2>/dev/null | tr -cd '\11\12\40-\176'
    echo; echo "===== LINUX initramfs ====="
    dd if=$B/$P bs=1048576 skip=3 count=1 2>/dev/null | tr -d '\000'
  } > $OUT/m168log.txt
  ls -l $OUT/m168log.txt $OUT/m168log.bin;;
report)
  { echo "== uname"; uname -a
    echo "== dmesg touch/spi"; dmesg | grep -iE 'cts|chipone|icnl|nvt|spi|touch|tpd'
    echo "== input"; cat /proc/bus/input/devices
    echo "== spi"; ls -l /sys/bus/spi/devices/ /sys/bus/spi/devices/*/driver
    echo "== firmware"; ls -lR /vendor/firmware
    echo "== gpio"; cat /sys/kernel/debug/gpio
    echo "== clk spi"; grep -i spi /sys/kernel/debug/clk/clk_summary
    echo "== partitions"; cat /proc/partitions
  } > $OUT/m168report.txt 2>&1
  ls -l $OUT/m168report.txt;;
off)
  P=$(find_marked); [ -n "$P" ] && dd if=/dev/zero of=$B/$P bs=8 count=1 conv=notrunc 2>/dev/null && echo "снято с $P";;
*) echo "init | dump | report | off";;
esac
