#!/bin/bash
# run_in_vm.sh - khoi dong may ao QEMU x86-64 (4 CPU, kernel 7.0.14-edu-dbg),
# chay toan bo bo test voi mot ban build cua module roi tat may ao.
#
#   ./vm/run_in_vm.sh <release|nolock|sleeplock|spinsleep> [tham so them cho run_tests.sh]
#
# Thu muc du an duoc chia se vao may ao qua virtio-9p (gan o /mnt). Dia rootfs
# mo voi -snapshot nen may ao khong ghi gi vao rootfs.img. Log nam o
# logs/<ban build>/ (test.log, dmesg.log, console.log, ...).
set -u
ROOT=$(cd "$(dirname "$0")/.." && pwd)
KERNEL=${KERNEL:-$HOME/kbuild/linux-7.0.14-dbg/arch/x86/boot/bzImage}
ROOTFS=${ROOTFS:-$HOME/rootfs.img}
SMP=${SMP:-4}
MEM=${MEM:-2048}
LIMIT=${LIMIT:-3600}
VARIANT=${1:-release}
shift || true

KO=build/$VARIANT/sbpipe.ko
[ -f "$ROOT/$KO" ] || { echo "chua co $KO, chay scripts/build.sh truoc"; exit 2; }

LOG=logs/$VARIANT
rm -rf "${ROOT:?}/$LOG"
mkdir -p "$ROOT/$LOG"
echo "-k /mnt/$KO -o /mnt/$LOG $*" > "$ROOT/vm/run.args"

INIT='mount -t proc proc /proc; mount -t 9p -o trans=virtio,version=9p2000.L,msize=262144 proj /mnt && exec /bin/bash /mnt/vm/guest_init.sh'
# no5lvl: voi -cpu max, kernel bat phan trang 5 muc va KASAN bao
# "wild-memory-access" o mot ngat luc boot (truoc khi nap sbpipe), lam lockdep
# tu tat. Tat phan trang 5 muc de lockdep con hoat dong suot qua trinh test.
APPEND="root=/dev/vda ro console=ttyS0 loglevel=4 panic=5 no5lvl init=/bin/bash -- -c \"$INIT\""

echo "QEMU: $SMP CPU, ${MEM} MB, kernel $KERNEL, module $KO"
timeout -s KILL "$LIMIT" qemu-system-x86_64 \
	-machine q35 -accel tcg,thread=multi -cpu max -smp "$SMP" -m "$MEM" \
	-kernel "$KERNEL" -append "$APPEND" \
	-drive file="$ROOTFS",format=raw,if=virtio -snapshot \
	-fsdev local,id=proj,path="$ROOT",security_model=none \
	-device virtio-9p-pci,fsdev=proj,mount_tag=proj \
	-nic none -nographic -no-reboot < /dev/null 2>&1 | tr -d '\r' | tee "$ROOT/$LOG/console.log"

if [ -f "$ROOT/$LOG/exitcode" ]; then
	rc=$(cat "$ROOT/$LOG/exitcode")
else
	echo "may ao khong ghi duoc ma thoat (treo hoac kernel panic?)"
	rc=3
fi
echo "[$VARIANT] run_tests.sh exit code = $rc"
exit "$rc"
