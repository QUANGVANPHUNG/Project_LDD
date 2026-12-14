#!/bin/bash
# build_kernel.sh - build kernel 5.15.163-edu-dbg (ban Lab 1 + cac tuy chon debug
# trong vm/debug.config). Dung mot clone rieng de khong dung vao cay nguon cua
# cac bai Lab.
#
#   KSRC=~/linux-5.15.163 ./vm/build_kernel.sh
set -e
ROOT=$(cd "$(dirname "$0")/.." && pwd)
KSRC=${KSRC:-$HOME/linux-5.15.163}
DST=${KDIR:-$HOME/kbuild/linux-5.15.163-dbg}

[ -d "$DST" ] || git clone -q "$KSRC" "$DST"
cd "$DST"
cp "$KSRC/.config" .config
./scripts/kconfig/merge_config.sh -m .config "$ROOT/vm/debug.config"
make olddefconfig
make -j"$(nproc)" bzImage modules_prepare
# Module.symvers cho modpost khi build module ngoai cay (module chi dung
# symbol cua vmlinux).
cp vmlinux.symvers Module.symvers
echo "kernel: $DST/arch/x86/boot/bzImage ($(cat include/config/kernel.release))"
