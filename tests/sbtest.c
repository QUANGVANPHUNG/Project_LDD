// SPDX-License-Identifier: GPL-2.0
/*
 * sbtest - cac test case chuc nang cho driver sbpipe.
 *
 *   ./sbtest tc02 ... tc13     chay mot test case
 *   ./sbtest all               chay lan luot TC02..TC13
 *   ./sbtest capcheck N        kiem tra capacity = N tren ca hai thiet bi
 *
 * Ma thoat 0 khi moi kiem tra deu dat, 1 neu co kiem tra that bai.
 * Ma so test case va dong dac ta tuong ung: xem tests/TESTCASES.md.
 */
#include "common.h"

/* Lam rong ca hai thiet bi truoc moi test case. */
static void reset_devices(void)
{
	for (int i = 0; i < 2; i++) {
		int fd = xopen(i, O_RDONLY | O_NONBLOCK);

		drain(fd, NULL, 0);
		close(fd);
	}
}

static unsigned char *xmalloc(size_t n)
{
	unsigned char *p = malloc(n);

	if (!p) {
		perror("malloc");
		exit(2);
	}
	return p;
}

/* ------------------------------------------------------------------ */
/* TC02 - thiet bi luong: lseek/pread/pwrite -> ESPIPE                  */
/* ------------------------------------------------------------------ */
static void tc02(void)
{
	int fd = xopen(0, O_RDWR | O_NONBLOCK);
	char c = 'x';
	off_t off;
	ssize_t n;

	LOG("Dac ta Cau truc 4: open() goi stream_open(), lseek() tra ve ESPIPE");
	errno = 0;
	off = lseek(fd, 0, SEEK_SET);
	CHECK(off == -1 && errno == ESPIPE, "lseek(fd, 0, SEEK_SET) = %ld, errno = ESPIPE", (long)off);
	errno = 0;
	off = lseek(fd, 5, SEEK_CUR);
	CHECK(off == -1 && errno == ESPIPE, "lseek(fd, 5, SEEK_CUR) = %ld, errno = ESPIPE", (long)off);
	errno = 0;
	off = lseek(fd, 0, SEEK_END);
	CHECK(off == -1 && errno == ESPIPE, "lseek(fd, 0, SEEK_END) = %ld, errno = ESPIPE", (long)off);
	errno = 0;
	n = pwrite(fd, &c, 1, 0);
	CHECK(n == -1 && errno == ESPIPE, "pwrite(fd, buf, 1, 0) = %zd, errno = ESPIPE", n);
	errno = 0;
	n = pread(fd, &c, 1, 0);
	CHECK(n == -1 && errno == ESPIPE, "pread(fd, buf, 1, 0) = %zd, errno = ESPIPE", n);
	errno = 0;
	n = read(fd, &c, 1);
	CHECK(n == -1 && errno == EAGAIN, "buffer van rong sau cac loi goi tren (read -> EAGAIN)");
	close(fd);
}

/* ------------------------------------------------------------------ */
/* TC03 - read() khi co du lieu                                         */
/* ------------------------------------------------------------------ */
static void tc03(void)
{
	size_t cap = get_capacity();
	size_t total = 3 * cap + 123, wpos = 0, rpos = 0, bad = 0;
	unsigned char *src = xmalloc(total), *dst = xmalloc(total);
	int w = xopen(0, O_WRONLY);
	int wnb = xopen(0, O_WRONLY | O_NONBLOCK);
	int r = xopen(0, O_RDONLY | O_NONBLOCK);
	char b[256];
	ssize_t n;

	LOG("Dac ta R1: read() co du lieu -> toi da so byte yeu cau, byte cu nhat truoc, xoa khoi buffer");
	n = write(w, "ABCDEFGHIJ", 10);
	CHECK(n == 10, "write(\"ABCDEFGHIJ\", 10) = %zd", n);
	n = read(r, b, 4);
	CHECK(n == 4 && !memcmp(b, "ABCD", 4), "read(4) = %zd, nhan \"%.*s\"", n, (int)(n > 0 ? n : 0), b);
	n = read(r, b, 100);
	CHECK(n == 6 && !memcmp(b, "EFGHIJ", 6), "read(100) = %zd, nhan \"%.*s\" (chi con 6 byte)",
	      n, (int)(n > 0 ? n : 0), b);
	errno = 0;
	n = read(r, b, 1);
	CHECK(n == -1 && errno == EAGAIN, "read(1) tiep theo -> EAGAIN: byte da doc da bi xoa");

	/* Dua 3*capacity+123 byte qua thiet bi theo tung doan le de head/tail
	 * vong qua cuoi ring buffer nhieu lan. */
	fill_pat(src, total, 7, 0);
	while (rpos < total) {
		size_t chunk = 997, want = 1 + (rpos % 613);

		if (chunk > total - wpos)
			chunk = total - wpos;
		if (chunk) {
			n = write(wnb, src + wpos, chunk);
			if (n > 0)
				wpos += n;
		}
		if (want > total - rpos)
			want = total - rpos;
		n = read(r, dst + rpos, want);
		if (n > 0)
			rpos += n;
		else if (!chunk)
			break;
	}
	for (size_t i = 0; i < total; i++)
		bad += (src[i] != dst[i]);
	CHECK(rpos == total && bad == 0,
	      "truyen %zu byte (> 3 vong ring buffer), doc lai %zu byte, sai %zu byte", total, rpos, bad);
	close(w);
	close(wnb);
	close(r);
	free(src);
	free(dst);
}

/* ------------------------------------------------------------------ */
/* TC04 - read() khi rong nhung con writer: ngu den khi co du lieu      */
/* ------------------------------------------------------------------ */
static void tc04(void)
{
	int w = xopen(0, O_WRONLY);
	int r = xopen(0, O_RDONLY);
	char b[32] = { 0 };
	struct bop o;
	char st;
	int done;

	LOG("Dac ta R2: read() buffer rong, con tien trinh ghi -> ngu cho den khi co du lieu");
	bop_start(&o, r, b, sizeof(b), 0);
	sleep_ms(500);
	st = task_state(o.tid);
	CHECK(!bop_is_done(&o) && st == 'S', "sau 500 ms read() chua tra ve, thread o trang thai %c (wchan=%s)",
	      st, task_wchan(o.tid));
	write(w, "wakeup", 6);
	done = bop_wait(&o, 5000);
	CHECK(done && o.ret == 6 && !memcmp(b, "wakeup", 6),
	      "writer ghi \"wakeup\" -> reader thuc day, read() = %zd", done ? o.ret : -99);
	close(w);
	close(r);
}

/* ------------------------------------------------------------------ */
/* TC05 - read() khi rong va khong con writer: tra ve 0                 */
/* ------------------------------------------------------------------ */
static void tc05(void)
{
	char b[32] = { 0 };
	struct bop o;
	int r, w, w2, done;
	ssize_t n;
	char st;

	LOG("Dac ta R3: read() buffer rong, khong con tien trinh ghi -> tra ve 0 (het file)");
	r = xopen(0, O_RDONLY);
	bop_start(&o, r, b, sizeof(b), 0);
	done = bop_wait(&o, 3000);
	CHECK(done && o.ret == 0, "khong co writer nao: read() = %zd ngay lap tuc", done ? o.ret : -99);

	w = xopen(0, O_WRONLY);
	bop_start(&o, r, b, sizeof(b), 0);
	sleep_ms(400);
	st = task_state(o.tid);
	CHECK(!bop_is_done(&o) && st == 'S', "co writer: reader dang ngu (state=%c)", st);
	close(w);
	done = bop_wait(&o, 3000);
	CHECK(done && o.ret == 0, "writer cuoi cung dong -> reader dang ngu thuc day, read() = %zd",
	      done ? o.ret : -99);

	w = xopen(0, O_WRONLY);
	w2 = xopen(0, O_WRONLY);
	bop_start(&o, r, b, sizeof(b), 0);
	sleep_ms(300);
	close(w);
	sleep_ms(400);
	CHECK(!bop_is_done(&o), "hai writer, dong mot writer: reader van ngu (con 1 writer)");
	close(w2);
	done = bop_wait(&o, 3000);
	CHECK(done && o.ret == 0, "dong writer con lai -> read() = %zd", done ? o.ret : -99);

	w = xopen(0, O_WRONLY);
	write(w, "XY", 2);
	close(w);
	n = read(r, b, sizeof(b));
	CHECK(n == 2 && !memcmp(b, "XY", 2), "con du lieu, khong con writer: read() = %zd \"XY\" truoc", n);
	n = read(r, b, sizeof(b));
	CHECK(n == 0, "het du lieu: read() = %zd", n);
	close(r);
}

/* ------------------------------------------------------------------ */
/* TC06 - write() khi con cho trong: luu nhieu nhat co the              */
/* ------------------------------------------------------------------ */
static void tc06(void)
{
	size_t cap = get_capacity();
	unsigned char *src = xmalloc(cap + 300), *dst = xmalloc(cap + 300);
	int w = xopen(0, O_WRONLY);
	int r = xopen(0, O_RDONLY | O_NONBLOCK);
	ssize_t n;
	size_t got;
	long t0;

	LOG("Dac ta R4: write() con cho trong -> luu nhieu byte nhat co the, tra ve so byte da luu");
	fill_pat(src, cap - 100, 11, 0);
	n = write(w, src, 1000);
	CHECK(n == 1000, "buffer rong: write(1000) = %zd", n);
	n = write_all(w, src + 1000, cap - 1100);
	CHECK(n == (ssize_t)(cap - 1100), "ghi them %zd byte, buffer con dung 100 byte trong", n);
	fill_pat(src + cap - 100, 300, 12, 0);
	t0 = now_ms();
	n = write(w, src + cap - 100, 300);
	CHECK(n == 100, "fd blocking, con 100 byte trong: write(300) = %zd", n);
	CHECK(now_ms() - t0 < 1000, "write() tra ve ngay (%ld ms), khong ngu khi con cho", now_ms() - t0);
	got = drain(r, dst, cap + 300);
	CHECK(got == cap && !memcmp(dst, src, cap),
	      "doc lai %zu byte = capacity, dung noi dung va thu tu", got);
	close(w);
	close(r);
	free(src);
	free(dst);
}

/* ------------------------------------------------------------------ */
/* TC07 - write() khi buffer day: ngu den khi reader giai phong cho     */
/* ------------------------------------------------------------------ */
static void tc07(void)
{
	size_t cap = get_capacity(), got;
	unsigned char *src = xmalloc(cap), *dst = xmalloc(cap + 200), *exp = xmalloc(cap);
	unsigned char big[100];
	int wnb = xopen(0, O_WRONLY | O_NONBLOCK);
	int w = xopen(0, O_WRONLY);
	int r = xopen(0, O_RDONLY | O_NONBLOCK);
	struct bop o;
	ssize_t n;
	int done;
	char st;

	LOG("Dac ta R5: write() khi buffer day -> ngu cho den khi tien trinh doc giai phong cho");
	fill_pat(src, cap, 21, 0);
	fill_pat(big, sizeof(big), 22, 0);
	n = write_all(wnb, src, cap);
	CHECK(n == (ssize_t)cap, "lam day buffer: %zd byte", n);

	bop_start(&o, w, big, sizeof(big), 1);
	sleep_ms(500);
	st = task_state(o.tid);
	CHECK(!bop_is_done(&o) && st == 'S', "write(100) khi day: chua tra ve sau 500 ms, state=%c (wchan=%s)",
	      st, task_wchan(o.tid));
	n = read(r, dst, 30);
	CHECK(n == 30, "reader doc %zd byte", n);
	done = bop_wait(&o, 5000);
	CHECK(done && o.ret == 30, "writer thuc day, luu duoc %zd byte (vua du cho trong)", done ? o.ret : -99);

	bop_start(&o, w, "0123456789", 10, 1);
	sleep_ms(500);
	CHECK(!bop_is_done(&o), "write(10) khi day: dang ngu");
	n = read(r, dst, 10);
	done = bop_wait(&o, 5000);
	CHECK(done && o.ret == 10, "reader doc %zd byte -> write(10) = %zd", n, done ? o.ret : -99);

	memcpy(exp, src + 40, cap - 40);
	got = drain(r, dst, cap + 200);
	CHECK(got == cap && !memcmp(dst, exp, cap - 40) && !memcmp(dst + cap - 40, big, 30) &&
	      !memcmp(dst + cap - 10, "0123456789", 10),
	      "noi dung cuoi cung dung thu tu (%zu byte)", got);
	close(wnb);
	close(w);
	close(r);
	free(src);
	free(dst);
	free(exp);
}

/* ------------------------------------------------------------------ */
/* TC08 - write() <= 64 byte duoc luu tron ven mot lan                  */
/* ------------------------------------------------------------------ */
static void tc08(void)
{
	size_t cap = get_capacity(), got;
	unsigned char *src = xmalloc(cap), *dst = xmalloc(cap + 200);
	unsigned char z[SB_ATOMIC + 1];
	int wnb = xopen(0, O_WRONLY | O_NONBLOCK);
	int w = xopen(0, O_WRONLY);
	int r = xopen(0, O_RDONLY | O_NONBLOCK);
	struct bop o;
	ssize_t n;
	int done, ok;

	LOG("Dac ta R6: write() toi da 64 byte -> luu toan bo mot lan, khong bao gio ghi mot phan");
	fill_pat(src, cap, 31, 0);
	memset(z, 'Z', sizeof(z));

	/* (a) non-blocking, con 30 byte trong */
	n = write_all(wnb, src, cap - 30);
	errno = 0;
	n = write(wnb, z, 64);
	CHECK(n == -1 && errno == EAGAIN, "con 30 byte trong, write(64) = %zd (EAGAIN), khong ghi 30 byte", n);
	errno = 0;
	n = write(wnb, z, 31);
	CHECK(n == -1 && errno == EAGAIN, "con 30 byte trong, write(31) = %zd (EAGAIN)", n);
	n = write(wnb, z, 65);
	CHECK(n == 30, "con 30 byte trong, write(65) = %zd: khoi > 64 byte duoc phep ghi mot phan", n);
	got = drain(r, dst, cap + 200);
	CHECK(got == cap && !memcmp(dst, src, cap - 30), "buffer chi chua du lieu cu + 30 byte cua write(65)");

	/* (b) blocking: write(64) phai cho den khi co du 64 byte trong */
	n = write_all(wnb, src, cap - 30);
	bop_start(&o, w, z, 64, 1);
	sleep_ms(500);
	CHECK(!bop_is_done(&o), "con 30 byte trong: write(64) dang ngu");
	n = read(r, dst, 20);
	sleep_ms(500);
	CHECK(n == 20 && !bop_is_done(&o), "doc 20 byte -> con 50 byte trong (< 64): writer van ngu");
	n = read(r, dst, 20);
	done = bop_wait(&o, 5000);
	CHECK(n == 20 && done && o.ret == 64, "doc them 20 byte -> con 70 byte: write(64) = %zd",
	      done ? o.ret : -99);
	got = drain(r, dst, cap + 200);
	ok = (got == cap - 70 + 64) && !memcmp(dst, src + 40, cap - 70);
	for (size_t i = 0; ok && i < 64; i++)
		ok = (dst[cap - 70 + i] == 'Z');
	CHECK(ok, "doc lai %zu byte: 64 byte 'Z' nam lien nhau o cuoi, khong xen ke", got);

	/* (c) vua dung 64 byte trong */
	n = write_all(wnb, src, cap - 64);
	n = write(wnb, z, 64);
	CHECK(n == 64, "con dung 64 byte trong: write(64) = %zd", n);
	got = drain(r, dst, cap + 200);
	CHECK(got == cap, "buffer day dung capacity (%zu byte)", got);
	close(wnb);
	close(w);
	close(r);
	free(src);
	free(dst);
}

/* ------------------------------------------------------------------ */
/* TC09 - O_NONBLOCK: thao tac le ra phai ngu tra ve EAGAIN             */
/* ------------------------------------------------------------------ */
static void tc09(void)
{
	size_t cap = get_capacity();
	unsigned char *src = xmalloc(cap);
	unsigned char b[128];
	int w = xopen(0, O_WRONLY);
	int r = xopen(0, O_RDONLY | O_NONBLOCK);
	int wnb = xopen(0, O_WRONLY | O_NONBLOCK);
	ssize_t n;
	long t0;

	LOG("Dac ta R7: mo voi O_NONBLOCK va le ra phai ngu -> tra ve -EAGAIN");
	t0 = now_ms();
	errno = 0;
	n = read(r, b, 10);
	CHECK(n == -1 && errno == EAGAIN, "read() khi rong (con writer) = %zd, errno = EAGAIN", n);
	CHECK(now_ms() - t0 < 200, "tra ve ngay sau %ld ms", now_ms() - t0);

	fill_pat(src, cap, 41, 0);
	n = write_all(wnb, src, cap);
	errno = 0;
	n = write(wnb, b, 1);
	CHECK(n == -1 && errno == EAGAIN, "write(1) khi day = %zd, errno = EAGAIN", n);
	errno = 0;
	n = write(wnb, b, 100);
	CHECK(n == -1 && errno == EAGAIN, "write(100) khi day = %zd, errno = EAGAIN", n);

	/* Bat O_NONBLOCK bang fcntl tren fd dang mo blocking. */
	set_nonblock(w, 1);
	errno = 0;
	n = write(w, b, 1);
	CHECK(n == -1 && errno == EAGAIN, "fcntl(F_SETFL, O_NONBLOCK) roi write() = %zd, errno = EAGAIN", n);
	n = drain(r, NULL, 0);
	CHECK(n == (ssize_t)cap, "du lieu khong doi: doc lai %zd byte", n);

	close(w);
	close(wnb);
	n = read(r, b, 10);
	CHECK(n == 0, "rong va khong con writer: read() non-blocking = %zd (het file, khong phai EAGAIN)", n);
	close(r);
	free(src);
}

/* ------------------------------------------------------------------ */
/* TC10 - nhan tin hieu khi dang ngu: -ERESTARTSYS                      */
/* ------------------------------------------------------------------ */
static volatile sig_atomic_t g_sig;

static void on_usr1(int s)
{
	(void)s;
	g_sig = 1;
}

static void install_usr1(int restart)
{
	struct sigaction sa;

	memset(&sa, 0, sizeof(sa));
	sa.sa_handler = on_usr1;
	sa.sa_flags = restart ? SA_RESTART : 0;
	sigemptyset(&sa.sa_mask);
	sigaction(SIGUSR1, &sa, NULL);
}

static void tc10_read(int restart)
{
	int w = xopen(0, O_WRONLY);
	int status = 0, rc;
	pid_t pid;
	char st;

	pid = fork();
	if (pid == 0) {
		char b[16];
		ssize_t n;
		int r, e;

		install_usr1(restart);
		r = xopen(0, O_RDONLY);
		n = read(r, b, sizeof(b));
		e = errno;
		if (!restart)
			_exit(n == -1 && e == EINTR && g_sig ? 0 : 10);
		_exit(n == 4 && !memcmp(b, "DATA", 4) && g_sig ? 0 : 11);
	}
	sleep_ms(500);
	st = pid_state(pid);
	CHECK(st == 'S', "[read%s] tien trinh con dang ngu trong read() (state=%c)",
	      restart ? ", SA_RESTART" : "", st);
	kill(pid, SIGUSR1);
	if (restart) {
		sleep_ms(500);
		st = pid_state(pid);
		CHECK(st == 'S', "[read, SA_RESTART] sau SIGUSR1 read() duoc goi lai va ngu tiep (state=%c)", st);
		write(w, "DATA", 4);
	}
	rc = wait_child(pid, 5000, &status);
	if (!restart)
		CHECK(rc == 0 && WIFEXITED(status) && WEXITSTATUS(status) == 0,
		      "[read] SIGUSR1 -> read() = -1, errno = EINTR (exit=%d)", WEXITSTATUS(status));
	else
		CHECK(rc == 0 && WIFEXITED(status) && WEXITSTATUS(status) == 0,
		      "[read, SA_RESTART] read() tu khoi dong lai va nhan \"DATA\" -> driver tra -ERESTARTSYS (exit=%d)",
		      WEXITSTATUS(status));
	close(w);
}

static void tc10_write(int restart)
{
	size_t cap = get_capacity(), got;
	unsigned char *src = xmalloc(cap), *dst = xmalloc(cap + 100);
	int wnb = xopen(0, O_WRONLY | O_NONBLOCK);
	int r = xopen(0, O_RDONLY | O_NONBLOCK);
	int status = 0, rc, ok;
	pid_t pid;
	char st;

	fill_pat(src, cap, 51, 0);
	write_all(wnb, src, cap);
	pid = fork();
	if (pid == 0) {
		unsigned char q[64];
		ssize_t n;
		int w, e;

		memset(q, 'Q', sizeof(q));
		install_usr1(restart);
		w = xopen(0, O_WRONLY);
		n = write(w, q, sizeof(q));
		e = errno;
		if (!restart)
			_exit(n == -1 && e == EINTR && g_sig ? 0 : 10);
		_exit(n == 64 && g_sig ? 0 : 11);
	}
	sleep_ms(500);
	st = pid_state(pid);
	CHECK(st == 'S', "[write%s] buffer day, tien trinh con dang ngu trong write() (state=%c)",
	      restart ? ", SA_RESTART" : "", st);
	kill(pid, SIGUSR1);
	if (!restart) {
		rc = wait_child(pid, 5000, &status);
		CHECK(rc == 0 && WIFEXITED(status) && WEXITSTATUS(status) == 0,
		      "[write] SIGUSR1 -> write() = -1, errno = EINTR (exit=%d)", WEXITSTATUS(status));
		got = drain(r, dst, cap + 100);
		CHECK(got == cap && !memcmp(dst, src, cap), "[write] buffer khong thay doi sau khi bi ngat (%zu byte)", got);
	} else {
		sleep_ms(500);
		st = pid_state(pid);
		CHECK(st == 'S', "[write, SA_RESTART] write() duoc goi lai va ngu tiep (state=%c)", st);
		read(r, dst, 64);
		rc = wait_child(pid, 5000, &status);
		CHECK(rc == 0 && WIFEXITED(status) && WEXITSTATUS(status) == 0,
		      "[write, SA_RESTART] doc 64 byte -> write() khoi dong lai thanh cong (exit=%d)",
		      WEXITSTATUS(status));
		got = drain(r, dst, cap + 100);
		ok = got == cap && !memcmp(dst, src + 64, cap - 64);
		for (size_t i = cap - 64; ok && i < cap; i++)
			ok = dst[i] == 'Q';
		CHECK(ok, "[write, SA_RESTART] noi dung: du lieu cu roi 64 byte 'Q'");
	}
	close(wnb);
	close(r);
	free(src);
	free(dst);
}

static void tc10(void)
{
	LOG("Dac ta R8: read()/write() dang ngu nhan tin hieu -> -ERESTARTSYS");
	tc10_read(0);
	tc10_read(1);
	tc10_write(0);
	tc10_write(1);
}

/* ------------------------------------------------------------------ */
/* TC11 - con tro user khong hop le: -EFAULT, buffer khong doi          */
/* ------------------------------------------------------------------ */
static void tc11(void)
{
	size_t cap = get_capacity(), got;
	long pg = sysconf(_SC_PAGESIZE);
	unsigned char *m, *edge, *src = xmalloc(cap), *dst = xmalloc(cap + 100);
	unsigned char data[64];
	int w = xopen(0, O_WRONLY);
	int r = xopen(0, O_RDONLY | O_NONBLOCK);
	ssize_t n;

	LOG("Dac ta R9: con tro user khong hop le -> -EFAULT, buffer khong thay doi");
	/* Hai trang lien nhau, bo trang thu hai: vung [edge, edge+10) hop le,
	 * phan sau do khong hop le. */
	m = mmap(NULL, 2 * pg, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	munmap(m + pg, pg);
	memset(m, 'v', pg);
	edge = m + pg - 10;

	write(w, "HELLO", 5);
	errno = 0;
	n = raw_write(w, (void *)1, 10);
	CHECK(n == -1 && errno == EFAULT, "write(con tro 0x1, 10) = %zd, errno = EFAULT", n);
	errno = 0;
	n = raw_write(w, NULL, 10);
	CHECK(n == -1 && errno == EFAULT, "write(NULL, 10) = %zd, errno = EFAULT", n);
	errno = 0;
	n = raw_write(w, edge, 40);
	CHECK(n == -1 && errno == EFAULT, "write(10 byte hop le + 30 byte hong, 40) = %zd, errno = EFAULT", n);
	errno = 0;
	n = raw_write(w, edge, 200);
	CHECK(n == -1 && errno == EFAULT, "write(10 byte hop le + 190 byte hong, 200) = %zd, errno = EFAULT", n);
	got = drain(r, dst, cap);
	CHECK(got == 5 && !memcmp(dst, "HELLO", 5), "buffer van chi co \"HELLO\" (%zu byte)", got);

	/* read() vao con tro hong: du lieu khong bi xoa. */
	fill_pat(data, sizeof(data), 62, 0);
	write(w, data, sizeof(data));
	errno = 0;
	n = raw_read(r, (void *)1, 5);
	CHECK(n == -1 && errno == EFAULT, "read(con tro 0x1, 5) = %zd, errno = EFAULT", n);
	errno = 0;
	n = raw_read(r, NULL, 5);
	CHECK(n == -1 && errno == EFAULT, "read(NULL, 5) = %zd, errno = EFAULT", n);
	errno = 0;
	n = raw_read(r, edge, 64);
	CHECK(n == -1 && errno == EFAULT, "read(64) vao vung 10 byte hop le + 54 byte hong = %zd, EFAULT", n);
	got = drain(r, dst, cap);
	CHECK(got == 64 && !memcmp(dst, data, 64), "64 byte van con nguyen trong buffer (%zu byte)", got);

	/*
	 * Quet qua moi vi tri head/tail (0..capacity-1) de chac chan co truong
	 * hop doan chep dau tien (toi cuoi ring) hop le con doan thu hai (dau
	 * ring) roi vao vung nho hong. O moi vi tri:
	 *   - write(40) tu [10 byte hop le | hong] -> EFAULT, khong luu byte nao
	 *   - co 40 byte du lieu, read(40) vao [20 byte hop le | hong] -> EFAULT,
	 *     40 byte van con nguyen
	 */
	{
		size_t errs_w = 0, errs_r = 0;
		unsigned char one;

		fill_pat(src, 64, 63, 0);
		for (size_t i = 0; i < cap; i++) {
			errno = 0;
			n = raw_write(w, edge, 40);
			if (!(n == -1 && errno == EFAULT) || read(r, &one, 1) != -1)
				errs_w++;
			write(w, src, 40);
			errno = 0;
			n = raw_read(r, m + pg - 20, 40);
			if (!(n == -1 && errno == EFAULT))
				errs_r++;
			n = read(r, dst, 64);
			if (n != 40 || memcmp(dst, src, 40))
				errs_r++;
			write(w, "p", 1);		/* dich head/tail them 1 byte */
			read(r, &one, 1);
		}
		CHECK(errs_w == 0, "quet %zu vi tri head: write() con tro hong luon EFAULT va khong luu byte nao (%zu loi)",
		      cap, errs_w);
		CHECK(errs_r == 0, "quet %zu vi tri tail: read() con tro hong luon EFAULT va khong mat byte nao (%zu loi)",
		      cap, errs_r);
	}

	munmap(m, pg);
	close(w);
	close(r);
	free(src);
	free(dst);
}

/* ------------------------------------------------------------------ */
/* TC12 - poll()                                                        */
/* ------------------------------------------------------------------ */
static short revents_of(int fd, short ev)
{
	struct pollfd p = { .fd = fd, .events = ev };

	if (poll(&p, 1, 0) < 0)
		return -1;
	return p.revents;
}

static void tc12(void)
{
	size_t cap = get_capacity();
	unsigned char *src = xmalloc(cap);
	int w = xopen(0, O_WRONLY | O_NONBLOCK);
	int r = xopen(0, O_RDONLY | O_NONBLOCK);
	struct bpoll bp;
	short rv, wv;
	unsigned char c;
	int done;

	LOG("Dac ta R10: poll() bao doc duoc khi co du lieu, ghi duoc khi con cho trong");
	rv = revents_of(r, POLLIN);
	wv = revents_of(w, POLLOUT);
	CHECK(!(rv & POLLIN) && (wv & POLLOUT), "buffer rong: reader revents=0x%x (khong POLLIN), writer revents=0x%x (POLLOUT)",
	      rv, wv);
	write(w, "0123456789", 10);
	rv = revents_of(r, POLLIN);
	wv = revents_of(w, POLLOUT);
	CHECK((rv & POLLIN) && (wv & POLLOUT), "co 10 byte: POLLIN=%d, POLLOUT=%d", !!(rv & POLLIN), !!(wv & POLLOUT));
	fill_pat(src, cap, 71, 0);
	write_all(w, src, cap - 10);
	rv = revents_of(r, POLLIN);
	wv = revents_of(w, POLLOUT);
	CHECK((rv & POLLIN) && !(wv & POLLOUT), "buffer day: POLLIN=%d, POLLOUT=%d", !!(rv & POLLIN), !!(wv & POLLOUT));

	bpoll_start(&bp, w, POLLOUT, 5000);
	sleep_ms(400);
	CHECK(!bp.done, "poll(POLLOUT) khi day: dang cho");
	read(r, &c, 1);
	done = bpoll_wait(&bp, 3000);
	CHECK(done && bp.ret == 1 && (bp.pfd.revents & POLLOUT),
	      "doc 1 byte -> poll() thuc day, revents=0x%x", bp.pfd.revents);

	drain(r, NULL, 0);
	bpoll_start(&bp, r, POLLIN, 5000);
	sleep_ms(400);
	CHECK(!bp.done, "poll(POLLIN) khi rong: dang cho");
	write(w, "x", 1);
	done = bpoll_wait(&bp, 3000);
	CHECK(done && bp.ret == 1 && (bp.pfd.revents & POLLIN),
	      "ghi 1 byte -> poll() thuc day, revents=0x%x", bp.pfd.revents);

	drain(r, NULL, 0);
	close(w);
	rv = revents_of(r, POLLIN);
	CHECK(!(rv & POLLIN) && (rv & POLLHUP), "rong va khong con writer: revents=0x%x (POLLHUP, khong POLLIN)", rv);
	close(r);
	free(src);
}

/* ------------------------------------------------------------------ */
/* TC13 - hai thiet bi doc lap: buffer, lock, wait queue rieng          */
/* ------------------------------------------------------------------ */
static void tc13(void)
{
	size_t cap = get_capacity(), got0, got1;
	unsigned char *s0 = xmalloc(cap + 1), *s1 = xmalloc(cap + 1);
	unsigned char *d0 = xmalloc(cap + 1), *d1 = xmalloc(cap + 1);
	int w0 = xopen(0, O_WRONLY | O_NONBLOCK), r0 = xopen(0, O_RDONLY | O_NONBLOCK);
	int w1 = xopen(1, O_WRONLY | O_NONBLOCK), r1 = xopen(1, O_RDONLY | O_NONBLOCK);
	int r1b = xopen(1, O_RDONLY);
	struct bop o;
	char b[16];
	ssize_t n0, n1;
	int done;

	LOG("Dac ta Cau truc 3: moi thiet bi co ring buffer, lock, wait queue rieng; capacity mac dinh 4096");
	CHECK(cap == 4096, "tham so capacity = %zu", cap);
	fill_pat(s0, cap + 1, 81, 0);
	fill_pat(s1, cap + 1, 82, 0);
	n0 = write_all(w0, s0, cap + 1);
	CHECK(n0 == (ssize_t)cap, "sbpipe0 nhan dung %zd byte roi day", n0);
	CHECK(!(revents_of(r1, POLLIN) & POLLIN), "sbpipe1 van rong khi sbpipe0 day");
	n1 = write_all(w1, s1, cap + 1);
	CHECK(n1 == (ssize_t)cap, "sbpipe1 van nhan duoc %zd byte (buffer rieng)", n1);
	got0 = drain(r0, d0, cap + 1);
	got1 = drain(r1, d1, cap + 1);
	CHECK(got0 == cap && got1 == cap && !memcmp(d0, s0, cap) && !memcmp(d1, s1, cap),
	      "doc lai: moi thiet bi tra dung du lieu cua minh (%zu/%zu byte)", got0, got1);

	bop_start(&o, r1b, b, sizeof(b), 0);
	sleep_ms(300);
	write(w0, "dev0", 4);
	sleep_ms(400);
	CHECK(!bop_is_done(&o), "reader ngu tren sbpipe1 khong bi danh thuc boi du lieu ghi vao sbpipe0");
	write(w1, "dev1", 4);
	done = bop_wait(&o, 3000);
	CHECK(done && o.ret == 4 && !memcmp(b, "dev1", 4), "ghi vao sbpipe1 -> reader cua sbpipe1 thuc day");
	n0 = read(r0, b, sizeof(b));
	CHECK(n0 == 4 && !memcmp(b, "dev0", 4), "du lieu \"dev0\" van nam o sbpipe0");
	close(w0);
	close(r0);
	close(w1);
	close(r1);
	close(r1b);
	free(s0);
	free(s1);
	free(d0);
	free(d1);
}

/* ------------------------------------------------------------------ */
/* capcheck N - dung cho TC14 sau khi nap lai module voi capacity=N     */
/* ------------------------------------------------------------------ */
static void capcheck(size_t want)
{
	size_t cap = get_capacity();
	unsigned char *s = xmalloc(want + 64);

	CHECK(cap == want, "sysfs: capacity = %zu", cap);
	fill_pat(s, want + 64, 91, 0);
	for (int i = 0; i < 2; i++) {
		int w = xopen(i, O_WRONLY | O_NONBLOCK);
		int r = xopen(i, O_RDONLY | O_NONBLOCK);
		ssize_t n = write_all(w, s, want + 64);
		size_t got = drain(r, NULL, 0);

		CHECK(n == (ssize_t)want && got == want, "sbpipe%d chua dung %zd byte, doc lai %zu byte", i, n, got);
		close(w);
		close(r);
	}
	free(s);
}

struct tc {
	const char *id;
	void (*fn)(void);
};

static const struct tc tcs[] = {
	{ "TC02", tc02 }, { "TC03", tc03 }, { "TC04", tc04 }, { "TC05", tc05 },
	{ "TC06", tc06 }, { "TC07", tc07 }, { "TC08", tc08 }, { "TC09", tc09 },
	{ "TC10", tc10 }, { "TC11", tc11 }, { "TC12", tc12 }, { "TC13", tc13 },
};

static int run_one(const struct tc *t)
{
	int before = g_fail;

	g_tc = t->id;
	reset_devices();
	t->fn();
	reset_devices();
	LOG("%s", g_fail == before ? "PASS" : "FAIL");
	return g_fail == before;
}

int main(int argc, char **argv)
{
	setvbuf(stdout, NULL, _IOLBF, 0);
	signal(SIGPIPE, SIG_IGN);

	if (argc >= 3 && !strcmp(argv[1], "capcheck")) {
		g_tc = "TC14";
		capcheck(strtoul(argv[2], NULL, 0));
		return g_fail ? 1 : 0;
	}
	if (argc < 2) {
		fprintf(stderr, "dung: %s tc02..tc13 | all | capcheck N\n", argv[0]);
		return 2;
	}
	for (size_t i = 0; i < sizeof(tcs) / sizeof(tcs[0]); i++) {
		if (!strcmp(argv[1], "all") || !strcasecmp(argv[1], tcs[i].id))
			run_one(&tcs[i]);
	}
	return g_fail ? 1 : 0;
}
