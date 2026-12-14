#!/bin/bash
# build.sh - build module sbpipe (ban chinh + 3 ban loi co chu dich) va cac
# chuong trinh test. Moi canh bao cua trinh bien dich deu bi coi la loi.
#
#   KDIR=<cay nguon kernel> ./scripts/build.sh
#
# Ket qua:  build/release/sbpipe.ko     ban nop
#           build/nolock/sbpipe.ko      bo khoa trong read()/write()
#           build/sleeplock/sbpipe.ko   ngu tren wait queue khi van giu mutex
#           build/spinsleep/sbpipe.ko   copy_*_user() trong khi giu spinlock
#           tests/bin/sbtest, tests/bin/sbstress
set -e
ROOT=$(cd "$(dirname "$0")/.." && pwd)
KDIR=${KDIR:-$HOME/kbuild/linux-5.15.163-dbg}
LOG=$ROOT/logs/build.log
mkdir -p "$ROOT/logs"

{
	echo "# build $(date '+%Y-%m-%d %H:%M:%S'), KDIR=$KDIR ($(cat "$KDIR/include/config/kernel.release"))"
	echo "# $(gcc --version | head -1)"
	for v in release nolock sleeplock spinsleep; do
		out=$ROOT/build/$v
		rm -rf "$out"
		mkdir -p "$out"
		cp "$ROOT/driver/sbpipe.c" "$ROOT/driver/Makefile" "$out/"
		bug=
		[ "$v" = release ] || bug=$v
		echo "## $v"
		make -C "$out" KDIR="$KDIR" BUG="$bug" W=1
	done
	echo "## tests"
	make -C "$ROOT/tests" clean all
} 2>&1 | tee "$LOG"
[ "${PIPESTATUS[0]}" -eq 0 ] || { echo "BUILD FAIL"; exit 1; }

if grep -qi 'warning' "$LOG"; then
	echo "BUILD FAIL: co canh bao, xem $LOG"
	exit 1
fi
ls -l "$ROOT"/build/*/sbpipe.ko "$ROOT"/tests/bin/*
echo "BUILD OK (khong co canh bao)"
