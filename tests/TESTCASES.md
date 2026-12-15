# Danh sách test case của sbpipe

Mọi test case được chạy bằng một lệnh duy nhất `scripts/run_tests.sh` (cần root).
Script lưu số dòng dmesg trước mỗi test case; sau khi test case kết thúc, nếu
phần dmesg mới có Oops, BUG, WARNING, Call Trace, cảnh báo của lockdep, KASAN,
hung task, "sleeping function called from invalid context", "scheduling while
atomic" hay rò rỉ bộ nhớ (kmemleak) thì test case đó bị tính là **FAIL** dù
chương trình test có báo đạt hay không (yêu cầu C3). Mỗi test case còn bị giới
hạn thời gian (mặc định 90 s); quá thời gian bị `kill -9` và tính là FAIL (bắt
lỗi treo/deadlock).

Chương trình test: `tests/sbtest.c` (TC02–TC13, `capcheck`), `tests/sbstress.c`
(TC15, TC16), phần còn lại viết bằng shell trong `scripts/run_tests.sh`.
Trước và sau mỗi test case của `sbtest`, cả hai thiết bị được đọc cạn để test
case sau bắt đầu từ buffer rỗng.

Ký hiệu cột "Yêu cầu": R1–R11 là các dòng của bảng hành vi bắt buộc, C1–C3 là
các yêu cầu tính đúng đắn, S1–S4 là bốn ý của phần cấu trúc trong đặc tả
(S1: một module sbpipe.ko; S2: tạo tự động /dev/sbpipe0, /dev/sbpipe1 với major
động, cdev, class, device; S3: mỗi thiết bị có ring buffer `capacity` byte,
lock và wait queue riêng; S4: thiết bị luồng, lseek() trả về ESPIPE).

---

## TC00 – Môi trường kiểm thử

| | |
|---|---|
| **Yêu cầu** | Nền tảng: không kiểm thử trên máy ảo một CPU |
| **Điều kiện đầu** | Máy ảo đã khởi động, chạy với quyền root |
| **Các bước** | In `uname -r`, số CPU (`nproc`), RAM, phiên bản OS, cmdline của kernel |
| **Kết quả mong đợi** | `nproc` ≥ 2 |
| **Tiêu chí đạt** | `nproc` ≥ 2, ngược lại FAIL |

## TC01 – Nạp module, tạo thiết bị

| | |
|---|---|
| **Yêu cầu** | S1, S2, S3 (capacity mặc định 4096) |
| **Điều kiện đầu** | Module chưa nạp |
| **Các bước** | 1. `insmod sbpipe.ko` không tham số. 2. Kiểm tra `/dev/sbpipe0`, `/dev/sbpipe1`. 3. So major/minor với `/proc/devices` và `/sys/class/sbpipe/sbpipe*/dev`. 4. Đọc `/sys/module/sbpipe/parameters/capacity` |
| **Kết quả mong đợi** | Hai node là character device, cùng major, minor 0 và 1; major nằm trong vùng cấp phát động (234–254 hoặc 384–511); class `sbpipe` có hai device; capacity = 4096 |
| **Tiêu chí đạt** | Tất cả các điều kiện trên đúng |

## TC02 – Thiết bị luồng

| | |
|---|---|
| **Yêu cầu** | S4 |
| **Điều kiện đầu** | Module đã nạp, buffer rỗng |
| **Các bước** | Mở `/dev/sbpipe0` (O_RDWR, O_NONBLOCK); gọi `lseek` với SEEK_SET, SEEK_CUR, SEEK_END; gọi `pwrite(fd, buf, 1, 0)`, `pread(fd, buf, 1, 0)`; cuối cùng `read()` một byte |
| **Kết quả mong đợi** | Cả 5 lời gọi trả về -1, errno = ESPIPE; `read()` cuối trả về EAGAIN (pwrite không ghi gì vào buffer) |
| **Tiêu chí đạt** | Đúng giá trị trả về và errno ở cả 6 lời gọi |

## TC03 – read() khi có dữ liệu

| | |
|---|---|
| **Yêu cầu** | R1 |
| **Điều kiện đầu** | Buffer rỗng; một fd ghi, một fd đọc O_NONBLOCK |
| **Các bước** | 1. Ghi "ABCDEFGHIJ". 2. `read(4)`. 3. `read(100)`. 4. `read(1)`. 5. Đẩy 3·capacity + 123 byte mẫu qua thiết bị: ghi từng đoạn 997 byte (non-blocking), đọc xen kẽ với kích thước thay đổi 1..613 byte, để head/tail vòng qua cuối ring buffer nhiều lần |
| **Kết quả mong đợi** | Bước 2 nhận "ABCD"; bước 3 trả về 6 và nhận "EFGHIJ" (không vượt quá số byte có); bước 4 trả về EAGAIN vì byte đã đọc đã bị xóa; bước 5 đọc lại đúng từng byte theo thứ tự |
| **Tiêu chí đạt** | So sánh từng byte, số byte sai = 0 |

## TC04 – read() khi rỗng, còn writer: ngủ

| | |
|---|---|
| **Yêu cầu** | R2 |
| **Điều kiện đầu** | Buffer rỗng, có một fd mở để ghi |
| **Các bước** | 1. Một thread gọi `read()` blocking. 2. Sau 500 ms đọc trạng thái thread trong `/proc/self/task/<tid>/stat` và `wchan`. 3. Thread chính ghi "wakeup". 4. Chờ thread tối đa 5 s |
| **Kết quả mong đợi** | Ở bước 2 `read()` chưa trả về, thread ở trạng thái S (ngủ); sau bước 3 `read()` trả về 6 và nhận "wakeup" |
| **Tiêu chí đạt** | Trạng thái S ở bước 2, `read()` = 6 đúng nội dung trong vòng 5 s |

## TC05 – read() khi rỗng, không còn writer: trả về 0

| | |
|---|---|
| **Yêu cầu** | R3 |
| **Điều kiện đầu** | Buffer rỗng, không có fd ghi nào |
| **Các bước** | 1. `read()` blocking khi không có writer. 2. Mở một writer, cho reader ngủ, đóng writer. 3. Mở hai writer, reader ngủ, đóng một writer, rồi đóng writer còn lại. 4. Ghi "XY", đóng writer, `read()` hai lần |
| **Kết quả mong đợi** | 1: trả về 0 ngay. 2: reader đang ngủ được đánh thức và trả về 0. 3: đóng writer thứ nhất reader vẫn ngủ, đóng writer cuối reader trả về 0. 4: lần đầu trả "XY" (dữ liệu còn lại được đọc trước), lần sau trả 0 |
| **Tiêu chí đạt** | Tất cả các giá trị trả về đúng như trên trong thời hạn 3 s |

## TC06 – write() khi còn chỗ trống

| | |
|---|---|
| **Yêu cầu** | R4 |
| **Điều kiện đầu** | Buffer rỗng, fd ghi blocking |
| **Các bước** | 1. `write(1000)`. 2. Ghi thêm để buffer chỉ còn 100 byte trống. 3. `write(300)` trên fd blocking, đo thời gian. 4. Đọc cạn và so sánh |
| **Kết quả mong đợi** | 1 trả về 1000; 3 trả về 100 ngay lập tức (< 1 s, không ngủ); dữ liệu đọc lại đúng capacity byte, đúng thứ tự |
| **Tiêu chí đạt** | Các giá trị trên và so sánh nội dung đúng |

## TC07 – write() khi đầy: ngủ

| | |
|---|---|
| **Yêu cầu** | R5 |
| **Điều kiện đầu** | Buffer đầy (capacity byte) |
| **Các bước** | 1. Một thread gọi `write(100)` blocking. 2. Sau 500 ms kiểm tra trạng thái. 3. Đọc 30 byte. 4. Lặp lại với `write(10)` và đọc 10 byte. 5. Đọc cạn và so sánh |
| **Kết quả mong đợi** | Writer ở trạng thái S cho tới khi reader đọc; sau khi đọc 30 byte writer trả về 30 (lưu vừa đủ chỗ trống); `write(10)` trả về 10 sau khi đọc 10 byte; nội dung cuối = dữ liệu cũ + 30 byte đầu của khối 100 + "0123456789" |
| **Tiêu chí đạt** | Trạng thái S, giá trị trả về và nội dung đúng |

## TC08 – write() ≤ 64 byte được lưu nguyên vẹn

| | |
|---|---|
| **Yêu cầu** | R6 |
| **Điều kiện đầu** | Buffer còn 30 byte trống |
| **Các bước** | (a) fd non-blocking: `write(64)`, `write(31)`, `write(65)`. (b) fd blocking, còn 30 byte trống: thread gọi `write(64)` gồm 64 byte 'Z'; đọc 20 byte (còn 50 trống); đọc thêm 20 byte (còn 70 trống). (c) Còn đúng 64 byte trống: `write(64)` |
| **Kết quả mong đợi** | (a) `write(64)` và `write(31)` trả EAGAIN, không ghi một phần; `write(65)` trả 30 (khối > 64 byte được ghi một phần). (b) writer vẫn ngủ khi còn 50 byte trống, chỉ trả về 64 khi đủ 70 byte trống; 64 byte 'Z' nằm liền nhau ở cuối. (c) trả về 64 |
| **Tiêu chí đạt** | Đúng các giá trị trả về và vị trí khối 'Z'. Tính không xen kẽ khi nhiều writer chạy đồng thời được kiểm tra thêm trong TC15/TC16 |

## TC09 – O_NONBLOCK

| | |
|---|---|
| **Yêu cầu** | R7 |
| **Điều kiện đầu** | Buffer rỗng, có writer |
| **Các bước** | 1. `read()` non-blocking khi rỗng, đo thời gian. 2. Làm đầy buffer, `write(1)`, `write(100)` non-blocking. 3. Bật O_NONBLOCK bằng `fcntl()` trên fd đang blocking rồi `write(1)`. 4. Đọc cạn. 5. Đóng hết writer, `read()` non-blocking |
| **Kết quả mong đợi** | 1–3: -1, errno = EAGAIN, trả về ngay (< 200 ms); 4: dữ liệu không đổi (capacity byte); 5: trả về 0 (hết file, không phải EAGAIN) |
| **Tiêu chí đạt** | Đúng giá trị trả về và errno |

## TC10 – Tín hiệu khi đang ngủ

| | |
|---|---|
| **Yêu cầu** | R8 |
| **Điều kiện đầu** | Tiến trình con ngủ trong `read()` (buffer rỗng) hoặc `write(64)` (buffer đầy) |
| **Các bước** | Mỗi trường hợp chạy hai lần: handler SIGUSR1 không có SA_RESTART và có SA_RESTART. Cha gửi SIGUSR1 cho con. Với SA_RESTART, sau đó cha ghi "DATA" (hoặc đọc 64 byte) |
| **Kết quả mong đợi** | Không SA_RESTART: lời gọi trả về -1, errno = EINTR, buffer không đổi. Có SA_RESTART: sau tín hiệu tiến trình con quay lại ngủ (kernel tự gọi lại read/write) và hoàn thành khi có dữ liệu/chỗ trống. Chỉ khi driver trả về -ERESTARTSYS thì kernel mới tự gọi lại được, nên trường hợp này chứng minh mã lỗi là -ERESTARTSYS |
| **Tiêu chí đạt** | Mã thoát của tiến trình con = 0 ở cả 4 trường hợp, trạng thái S đúng lúc, nội dung buffer đúng |

## TC11 – Con trỏ user không hợp lệ

| | |
|---|---|
| **Yêu cầu** | R9 |
| **Điều kiện đầu** | Buffer chứa "HELLO" |
| **Các bước** | 1. `write()` với con trỏ 0x1, NULL, vùng nhớ 10 byte hợp lệ + phần sau không ánh xạ (40 và 200 byte). 2. Ghi 64 byte, `read()` vào 0x1, NULL, vùng 10 byte hợp lệ + 54 byte hỏng. 3. Quét mọi vị trí head/tail 0..capacity-1: `write(40)` từ vùng [10 byte hợp lệ \| hỏng] và `read(40)` vào vùng [20 byte hợp lệ \| hỏng], để có trường hợp đoạn chép đầu (tới cuối ring) hợp lệ còn đoạn thứ hai (đầu ring) hỏng |
| **Kết quả mong đợi** | Mọi lời gọi trả về -1, errno = EFAULT; sau bước 1 buffer vẫn chỉ có "HELLO"; sau bước 2 64 byte vẫn còn nguyên; ở mọi vị trí của bước 3 không lưu thêm và không mất byte nào |
| **Tiêu chí đạt** | Số lỗi = 0 ở mọi bước |

## TC12 – poll()

| | |
|---|---|
| **Yêu cầu** | R10 |
| **Điều kiện đầu** | Buffer rỗng, có writer |
| **Các bước** | 1. `poll(timeout = 0)` khi rỗng, có 10 byte, đầy. 2. Khi đầy: thread gọi `poll(POLLOUT)` blocking, đọc 1 byte. 3. Khi rỗng: thread gọi `poll(POLLIN)` blocking, ghi 1 byte. 4. Rỗng và không còn writer |
| **Kết quả mong đợi** | 1: rỗng → chỉ POLLOUT; có dữ liệu → POLLIN và POLLOUT; đầy → chỉ POLLIN. 2, 3: poll đang chờ được đánh thức với đúng sự kiện. 4: POLLHUP, không POLLIN |
| **Tiêu chí đạt** | Đúng revents ở mọi bước, poll thức dậy trong 3 s |

## TC13 – Hai thiết bị độc lập

| | |
|---|---|
| **Yêu cầu** | S3 |
| **Điều kiện đầu** | Cả hai thiết bị rỗng |
| **Các bước** | 1. Ghi capacity+1 byte vào sbpipe0. 2. Kiểm tra sbpipe1 vẫn rỗng, ghi capacity+1 byte vào sbpipe1. 3. Đọc lại cả hai. 4. Reader ngủ trên sbpipe1; ghi vào sbpipe0; rồi ghi vào sbpipe1 |
| **Kết quả mong đợi** | Mỗi thiết bị nhận đúng capacity byte và trả lại đúng dữ liệu của mình; reader của sbpipe1 không bị đánh thức bởi sbpipe0, chỉ thức dậy khi sbpipe1 có dữ liệu; "dev0" vẫn nằm ở sbpipe0 |
| **Tiêu chí đạt** | Đúng số byte, nội dung và thời điểm thức dậy |

## TC14 – Gỡ module

| | |
|---|---|
| **Yêu cầu** | R11, S3 (tham số capacity) |
| **Điều kiện đầu** | Module đã nạp |
| **Các bước** | 1. Shell mở `/dev/sbpipe0` (`exec 7<`), chạy `rmmod sbpipe`. 2. Đóng fd, `rmmod sbpipe`. 3. Kiểm tra `/dev`, `/sys/class/sbpipe`, `/proc/devices`, `/sys/module/sbpipe`; quét kmemleak. 4. `insmod capacity=10`. 5. `insmod capacity=128`, `sbtest capcheck 128`, gỡ và nạp lại mặc định |
| **Kết quả mong đợi** | 1: rmmod bị từ chối (module đang được dùng). 2: thành công. 3: không còn node, class, số hiệu thiết bị, thư mục module; kmemleak không báo rò rỉ. 4: bị từ chối và không để lại gì. 5: mỗi thiết bị chứa đúng 128 byte |
| **Tiêu chí đạt** | Tất cả các điều kiện trên |

## TC15 – Stress test đồng thời

| | |
|---|---|
| **Yêu cầu** | C1, R6 (khi nhiều writer), C2, S3 |
| **Điều kiện đầu** | Module đã nạp, hai thiết bị rỗng |
| **Các bước** | Chạy song song hai tiến trình `sbstress`, mỗi tiến trình 4 thread ghi + 4 thread đọc trong 60 s: sbpipe0 với bản ghi 64 byte, sbpipe1 với bản ghi 16 byte. Mỗi bản ghi = magic, id writer, số thứ tự, dữ liệu sinh từ (id, số thứ tự), checksum Fletcher-16; mỗi bản ghi được ghi bằng một lời gọi `write()`. Reader đọc k bản ghi một lần (k = 1..8), kiểm tra checksum, đánh dấu (id, số thứ tự) vào bitmap bằng phép test-and-set nguyên tử. Hết giờ writer đóng fd, reader đọc tới khi `read()` = 0 |
| **Kết quả mong đợi** | Mỗi bản ghi đã ghi được đọc đúng một lần: mất = 0, đọc hai lần = 0, bản ghi hỏng/trộn lẫn = 0, sai thứ tự trong cùng writer = 0, mỗi lần đọc chứa số nguyên bản ghi, mọi thread kết thúc (không treo) |
| **Tiêu chí đạt** | `sbstress` in `=> PASS` và thoát 0 cho cả hai thiết bị |

## TC16 – Stress test non-blocking + poll

| | |
|---|---|
| **Yêu cầu** | C1, R7, R10 khi đồng thời |
| **Điều kiện đầu** | Như TC15 |
| **Các bước** | `sbstress -n`: 4 writer + 4 reader, 20 s, mở O_NONBLOCK, chờ bằng `poll()`; gặp EAGAIN thì poll lại |
| **Kết quả mong đợi** | Như TC15 |
| **Tiêu chí đạt** | `=> PASS`, thoát 0 |

## TC17 – Kiểm tra khóa bằng lockdep

| | |
|---|---|
| **Yêu cầu** | C2 |
| **Điều kiện đầu** | Đã chạy TC01–TC16 trên kernel debug |
| **Các bước** | Đọc `/proc/config.gz`, `/proc/lockdep_stats`, `/proc/lockdep` |
| **Kết quả mong đợi** | Kernel có PROVE_LOCKING, DEBUG_ATOMIC_SLEEP, DEBUG_MUTEXES, DEBUG_SPINLOCK, DETECT_HUNG_TASK, KASAN; `debug_locks` vẫn = 1 (lockdep tự tắt khi phát hiện vi phạm đầu tiên); lockdep đã ghi nhận các lớp khóa của sbpipe |
| **Tiêu chí đạt** | Tất cả các điều kiện trên |

## TC18 – dmesg sạch

| | |
|---|---|
| **Yêu cầu** | C3, R11 |
| **Điều kiện đầu** | Đã chạy TC00–TC17 |
| **Các bước** | `rmmod sbpipe`, lưu toàn bộ dmesg kể từ khi bắt đầu chạy test, tìm các mẫu lỗi |
| **Kết quả mong đợi** | Gỡ module sạch; không có Oops/BUG/WARNING/cảnh báo debug nào |
| **Tiêu chí đạt** | Không có dòng nào khớp mẫu lỗi |

---

## Bảng truy vết yêu cầu → test case

| Yêu cầu | Nội dung | Test case |
|---|---|---|
| S1, S2 | Module sbpipe.ko, tạo /dev/sbpipe0..1, major động | TC01 |
| S3 | Buffer, lock, wait queue riêng; capacity | TC01, TC13, TC14, TC15 |
| S4 | stream_open, lseek → ESPIPE | TC02 |
| R1 | read() có dữ liệu | TC03, TC15 |
| R2 | read() rỗng, còn writer → ngủ | TC04, TC05, TC13 |
| R3 | read() rỗng, không writer → 0 | TC05, TC09, TC15 |
| R4 | write() còn chỗ → lưu tối đa | TC06, TC07, TC08 |
| R5 | write() đầy → ngủ | TC07, TC08 |
| R6 | write() ≤ 64 byte nguyên vẹn | TC08, TC15, TC16 |
| R7 | O_NONBLOCK → -EAGAIN | TC09, TC08, TC16 |
| R8 | Tín hiệu → -ERESTARTSYS | TC10 |
| R9 | Con trỏ hỏng → -EFAULT, buffer không đổi | TC11 |
| R10 | poll() | TC12, TC16 |
| R11 | rmmod khi còn mở bị từ chối, gỡ sạch | TC14, TC18 |
| C1 | Mỗi byte đọc đúng một lần | TC15, TC16, TC03 |
| C2 | Không ngủ khi giữ spinlock / khóa mà bên đánh thức cần | TC17, TC04, TC07 (cùng timeout của mọi test case) |
| C3 | Không Oops/BUG/WARNING | TC18, kiểm tra dmesg sau mỗi test case |
| Nền tảng | Không dùng máy ảo một CPU | TC00 |
