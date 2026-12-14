#!/bin/bash
# guest_init.sh - chay trong may ao voi vai tro init (PID 1), do vm/run_in_vm.sh
# khoi dong qua tham so kernel init=/bin/bash. Chay scripts/run_tests.sh voi
# cac tham so trong vm/run.args, ghi ma thoat ra file roi tat may.
export PATH=/usr/sbin:/usr/bin:/sbin:/bin
export HOME=/root TERM=dumb LANG=C

mountpoint -q /proc || mount -t proc proc /proc
mountpoint -q /sys || mount -t sysfs sys /sys
mountpoint -q /dev || mount -t devtmpfs dev /dev
mount -t debugfs debugfs /sys/kernel/debug
mount -t tmpfs tmp /tmp
mount -t tmpfs run /run
ln -sf /proc/self/fd /dev/fd
ln -sf /proc/self/fd/0 /dev/stdin
ln -sf /proc/self/fd/1 /dev/stdout
ln -sf /proc/self/fd/2 /dev/stderr
hostname uetsys
echo 4 > /proc/sys/kernel/printk

cd /mnt
read -r -a ARGS < /mnt/vm/run.args
OUT=
for ((i = 0; i < ${#ARGS[@]}; i++)); do
	[ "${ARGS[$i]}" = -o ] && OUT=${ARGS[$((i + 1))]}
done

/bin/bash /mnt/scripts/run_tests.sh "${ARGS[@]}"
rc=$?
echo "$rc" > "$OUT/exitcode"
echo "run_tests.sh exit code: $rc"

sync
umount /mnt
echo o > /proc/sysrq-trigger
sleep 30
