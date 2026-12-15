# sbpipe – character device dạng pipe

Bài tập lớn cuối kỳ môn Lập trình điều khiển thiết bị (2026, học kỳ 1).
Sinh viên: Phùng Văn Quang – 23020861.

`sbpipe` được phát triển từ driver `simplebuf` của Lab 5. Module tạo hai thiết bị
`/dev/sbpipe0` và `/dev/sbpipe1`, mỗi thiết bị là một ring buffer `capacity` byte
(mặc định 4096) có mutex và hai wait queue riêng. Nhiều tiến trình đọc/ghi cùng
lúc mà không mất byte, không đọc trùng và không trộn lẫn dữ liệu của các
`write()` ≤ 64 byte. Driver hỗ trợ đọc/ghi blocking, `O_NONBLOCK`, `poll()`, xử
lý tín hiệu (`-ERESTARTSYS`) và con trỏ user hỏng (`-EFAULT`).

## Cấu trúc thư mục

```
driver/sbpipe.c        mã nguồn driver
driver/Makefile        make [KDIR=...] [BUG=nolock|sleeplock|spinsleep]
tests/common.h         hàm dùng chung cho chương trình test
tests/sbtest.c         test chức năng TC02–TC13
tests/sbstress.c       stress test nhiều luồng, tự kiểm tra dữ liệu (TC15, TC16)
tests/TESTCASES.md     danh sách test case và bảng truy vết yêu cầu
scripts/build.sh       build module (bản chính + 3 bản lỗi có chủ đích) và test
scripts/run_tests.sh   chạy toàn bộ bộ test, theo dõi dmesg, exit 0 khi tất cả PASS
vm/debug.config        các tùy chọn debug bật thêm cho kernel
vm/build_kernel.sh     build kernel 5.15.163-edu-dbg
vm/run_in_vm.sh        khởi động QEMU, chạy run_tests.sh trong máy ảo rồi tắt máy
vm/guest_init.sh       script chạy với vai trò init trong máy ảo
logs/                  log của các lần chạy test (bản chính và các bản lỗi)
```

## Nền tảng

- Máy ảo Ubuntu x86-64, **Linux 7.0** (`uname -r` = `7.0.14-edu-dbg`), chạy bằng
  QEMU (`qemu-system-x86_64` 10.2, TCG đa luồng, `-smp 4`, 2 GB RAM), rootfs
  Ubuntu 24.04 tạo ở Lab 1.
- Kernel build từ linux-7.0.14 (kernel.org): cấu hình của Lab 1 cộng thêm
  `vm/debug.config` (PROVE_LOCKING, DEBUG_ATOMIC_SLEEP, DEBUG_MUTEXES,
  DEBUG_SPINLOCK, DETECT_HUNG_TASK, KASAN, KMEMLEAK).
- Máy host: WSL2 Ubuntu 26.04, gcc 14.3.
- Driver có kiểm tra phiên bản (`class_create`, `devnode`, `no_llseek`) nên vẫn
  build được trên kernel 5.15 của các bài Lab.

## Build

```bash
# 1. Kernel debug (một lần): tải linux-7.0.14, lấy .config của Lab 1 làm gốc
BASECONFIG=~/linux-5.15.163/.config ./vm/build_kernel.sh

# 2. Module + chương trình test; mọi cảnh báo đều làm build thất bại
KDIR=~/kbuild/linux-7.0.14-dbg ./scripts/build.sh
```

Build riêng module cho kernel đang chạy (ví dụ máy ảo Ubuntu có sẵn header):

```bash
make -C driver KDIR=/lib/modules/$(uname -r)/build
make -C tests
```

## Nạp và dùng thử

```bash
sudo insmod build/release/sbpipe.ko            # hoặc capacity=8192
ls -l /dev/sbpipe*
cat /dev/sbpipe0 &                             # reader ngủ chờ dữ liệu
echo hello > /dev/sbpipe0                      # reader in "hello"; writer đóng -> cat kết thúc
sudo rmmod sbpipe
```

## Chạy bộ test

Trong máy ảo (hoặc máy Linux bất kỳ có từ hai CPU), với quyền root:

```bash
sudo ./scripts/run_tests.sh                    # mặc định build/release/sbpipe.ko, stress 60 s
sudo ./scripts/run_tests.sh -k build/nolock/sbpipe.ko -t 30
```

Tùy chọn: `-k` module, `-t` thời gian stress TC15 (giây), `-p` thời gian stress
TC16, `-T` giới hạn thời gian mỗi test case, `-o` thư mục log. Script in kết quả
từng test case và bảng tổng kết, trả về 0 khi tất cả PASS. Log ghi vào
`logs/...`: `test.log`, `dmesg.log`, `dmesg-boot.log`, `stress-*.log`.

Từ máy host, chạy cả bộ test trong QEMU bằng một lệnh (không cần đăng nhập vào
máy ảo, thư mục dự án được chia sẻ qua virtio-9p):

```bash
./vm/run_in_vm.sh release            # bản nộp
./vm/run_in_vm.sh nolock             # bản bỏ khóa
./vm/run_in_vm.sh sleeplock          # bản ngủ khi giữ mutex
./vm/run_in_vm.sh spinsleep          # bản copy_to_user khi giữ spinlock
```

## Các bản lỗi có chủ đích

Dùng để chứng minh bộ test phát hiện được lỗi thật (build bằng `BUG=...`):

| BUG=      | Lỗi | Kết quả (Linux 7.0.14) | Test phát hiện |
|-----------|-----|------------------------|----------------|
| nolock    | bỏ mutex trong read()/write() | 17/19 | TC15, TC16: bản ghi bị đọc hai lần, hỏng, sai thứ tự; reader treo |
| sleeplock | ngủ trên wait queue khi vẫn giữ mutex | 11/19 | TC04, 05, 07, 08, 10, 13, 15 treo; TC05, TC18: `INFO: task ... blocked` |
| spinsleep | gọi copy_to_user/copy_from_user khi giữ spinlock | 15/19 | TC03, 10, 17, 18: `BUG: sleeping function called from invalid context` |

Bản nộp (`build/release`): 19/19 PASS. Log của mọi lần chạy nằm trong `logs/`.
