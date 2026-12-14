/* SPDX-License-Identifier: GPL-2.0 */
/*
 * Cac ham tien ich dung chung cho bo test sbpipe.
 */
#ifndef SBPIPE_TEST_COMMON_H
#define SBPIPE_TEST_COMMON_H

#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define SB_ATOMIC	64

static const char *g_tc = "--";	/* ma test case dang chay */
static int g_fail __attribute__((unused));	/* so kiem tra that bai */

#define LOG(fmt, ...) \
	do { printf("[%s] " fmt "\n", g_tc, ##__VA_ARGS__); fflush(stdout); } while (0)

/* Ghi nhan mot kiem tra: in "ok" hoac "FAIL" kem vi tri trong ma nguon. */
#define CHECK(cond, fmt, ...)						\
	do {								\
		int __e = errno;					\
		if (cond) {						\
			LOG("  ok   " fmt, ##__VA_ARGS__);		\
		} else {						\
			LOG("  FAIL " fmt "   (%s:%d, errno=%d %s)",	\
			    ##__VA_ARGS__, __FILE__, __LINE__,		\
			    __e, strerror(__e));			\
			g_fail++;					\
		}							\
	} while (0)

static inline const char *dev_path(int idx)
{
	static char p[2][64];
	const char *pre = getenv("SBPIPE_DEV_PREFIX");

	snprintf(p[idx & 1], sizeof(p[0]), "%s%d", pre ? pre : "/dev/sbpipe", idx);
	return p[idx & 1];
}

static inline int xopen(int idx, int flags)
{
	int fd = open(dev_path(idx), flags);

	if (fd < 0) {
		LOG("  FAIL khong mo duoc %s: %s", dev_path(idx), strerror(errno));
		exit(2);
	}
	return fd;
}

static inline long now_ms(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec * 1000L + ts.tv_nsec / 1000000L;
}

static inline void sleep_ms(long ms)
{
	struct timespec ts;

	if (ms <= 0)
		return;
	ts.tv_sec = ms / 1000;
	ts.tv_nsec = (ms % 1000) * 1000000L;
	while (nanosleep(&ts, &ts) && errno == EINTR)
		;
}

/* Doc tham so capacity cua module tu sysfs. */
static inline size_t get_capacity(void)
{
	FILE *f = fopen("/sys/module/sbpipe/parameters/capacity", "r");
	unsigned long v = 0;

	if (!f || fscanf(f, "%lu", &v) != 1) {
		LOG("  FAIL khong doc duoc /sys/module/sbpipe/parameters/capacity");
		exit(2);
	}
	fclose(f);
	return v;
}

/*
 * Goi thang system call read/write: dung khi co y truyen con tro khong hop le
 * (glibc va trinh bien dich se canh bao neu goi qua read()/write()).
 */
static inline ssize_t raw_read(int fd, void *p, size_t n)
{
	return syscall(SYS_read, fd, p, n);
}

static inline ssize_t raw_write(int fd, const void *p, size_t n)
{
	return syscall(SYS_write, fd, p, n);
}

static inline void set_nonblock(int fd, int on)
{
	int fl = fcntl(fd, F_GETFL);

	fcntl(fd, F_SETFL, on ? (fl | O_NONBLOCK) : (fl & ~O_NONBLOCK));
}

/* Du lieu mau co the tai tao: byte thu i cua dong "seed". */
static inline unsigned char pat(unsigned seed, size_t i)
{
	return (unsigned char)(seed * 131u + i * 7u + (i >> 8) * 3u + 1u);
}

static inline void fill_pat(unsigned char *b, size_t n, unsigned seed, size_t off)
{
	for (size_t i = 0; i < n; i++)
		b[i] = pat(seed, off + i);
}

/* Ghi du n byte (fd blocking hoac non-blocking, dung khi biet chac con cho). */
static inline ssize_t write_all(int fd, const void *buf, size_t n)
{
	size_t done = 0;

	while (done < n) {
		ssize_t r = write(fd, (const char *)buf + done, n - done);

		if (r <= 0)
			return done ? (ssize_t)done : r;
		done += r;
	}
	return done;
}

/* Doc het du lieu dang co bang fd non-blocking (dung khi gap EAGAIN/0). */
static inline size_t drain(int fd_nb, unsigned char *out, size_t max)
{
	static unsigned char scratch[4096];
	size_t total = 0;

	for (;;) {
		unsigned char *dst = out ? out + total : scratch;
		size_t room = out ? max - total : sizeof(scratch);
		ssize_t r;

		if (room == 0)
			break;
		r = read(fd_nb, dst, room);
		if (r <= 0)
			break;
		total += r;
	}
	return total;
}

/* Trang thai lap lich cua mot thread/tien trinh: 'R', 'S', 'D', ... */
static inline char proc_state(const char *path)
{
	char buf[512];
	FILE *f = fopen(path, "r");
	char *p;

	if (!f)
		return '?';
	if (!fgets(buf, sizeof(buf), f)) {
		fclose(f);
		return '?';
	}
	fclose(f);
	p = strrchr(buf, ')');
	return (p && p[1] == ' ') ? p[2] : '?';
}

static inline char task_state(pid_t tid)
{
	char path[96];

	snprintf(path, sizeof(path), "/proc/self/task/%d/stat", tid);
	return proc_state(path);
}

static inline char pid_state(pid_t pid)
{
	char path[64];

	snprintf(path, sizeof(path), "/proc/%d/stat", pid);
	return proc_state(path);
}

/* Ham kernel noi thread dang ngu (vd: sbpipe_read), de in ra lam bang chung. */
static inline const char *task_wchan(pid_t tid)
{
	static char w[128];
	char path[96];
	FILE *f;

	snprintf(path, sizeof(path), "/proc/self/task/%d/wchan", tid);
	f = fopen(path, "r");
	w[0] = 0;
	if (f) {
		if (!fgets(w, sizeof(w), f))
			w[0] = 0;
		fclose(f);
	}
	return w[0] ? w : "?";
}

/*
 * Mot thao tac read()/write() chan, chay trong thread rieng de luong chinh
 * co the quan sat no dang ngu va sau do danh thuc no.
 */
struct bop {
	int fd;
	void *buf;
	size_t len;
	int is_write;
	ssize_t ret;
	int err;
	pid_t tid;
	volatile int started;
	volatile int done;
	pthread_t th;
};

static inline void *bop_fn(void *arg)
{
	struct bop *o = arg;

	o->tid = gettid();
	__atomic_store_n(&o->started, 1, __ATOMIC_SEQ_CST);
	if (o->is_write)
		o->ret = write(o->fd, o->buf, o->len);
	else
		o->ret = read(o->fd, o->buf, o->len);
	o->err = errno;
	__atomic_store_n(&o->done, 1, __ATOMIC_SEQ_CST);
	return NULL;
}

static inline void bop_start(struct bop *o, int fd, void *buf, size_t len, int is_write)
{
	memset(o, 0, sizeof(*o));
	o->fd = fd;
	o->buf = buf;
	o->len = len;
	o->is_write = is_write;
	pthread_create(&o->th, NULL, bop_fn, o);
	while (!__atomic_load_n(&o->started, __ATOMIC_SEQ_CST))
		sleep_ms(1);
}

/* Cho thao tac ket thuc trong toi da ms mili giay. Tra ve 1 neu da xong. */
static inline int bop_wait(struct bop *o, long ms)
{
	long end = now_ms() + ms;

	while (now_ms() < end) {
		if (__atomic_load_n(&o->done, __ATOMIC_SEQ_CST)) {
			pthread_join(o->th, NULL);
			return 1;
		}
		sleep_ms(5);
	}
	return 0;
}

static inline int bop_is_done(struct bop *o)
{
	return __atomic_load_n(&o->done, __ATOMIC_SEQ_CST);
}

/* poll() chan trong thread rieng. */
struct bpoll {
	struct pollfd pfd;
	int timeout;
	int ret;
	volatile int done;
	pthread_t th;
};

static inline void *bpoll_fn(void *arg)
{
	struct bpoll *p = arg;

	p->ret = poll(&p->pfd, 1, p->timeout);
	__atomic_store_n(&p->done, 1, __ATOMIC_SEQ_CST);
	return NULL;
}

static inline void bpoll_start(struct bpoll *p, int fd, short events, int timeout)
{
	memset(p, 0, sizeof(*p));
	p->pfd.fd = fd;
	p->pfd.events = events;
	p->timeout = timeout;
	pthread_create(&p->th, NULL, bpoll_fn, p);
}

static inline int bpoll_wait(struct bpoll *p, long ms)
{
	long end = now_ms() + ms;

	while (now_ms() < end) {
		if (__atomic_load_n(&p->done, __ATOMIC_SEQ_CST)) {
			pthread_join(p->th, NULL);
			return 1;
		}
		sleep_ms(5);
	}
	return 0;
}

/* Cho tien trinh con ket thuc trong ms mili giay; -1 neu qua han. */
static inline int wait_child(pid_t pid, long ms, int *status)
{
	long end = now_ms() + ms;

	while (now_ms() < end) {
		pid_t r = waitpid(pid, status, WNOHANG);

		if (r == pid)
			return 0;
		sleep_ms(10);
	}
	kill(pid, SIGKILL);
	waitpid(pid, status, 0);
	return -1;
}

#endif /* SBPIPE_TEST_COMMON_H */
