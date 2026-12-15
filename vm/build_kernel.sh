#!/bin/bash
# build_kernel.sh - build kernel x86-64 Linux 7.0 co bat cac tuy chon debug
# (vm/debug.config) de chay bo test trong QEMU.
#
#   ./vm/build_kernel.sh
#
# Bien moi truong:
#   KVER        phien ban kernel (mac dinh 7.0.14)
#   KDIR        thu muc build (mac dinh ~/kbuild/linux-$KVER-dbg)
#   BASECONFIG  cau hinh goc: cau hinh kernel cua Lab 1 (virtio, ext4, 9p...)
set -e
ROOT=$(cd "$(dirname "$0")/.." && pwd)
KVER=${KVER:-7.0.14}
KDIR=${KDIR:-$HOME/kbuild/linux-$KVER-dbg}
BASECONFIG=${BASECONFIG:-$HOME/linux-5.15.163/.config}
SRCDIR=$(dirname "$KDIR")/src
URL=https://cdn.kernel.org/pub/linux/kernel/v${KVER%%.*}.x

if [ ! -d "$KDIR" ]; then
	mkdir -p "$SRCDIR"
	cd "$SRCDIR"
	[ -f "linux-$KVER.tar.xz" ] || curl -fLO "$URL/linux-$KVER.tar.xz"
	curl -fsSL -o sha256sums.asc "$URL/sha256sums.asc"
	grep " linux-$KVER.tar.xz\$" sha256sums.asc | sha256sum -c -
	tar -xf "linux-$KVER.tar.xz"
	mv "linux-$KVER" "$KDIR"
fi

cd "$KDIR"
cp "$BASECONFIG" .config
make olddefconfig
./scripts/kconfig/merge_config.sh -m .config "$ROOT/vm/debug.config"
make olddefconfig
make -j"$(nproc)" bzImage modules_prepare
# Module.symvers cho modpost khi build module ngoai cay (module chi dung
# symbol cua vmlinux).
cp vmlinux.symvers Module.symvers
echo "kernel: $KDIR/arch/x86/boot/bzImage ($(cat include/config/kernel.release))"
