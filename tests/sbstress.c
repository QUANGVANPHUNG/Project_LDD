// SPDX-License-Identifier: GPL-2.0
/*
 * sbstress - stress test nhieu luong cho sbpipe voi du lieu tu kiem chung.
 *
 *   ./sbstress -d /dev/sbpipe0 -w 4 -r 4 -s 64 -t 60 [-n]
 *
 *   -d  thiet bi            -w  so luong ghi      -r  so luong doc
 *   -s  kich thuoc ban ghi (16..64 byte)          -t  thoi gian ghi (giay)
 *   -n  dung O_NONBLOCK + poll() thay vi read/write chan
 *
 * Moi luong ghi gui cac ban ghi co dinh s byte bang MOT lan write() (<= 64
 * byte nen driver phai luu tron ven). Ban ghi chua: magic, so hieu writer,
 * so thu tu seq, phan noi dung sinh tu (writer, seq) va checksum.
 * Moi luong doc chi yeu cau k*s byte, vi vay neu driver dung thi moi lan doc
 * luon nhan duoc mot so nguyen ban ghi. Luong doc kiem tra:
 *   - ban ghi hong / bi tron (magic, checksum, noi dung sai)   -> "tron lan"
 *   - (writer, seq) da tung doc                                -> "doc hai lan"
 *   - seq cua cung writer khong tang dan                       -> "sai thu tu"
 * Ket thuc: writer dong fd, reader doc den khi read() tra 0 (het file).
 * Moi seq < so ban ghi da ghi thanh cong phai duoc doc dung mot lan -> "mat".
 */
#include "common.h"
#include <getopt.h>
#include <sched.h>

#define MAXW		16
#define MAXR		16
#define MAXSEQ		(1u << 26)
#define MAXK		8

static const char *devp = "/dev/sbpipe0";
static int nw = 4, nr = 4, rs = 64, secs = 60, nonblock;
static volatile int stop;
static pthread_barrier_t bar;
static uint64_t *seen[MAXW];		/* bitmap: seq da duoc doc */
static uint32_t written[MAXW];		/* so ban ghi writer da ghi thanh cong */
static int wfd[MAXW], rfd[MAXR];
static volatile int wdone[MAXW], rdone[MAXR];
static long long w_short, w_err;	/* write() tra ve khac s byte */

struct rstat {
	long long recs, bytes, dup, corrupt, order, misalign, err, eagain;
};
static struct rstat rst[MAXR];

static uint16_t fletcher16(const unsigned char *p, int n)
{
	uint16_t a = 0, b = 0;

	for (int i = 0; i < n; i++) {
		a = (a + p[i]) % 255;
		b = (b + a) % 255;
	}
	return (uint16_t)(b << 8 | a);
}

static void make_rec(unsigned char *p, int w, uint32_t s)
{
	uint16_t c;

	p[0] = 0xA5;
	p[1] = (unsigned char)w;
	memcpy(p + 2, &s, 4);
	for (int i = 6; i < rs - 2; i++)
		p[i] = (unsigned char)(s * 31u + w * 101u + i * 13u);
	c = fletcher16(p, rs - 2);
	memcpy(p + rs - 2, &c, 2);
}

/* Tra ve 1 neu ban ghi hop le, dong thoi lay ra writer va seq. */
static int check_rec(const unsigned char *p, int *w, uint32_t *s)
{
	unsigned char exp[64];

	if (p[0] != 0xA5 || p[1] >= nw)
		return 0;
	*w = p[1];
	memcpy(s, p + 2, 4);
	if (*s >= MAXSEQ)
		return 0;
	make_rec(exp, *w, *s);
	return memcmp(exp, p, rs) == 0;
}

static void *writer(void *arg)
{
	int id = (int)(long)arg, fd = wfd[id];
	unsigned char rec[64];
	uint32_t seq = 0;

	pthread_barrier_wait(&bar);
	while (!stop && seq < MAXSEQ) {
		ssize_t n;

		make_rec(rec, id, seq);
		if (nonblock) {
			struct pollfd p = { .fd = fd, .events = POLLOUT };

			if (poll(&p, 1, 1000) <= 0)
				continue;
		}
		n = write(fd, rec, rs);
		if (n == rs) {
			seq++;
			continue;
		}
		if (n < 0 && (errno == EAGAIN || errno == EINTR)) {
			sched_yield();
			continue;
		}
		if (n >= 0)
			__atomic_add_fetch(&w_short, 1, __ATOMIC_RELAXED);
		else
			__atomic_add_fetch(&w_err, 1, __ATOMIC_RELAXED);
		break;
	}
	written[id] = seq;
	close(fd);
	wdone[id] = 1;
	return NULL;
}

static void *reader(void *arg)
{
	int id = (int)(long)arg, fd = rfd[id];
	struct rstat *st = &rst[id];
	unsigned char buf[64 * MAXK];
	int64_t last[MAXW];
	unsigned seed = 12345u + id * 7919u;

	for (int i = 0; i < MAXW; i++)
		last[i] = -1;
	pthread_barrier_wait(&bar);
	for (;;) {
		int k = 1 + rand_r(&seed) % MAXK;
		ssize_t n;

		if (nonblock) {
			struct pollfd p = { .fd = fd, .events = POLLIN };

			if (poll(&p, 1, 1000) <= 0)
				continue;
		}
		n = read(fd, buf, (size_t)k * rs);
		if (n == 0)
			break;			/* het file: moi writer da dong */
		if (n < 0) {
			if (errno == EAGAIN || errno == EINTR) {
				st->eagain++;
				continue;
			}
			st->err++;
			break;
		}
		st->bytes += n;
		if (n % rs)
			st->misalign++;
		for (ssize_t off = 0; off + rs <= n; off += rs) {
			int w;
			uint32_t s;
			uint64_t bit, old;

			if (!check_rec(buf + off, &w, &s)) {
				if (st->corrupt++ < 3)
					fprintf(stderr, "  [reader %d] ban ghi hong tai byte %zd cua lan doc %zd byte\n",
						id, off, n);
				continue;
			}
			bit = 1ull << (s & 63);
			old = __atomic_fetch_or(&seen[w][s >> 6], bit, __ATOMIC_RELAXED);
			if (old & bit) {
				if (st->dup++ < 3)
					fprintf(stderr, "  [reader %d] ban ghi (w=%d, seq=%u) bi doc hai lan\n",
						id, w, s);
			}
			if ((int64_t)s <= last[w]) {
				if (st->order++ < 3)
					fprintf(stderr, "  [reader %d] sai thu tu: w=%d seq=%u sau seq=%lld\n",
						id, w, s, (long long)last[w]);
			}
			last[w] = s;
			st->recs++;
		}
	}
	close(fd);
	rdone[id] = 1;
	return NULL;
}

static int all_done(volatile int *d, int n)
{
	for (int i = 0; i < n; i++)
		if (!d[i])
			return 0;
	return 1;
}

int main(int argc, char **argv)
{
	pthread_t wt[MAXW], rt[MAXR];
	long long tot_w = 0, missing = 0, phantom = 0;
	struct rstat sum = { 0 };
	long t0, deadline;
	int c, ok, hung = 0;

	setvbuf(stdout, NULL, _IOLBF, 0);
	while ((c = getopt(argc, argv, "d:w:r:s:t:n")) != -1) {
		switch (c) {
		case 'd': devp = optarg; break;
		case 'w': nw = atoi(optarg); break;
		case 'r': nr = atoi(optarg); break;
		case 's': rs = atoi(optarg); break;
		case 't': secs = atoi(optarg); break;
		case 'n': nonblock = 1; break;
		default:
			fprintf(stderr, "dung: %s -d dev -w N -r N -s 16..64 -t giay [-n]\n", argv[0]);
			return 2;
		}
	}
	if (nw < 1 || nw > MAXW || nr < 1 || nr > MAXR || rs < 16 || rs > 64) {
		fprintf(stderr, "tham so khong hop le\n");
		return 2;
	}

	printf("sbstress: dev=%s writers=%d readers=%d record=%d byte time=%ds mode=%s\n",
	       devp, nw, nr, rs, secs, nonblock ? "O_NONBLOCK+poll" : "blocking");
	for (int i = 0; i < nw; i++) {
		seen[i] = calloc(MAXSEQ / 64, sizeof(uint64_t));
		wfd[i] = open(devp, O_WRONLY | (nonblock ? O_NONBLOCK : 0));
		if (!seen[i] || wfd[i] < 0) {
			perror("open/calloc writer");
			return 2;
		}
	}
	for (int i = 0; i < nr; i++) {
		rfd[i] = open(devp, O_RDONLY | (nonblock ? O_NONBLOCK : 0));
		if (rfd[i] < 0) {
			perror("open reader");
			return 2;
		}
	}

	pthread_barrier_init(&bar, NULL, nw + nr + 1);
	for (long i = 0; i < nw; i++)
		pthread_create(&wt[i], NULL, writer, (void *)i);
	for (long i = 0; i < nr; i++)
		pthread_create(&rt[i], NULL, reader, (void *)i);
	pthread_barrier_wait(&bar);
	t0 = now_ms();

	for (int t = 1; t <= secs; t++) {
		sleep_ms(t0 + t * 1000L - now_ms());
		if (t % 10 == 0 || t == secs) {
			long long r = 0;

			for (int i = 0; i < nr; i++)
				r += __atomic_load_n(&rst[i].recs, __ATOMIC_RELAXED);
			printf("  t=%3ds  da doc %lld ban ghi\n", t, r);
		}
	}
	stop = 1;

	/* Cho writer dung va reader doc het; qua 30 giay coi nhu bi treo. */
	deadline = now_ms() + 30000;
	while (now_ms() < deadline && !(all_done(wdone, nw) && all_done(rdone, nr)))
		sleep_ms(20);
	if (!all_done(wdone, nw) || !all_done(rdone, nr)) {
		int bw = 0, br = 0;

		for (int i = 0; i < nw; i++)
			bw += !wdone[i];
		for (int i = 0; i < nr; i++)
			br += !rdone[i];
		printf("  LOI: %d writer va %d reader khong ket thuc sau 30 giay (treo)\n", bw, br);
		hung = 1;
	} else {
		for (int i = 0; i < nw; i++)
			pthread_join(wt[i], NULL);
		for (int i = 0; i < nr; i++)
			pthread_join(rt[i], NULL);
	}

	for (int i = 0; i < nr; i++) {
		sum.recs += rst[i].recs;
		sum.bytes += rst[i].bytes;
		sum.dup += rst[i].dup;
		sum.corrupt += rst[i].corrupt;
		sum.order += rst[i].order;
		sum.misalign += rst[i].misalign;
		sum.err += rst[i].err;
	}
	/* Dem bit: seq < written[w] phai co mat dung mot lan, seq >= written[w]
	 * khong duoc xuat hien. */
	for (int w = 0; w < nw; w++) {
		uint64_t n = hung ? 0 : written[w], lo = 0, hi = 0;

		tot_w += n;
		for (uint64_t i = 0; i < MAXSEQ / 64; i++) {
			uint64_t word = seen[w][i], base = i * 64, mask;

			if (!word)
				continue;
			if (base + 64 <= n) {
				lo += __builtin_popcountll(word);
			} else if (base >= n) {
				hi += __builtin_popcountll(word);
			} else {
				mask = (1ull << (n - base)) - 1;
				lo += __builtin_popcountll(word & mask);
				hi += __builtin_popcountll(word & ~mask);
			}
		}
		missing += n - lo;
		phantom += hi;
	}

	printf("  ket qua: ghi %lld ban ghi, doc %lld ban ghi (%lld byte) trong %.1f s\n",
	       tot_w, sum.recs, sum.bytes, (now_ms() - t0) / 1000.0);
	for (int w = 0; w < nw; w++)
		printf("    writer %d: %u ban ghi\n", w, hung ? 0 : written[w]);
	printf("  mat=%lld  doc_hai_lan=%lld  tron_lan(hong)=%lld  sai_thu_tu=%lld  doc_le_ban_ghi=%lld\n",
	       missing, sum.dup, sum.corrupt, sum.order, sum.misalign);
	printf("  write_ngan=%lld  loi_write=%lld  loi_read=%lld  khong_ro_nguon=%lld\n",
	       w_short, w_err, sum.err, phantom);

	ok = !hung && tot_w > 0 && missing == 0 && sum.dup == 0 && sum.corrupt == 0 &&
	     sum.order == 0 && sum.misalign == 0 && w_short == 0 && w_err == 0 &&
	     sum.err == 0 && phantom == 0 && sum.recs == tot_w;
	printf("  => %s\n", ok ? "PASS" : "FAIL");
	fflush(stdout);
	/* Thoat ngay ca khi con thread bi treo trong driver. */
	_exit(ok ? 0 : 1);
}
