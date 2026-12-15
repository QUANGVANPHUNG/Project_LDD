#!/bin/bash
# SPDX-License-Identifier: GPL-2.0
#
# run_tests.sh - chay toan bo bo test cua sbpipe. Can quyen root.
#
#   sudo ./scripts/run_tests.sh [-k sbpipe.ko] [-t giay] [-p giay] [-T giay] [-o thu_muc_log]
#
#   -k  module can kiem tra (mac dinh driver/sbpipe.ko)
#   -t  thoi gian stress test chan TC15 (mac dinh 60 giay)
#   -p  thoi gian stress test poll TC16 (mac dinh 20 giay)
#   -T  thoi gian toi da cho moi test case (mac dinh 90 giay)
#   -o  thu muc luu log (mac dinh logs/run-<thoi gian>)
#
# Tra ve 0 khi moi test case deu PASS. dmesg duoc theo doi suot qua trinh:
# Oops, BUG, WARNING hay canh bao cua kernel debug (lockdep, KASAN, hung task,
# sleeping in atomic...) xuat hien trong luc chay test case nao thi test case
# do bi tinh la FAIL.

set -u
ROOT=$(cd "$(dirname "$0")/.." && pwd)
BIN=$ROOT/tests/bin
KO=$ROOT/build/release/sbpipe.ko
[ -f "$KO" ] || KO=$ROOT/driver/sbpipe.ko
STRESS=60
POLLSTRESS=20
TC_TIMEOUT=90
LOGDIR=

while getopts "k:t:p:T:o:" opt; do
	case $opt in
	k) KO=$OPTARG ;;
	t) STRESS=$OPTARG ;;
	p) POLLSTRESS=$OPTARG ;;
	T) TC_TIMEOUT=$OPTARG ;;
	o) LOGDIR=$OPTARG ;;
	*) echo "dung: $0 [-k sbpipe.ko] [-t giay] [-p giay] [-T giay] [-o thu_muc_log]"; exit 2 ;;
	esac
done

[ "$(id -u)" -eq 0 ] || { echo "can chay voi quyen root (sudo)"; exit 2; }
[ -f "$KO" ] || { echo "khong tim thay module $KO"; exit 2; }
[ -x "$BIN/sbtest" ] && [ -x "$BIN/sbstress" ] || { echo "chua build tests/ (make -C tests)"; exit 2; }

[ -n "$LOGDIR" ] || LOGDIR=$ROOT/logs/run-$(date +%Y%m%d-%H%M%S)
mkdir -p "$LOGDIR"

# Mau dmesg bi coi la loi.
BAD='Oops|BUG:|WARNING:|Call Trace|general protection|kernel BUG|INFO: task .* blocked|possible circular locking|possible recursive locking|inconsistent lock state|lock held when returning|scheduling while atomic|sleeping function called from invalid context|do not call blocking ops|soft lockup|hard LOCKUP|self-detected stall|KASAN|UBSAN|list_add corruption|list_del corruption|refcount_t:|suspected memory leak'

IDS=()
DESCS=()
RESULTS=()
OK=0

check() {	# check "bieu thuc" "mo ta"
	if eval "$1"; then
		echo "  ok   $2"
	else
		echo "  FAIL $2"
		OK=1
	fi
}

dump_tasks() {	# in trang thai, wchan va kernel stack moi thread trong nhom tien trinh $1
	local p t s f g
	for p in /proc/[0-9]*; do
		s=$(cat "$p/stat" 2> /dev/null) || continue
		read -r -a f <<< "${s##*) }"
		[ "${f[2]}" = "$1" ] || continue
		for t in "$p"/task/*; do
			s=$(cat "$t/stat" 2> /dev/null) || continue
			read -r -a g <<< "${s##*) }"
			echo "    pid ${p##*/} tid ${t##*/} ($(cat "$t/comm")) state=${g[0]} wchan=$(cat "$t/wchan")"
			sed 's/^/      /' "$t/stack" 2> /dev/null
		done
	done
}

wait_limited() {	# wait_limited pid giay: cho toi da "giay"; qua han thi in stack roi kill ca nhom
	local pid=$1 lim=$(($2 * 5)) i=0
	while kill -0 "$pid" 2> /dev/null && [ $i -lt $lim ]; do
		sleep 0.2
		i=$((i + 1))
	done
	if kill -0 "$pid" 2> /dev/null; then
		echo "  !! qua $2 s chua ket thuc (nghi bi treo). Trang thai cac thread:"
		dump_tasks "$pid"
		kill -9 -- -"$pid" 2> /dev/null
		wait "$pid" 2> /dev/null
		return 137
	fi
	wait "$pid"
}

run_tc() {	# run_tc ID "mo ta" lenh [tham so...]
	local id=$1 desc=$2 n0 rc res bad pid
	shift 2
	echo
	echo "================ $id: $desc ================"
	n0=$(dmesg | wc -l)
	OK=0
	if declare -F "$1" > /dev/null; then
		"$@"
		rc=$?
	else
		# Nhom tien trinh rieng de kill duoc ca tien trinh con (TC10).
		setsid "$@" &
		pid=$!
		wait_limited "$pid" "$TC_TIMEOUT"
		rc=$?
	fi
	sleep 1
	bad=$(dmesg | tail -n +$((n0 + 1)) | grep -E "$BAD")
	if [ -n "$bad" ]; then
		echo "[$id] dmesg xuat hien canh bao trong luc chay test:"
		echo "$bad" | head -20 | sed 's/^/    | /'
		rc=1
	fi
	if [ $rc -eq 0 ]; then res=PASS; else res=FAIL; fi
	echo "[$id] => $res"
	IDS+=("$id")
	DESCS+=("$desc")
	RESULTS+=("$res")
}

# ------------------------------------------------------------------ #
tc00() {
	local n
	n=$(nproc)
	echo "  uname -r : $(uname -r)"
	echo "  CPU      : $n x $(awk -F': ' '/model name/{print $2; exit}' /proc/cpuinfo)"
	echo "  RAM      : $(awk '/MemTotal/{print $2 " kB"}' /proc/meminfo)"
	echo "  OS       : $(. /etc/os-release; echo "$PRETTY_NAME")"
	echo "  cmdline  : $(cat /proc/cmdline)"
	check '[ "$n" -ge 2 ]' "may ao co $n CPU (khong kiem thu tren may mot CPU)"
	# Kernel phai "sach" truoc khi nap sbpipe: neu luc boot da co canh bao thi
	# lockdep tu tat va cac test ve khoa khong con y nghia.
	check '! grep -qE "$BAD" "$LOGDIR/dmesg-boot.log"' "dmesg luc boot khong co canh bao (truoc khi nap sbpipe)"
	check '[ "$(awk -F: "/debug_locks/{gsub(/ /,\"\",\$2); print \$2}" /proc/lockdep_stats)" = 1 ]' \
		"lockdep dang hoat dong truoc khi test (debug_locks = 1)"
	return $OK
}

tc01() {
	local maj min0 min1 pmaj
	insmod "$KO" || { echo "  FAIL insmod $KO"; return 1; }
	echo "  insmod $KO"
	dmesg | grep 'sbpipe:' | tail -n 2 | sed 's/^/    | /'
	ls -l /dev/sbpipe0 /dev/sbpipe1 2>&1 | sed 's/^/    /'
	check '[ -c /dev/sbpipe0 ] && [ -c /dev/sbpipe1 ]' "/dev/sbpipe0 va /dev/sbpipe1 duoc tao tu dong, la character device"
	maj=$((16#$(stat -c %t /dev/sbpipe0)))
	min0=$((16#$(stat -c %T /dev/sbpipe0)))
	min1=$((16#$(stat -c %T /dev/sbpipe1)))
	check '[ "$((16#$(stat -c %t /dev/sbpipe1)))" = "$maj" ] && [ $min0 -eq 0 ] && [ $min1 -eq 1 ]' \
		"cung major $maj, minor lan luot $min0 va $min1"
	pmaj=$(awk '$2=="sbpipe"{print $1}' /proc/devices)
	check '[ "$pmaj" = "$maj" ]' "/proc/devices: \"$pmaj sbpipe\""
	check '{ [ $maj -ge 234 ] && [ $maj -le 254 ]; } || { [ $maj -ge 384 ] && [ $maj -le 511 ]; }' \
		"major $maj nam trong vung cap phat dong (234-254, 384-511)"
	check '[ "$(cat /sys/class/sbpipe/sbpipe0/dev)" = "$maj:0" ] && [ "$(cat /sys/class/sbpipe/sbpipe1/dev)" = "$maj:1" ]' \
		"class sbpipe trong sysfs: sbpipe0 -> $(cat /sys/class/sbpipe/sbpipe0/dev), sbpipe1 -> $(cat /sys/class/sbpipe/sbpipe1/dev)"
	check '[ "$(cat /sys/module/sbpipe/parameters/capacity)" = 4096 ]' \
		"tham so capacity mac dinh = $(cat /sys/module/sbpipe/parameters/capacity)"
	return $OK
}

tc14() {
	local out rc leaks
	[ -w /sys/kernel/debug/kmemleak ] && echo clear > /sys/kernel/debug/kmemleak
	exec 7< /dev/sbpipe0
	out=$(rmmod sbpipe 2>&1)
	rc=$?
	check '[ $rc -ne 0 ]' "rmmod khi /dev/sbpipe0 con mo bi tu choi: \"$out\""
	check 'grep -q "^sbpipe " /proc/modules' \
		"module van nap, so tham chieu = $(awk '$1=="sbpipe"{print $3}' /proc/modules)"
	exec 7<&-
	timeout 30 rmmod sbpipe
	rc=$?
	check '[ $rc -eq 0 ]' "dong file roi rmmod sbpipe thanh cong"
	check '[ ! -e /dev/sbpipe0 ] && [ ! -e /dev/sbpipe1 ]' "khong con /dev/sbpipe0, /dev/sbpipe1"
	check '[ ! -e /sys/class/sbpipe ]' "khong con /sys/class/sbpipe"
	check '! grep -qw sbpipe /proc/devices' "khong con dong sbpipe trong /proc/devices (da tra so hieu)"
	check '[ ! -e /sys/module/sbpipe ]' "khong con /sys/module/sbpipe"
	if [ -w /sys/kernel/debug/kmemleak ]; then
		sleep 6
		echo scan > /sys/kernel/debug/kmemleak
		echo scan > /sys/kernel/debug/kmemleak
		leaks=$(grep -c 'unreferenced object' /sys/kernel/debug/kmemleak)
		check '[ "$leaks" -eq 0 ]' "kmemleak: $leaks vung nho bi ro ri sau khi go module"
		[ "$leaks" -eq 0 ] || head -40 /sys/kernel/debug/kmemleak | sed 's/^/    | /'
	fi

	out=$(insmod "$KO" capacity=10 2>&1)
	rc=$?
	check '[ $rc -ne 0 ]' "insmod capacity=10 (< 64) bi tu choi: \"$out\""
	check '[ ! -e /dev/sbpipe0 ] && [ ! -e /sys/class/sbpipe ] && ! grep -qw sbpipe /proc/devices && [ ! -e /sys/module/sbpipe ]' \
		"nap that bai khong de lai node, class hay so hieu"

	insmod "$KO" capacity=128
	check '[ $? -eq 0 ]' "insmod capacity=128"
	"$BIN/sbtest" capcheck 128 || OK=1
	timeout 30 rmmod sbpipe
	check '[ $? -eq 0 ]' "rmmod"
	insmod "$KO"
	check '[ $? -eq 0 ] && [ -c /dev/sbpipe0 ]' "nap lai voi capacity mac dinh cho cac test sau"
	return $OK
}

tc15() {
	local p0 p1 r0 r1
	setsid "$BIN/sbstress" -d /dev/sbpipe0 -w 4 -r 4 -s 64 -t "$STRESS" > "$LOGDIR/stress-sbpipe0.log" 2>&1 &
	p0=$!
	setsid "$BIN/sbstress" -d /dev/sbpipe1 -w 4 -r 4 -s 16 -t "$STRESS" > "$LOGDIR/stress-sbpipe1.log" 2>&1 &
	p1=$!
	wait_limited $p0 $((STRESS + 60))
	r0=$?
	wait_limited $p1 30
	r1=$?
	sed 's/^/  [sbpipe0] /' "$LOGDIR/stress-sbpipe0.log"
	sed 's/^/  [sbpipe1] /' "$LOGDIR/stress-sbpipe1.log"
	check '[ $r0 -eq 0 ]' "sbpipe0: 4 luong ghi + 4 luong doc, ban ghi 64 byte, ${STRESS}s"
	check '[ $r1 -eq 0 ]' "sbpipe1: 4 luong ghi + 4 luong doc, ban ghi 16 byte, ${STRESS}s (chay song song)"
	return $OK
}

tc17() {
	local opt dl
	for opt in CONFIG_SMP CONFIG_PROVE_LOCKING CONFIG_DEBUG_ATOMIC_SLEEP CONFIG_DEBUG_MUTEXES \
		   CONFIG_DEBUG_SPINLOCK CONFIG_DETECT_HUNG_TASK CONFIG_KASAN; do
		check 'zcat /proc/config.gz | grep -q "^$opt=y"' "kernel bat $opt"
	done
	dl=$(awk -F: '/debug_locks/{gsub(/ /, "", $2); print $2}' /proc/lockdep_stats 2> /dev/null)
	check '[ "$dl" = 1 ]' "lockdep van hoat dong sau toan bo test: debug_locks = $dl (chua phat hien vi pham)"
	check 'grep -qE "&dev->(readq|writeq)" /proc/lockdep' "lockdep da theo doi cac khoa cua sbpipe:"
	grep -E '&dev->(lock|readq|writeq)$' /proc/lockdep | sed 's/^/    | /'
	echo "  hung_task_timeout_secs = $(cat /proc/sys/kernel/hung_task_timeout_secs)"
	return $OK
}

tc18() {
	local bad
	timeout 30 rmmod sbpipe
	check '[ $? -eq 0 ] && [ ! -e /dev/sbpipe0 ] && [ ! -e /sys/class/sbpipe ]' "go module lan cuoi sach se"
	sleep 1
	dmesg > "$LOGDIR/dmesg.log"
	bad=$(grep -E "$BAD" "$LOGDIR/dmesg.log")
	check '[ -z "$bad" ]' "toan bo dmesg trong qua trinh test ($(wc -l < "$LOGDIR/dmesg.log") dong) khong co Oops/BUG/WARNING"
	[ -z "$bad" ] || echo "$bad" | head -20 | sed 's/^/    | /'
	echo "  cac dong dmesg cua sbpipe:"
	grep 'sbpipe' "$LOGDIR/dmesg.log" | sed 's/^/    | /'
	return $OK
}

# ------------------------------------------------------------------ #
main() {
echo "sbpipe test suite - $(date '+%Y-%m-%d %H:%M:%S')"
echo "module : $KO"
echo "log    : $LOGDIR"

# Tat quet tu dong cua kmemleak (chi quet thu cong o TC14) va xoa dmesg cu.
[ -w /sys/kernel/debug/kmemleak ] && echo scan=off > /sys/kernel/debug/kmemleak
lsmod | grep -q '^sbpipe ' && rmmod sbpipe
dmesg > "$LOGDIR/dmesg-boot.log"
dmesg -C

run_tc TC00 "Moi truong kiem thu (nhieu CPU)"                         tc00
run_tc TC01 "Nap module: 2 thiet bi, major dong, cdev/class/device"     tc01
run_tc TC02 "Thiet bi luong: lseek/pread/pwrite -> ESPIPE"             "$BIN/sbtest" tc02
run_tc TC03 "read() co du lieu: FIFO, toi da so byte yeu cau"          "$BIN/sbtest" tc03
run_tc TC04 "read() rong, con writer: ngu den khi co du lieu"          "$BIN/sbtest" tc04
run_tc TC05 "read() rong, khong con writer: tra ve 0"                  "$BIN/sbtest" tc05
run_tc TC06 "write() con cho: luu nhieu nhat, tra ve so byte da luu"   "$BIN/sbtest" tc06
run_tc TC07 "write() khi day: ngu den khi co cho trong"                "$BIN/sbtest" tc07
run_tc TC08 "write() <= 64 byte: nguyen tu, khong ghi mot phan"        "$BIN/sbtest" tc08
run_tc TC09 "O_NONBLOCK: -EAGAIN thay vi ngu"                          "$BIN/sbtest" tc09
run_tc TC10 "Tin hieu khi dang ngu: -ERESTARTSYS"                      "$BIN/sbtest" tc10
run_tc TC11 "Con tro user khong hop le: -EFAULT, buffer khong doi"     "$BIN/sbtest" tc11
run_tc TC12 "poll(): POLLIN khi co du lieu, POLLOUT khi con cho"       "$BIN/sbtest" tc12
run_tc TC13 "Hai thiet bi doc lap (buffer, lock, wait queue rieng)"   "$BIN/sbtest" tc13
run_tc TC14 "rmmod khi con file mo; go module sach; tham so capacity"  tc14
run_tc TC15 "Stress 4 ghi + 4 doc tren moi thiet bi, ${STRESS}s"       tc15
run_tc TC16 "Stress O_NONBLOCK + poll(), 4 ghi + 4 doc, ${POLLSTRESS}s" \
	"$BIN/sbstress" -d /dev/sbpipe0 -w 4 -r 4 -s 32 -t "$POLLSTRESS" -n
run_tc TC17 "Kiem tra khoa bang lockdep / DEBUG_ATOMIC_SLEEP"         tc17
run_tc TC18 "dmesg sach trong toan bo qua trinh; go module lan cuoi"   tc18

echo
echo "======================== TONG KET ========================"
pass=0
for i in "${!IDS[@]}"; do
	printf "  %-5s %-5s %s\n" "${IDS[$i]}" "${RESULTS[$i]}" "${DESCS[$i]}"
	[ "${RESULTS[$i]}" = PASS ] && pass=$((pass + 1))
done
echo "  Ket qua: $pass/${#IDS[@]} test case PASS"
[ "$pass" -eq "${#IDS[@]}" ]
}

main 2>&1 | tee "$LOGDIR/test.log"
exit "${PIPESTATUS[0]}"
