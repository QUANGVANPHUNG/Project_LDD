// SPDX-License-Identifier: GPL-2.0
/*
 * sbpipe - character device hoat dong nhu pipe, phat trien tu simplebuf (Lab 5).
 *
 * Module tao hai thiet bi /dev/sbpipe0 va /dev/sbpipe1. Moi thiet bi co:
 *   - mot ring buffer rieng dung luong "capacity" byte (tham so module),
 *   - mot mutex rieng bao ve toan bo trang thai cua thiet bi,
 *   - hai wait queue rieng: readq (tien trinh doc cho du lieu) va
 *     writeq (tien trinh ghi cho cho trong).
 * Hai thiet bi khong dung chung bat ky bien trang thai nao.
 *
 * Bat bien cua ring buffer (luon dung khi khong ai giu lock):
 *   0 <= count <= size,  0 <= head, tail < size,
 *   head == (tail + count) % size,  so cho trong = size - count.
 *
 * Cac bien the loi co y (chi bat khi build voi BUG=..., xem Makefile), dung de
 * chung minh bo test phat hien duoc loi that:
 *   SBPIPE_BUG_NOLOCK       - bo khoa trong read()/write()
 *   SBPIPE_BUG_SLEEP_LOCKED - ngu tren wait queue trong khi van giu mutex
 *   SBPIPE_BUG_SPIN_SLEEP   - goi copy_*_user() trong khi giu spinlock
 */
#define pr_fmt(fmt) KBUILD_MODNAME ": " fmt

#include <linux/module.h>
#include <linux/init.h>
#include <linux/kernel.h>
#include <linux/fs.h>
#include <linux/cdev.h>
#include <linux/device.h>
#include <linux/err.h>
#include <linux/errno.h>
#include <linux/uaccess.h>
#include <linux/mutex.h>
#include <linux/spinlock.h>
#include <linux/wait.h>
#include <linux/poll.h>
#include <linux/sched/signal.h>
#include <linux/mm.h>
#include <linux/slab.h>
#include <linux/version.h>

#define DEVICE_NAME	"sbpipe"
#define DEVICE_COUNT	2
#define SBPIPE_ATOMIC	64		/* write() <= 64 byte duoc luu tron ven */
#define SBPIPE_MAX_CAP	(1U << 20)	/* gioi han tren cua capacity: 1 MiB */

static unsigned int capacity = 4096;
module_param(capacity, uint, 0444);
MODULE_PARM_DESC(capacity, "Dung luong ring buffer cua moi thiet bi (byte), mac dinh 4096");

struct sbpipe_device {
	struct cdev cdev;
	dev_t devt;
	size_t size;			/* = capacity, chi doc sau khi khoi tao */

	struct mutex lock;		/* bao ve tat ca cac truong ben duoi */
	char *buf;			/* vung nho ring buffer, size byte */
	size_t head;			/* vi tri se ghi byte tiep theo */
	size_t tail;			/* vi tri cua byte cu nhat */
	size_t count;			/* so byte dang nam trong buffer */
	unsigned int nreaders;		/* so file dang mo co quyen doc */
	unsigned int nwriters;		/* so file dang mo co quyen ghi */

	wait_queue_head_t readq;	/* reader cho: count > 0 hoac nwriters == 0 */
	wait_queue_head_t writeq;	/* writer cho: du cho trong */
#ifdef SBPIPE_BUG_SPIN_SLEEP
	spinlock_t dbg_lock;
#endif
};

static dev_t first_dev;
static struct class *sbclass;
static struct sbpipe_device devices[DEVICE_COUNT];

/* ------------------------------------------------------------------ */
/* Khoa thiet bi. Bien the NOLOCK bien hai ham nay thanh rong.          */
/* ------------------------------------------------------------------ */
#ifdef SBPIPE_BUG_NOLOCK
static inline int sb_lock(struct sbpipe_device *dev)
{
	return 0;
}

static inline void sb_unlock(struct sbpipe_device *dev)
{
}
#else
static inline int sb_lock(struct sbpipe_device *dev)
{
	/* Cho phep tin hieu cat ngang khi dang cho khoa. */
	return mutex_lock_interruptible(&dev->lock);
}

static inline void sb_unlock(struct sbpipe_device *dev)
{
	mutex_unlock(&dev->lock);
}
#endif

#ifdef SBPIPE_BUG_SPIN_SLEEP
#define sb_spin_begin(dev)	spin_lock(&(dev)->dbg_lock)
#define sb_spin_end(dev)	spin_unlock(&(dev)->dbg_lock)
#else
#define sb_spin_begin(dev)	do { } while (0)
#define sb_spin_end(dev)	do { } while (0)
#endif

/*
 * Dieu kien danh thuc, duoc wait_event_interruptible() danh gia khi KHONG giu
 * lock (khong duoc lay mutex o day vi luc do tien trinh da o trang thai
 * TASK_INTERRUPTIBLE). Day chi la goi y; sau khi thuc day, read()/write() lay
 * lai lock va kiem tra lai dieu kien that su.
 */
static bool sb_readable(struct sbpipe_device *dev)
{
	return READ_ONCE(dev->count) > 0 || READ_ONCE(dev->nwriters) == 0;
}

static bool sb_writable(struct sbpipe_device *dev, size_t need)
{
	return dev->size - READ_ONCE(dev->count) >= need;
}

/* ------------------------------------------------------------------ */
/* file_operations                                                      */
/* ------------------------------------------------------------------ */
static int sbpipe_open(struct inode *inode, struct file *filp)
{
	struct sbpipe_device *dev;

	dev = container_of(inode->i_cdev, struct sbpipe_device, cdev);
	filp->private_data = dev;

	/* Thiet bi la luong tuan tu: lseek/pread/pwrite tra ve -ESPIPE. */
	stream_open(inode, filp);

	mutex_lock(&dev->lock);
	if (filp->f_mode & FMODE_READ)
		dev->nreaders++;
	if (filp->f_mode & FMODE_WRITE)
		WRITE_ONCE(dev->nwriters, dev->nwriters + 1);
	mutex_unlock(&dev->lock);
	return 0;
}

static int sbpipe_release(struct inode *inode, struct file *filp)
{
	struct sbpipe_device *dev = filp->private_data;
	bool last_writer = false;

	mutex_lock(&dev->lock);
	if (filp->f_mode & FMODE_READ)
		dev->nreaders--;
	if (filp->f_mode & FMODE_WRITE) {
		WRITE_ONCE(dev->nwriters, dev->nwriters - 1);
		last_writer = (dev->nwriters == 0);
	}
	mutex_unlock(&dev->lock);

	/* Writer cuoi cung da dong: reader dang ngu phai thuc day de tra ve 0. */
	if (last_writer)
		wake_up_interruptible(&dev->readq);
	return 0;
}

static ssize_t sbpipe_read(struct file *filp, char __user *ubuf,
			   size_t len, loff_t *ppos)
{
	struct sbpipe_device *dev = filp->private_data;
	size_t n, first;
	ssize_t ret;

	if (len == 0)
		return 0;

	if (sb_lock(dev))
		return -ERESTARTSYS;

	while (dev->count == 0) {
		if (dev->nwriters == 0) {
			/* Buffer rong va khong con ai ghi: het file. */
			sb_unlock(dev);
			return 0;
		}
#ifdef SBPIPE_BUG_SLEEP_LOCKED
		/* LOI CO Y: ngu ma van giu lock -> writer khong vao duoc. */
		if (filp->f_flags & O_NONBLOCK) {
			sb_unlock(dev);
			return -EAGAIN;
		}
		if (wait_event_interruptible(dev->readq, sb_readable(dev))) {
			sb_unlock(dev);
			return -ERESTARTSYS;
		}
#else
		sb_unlock(dev);			/* (1) nha lock truoc khi ngu */
		if (filp->f_flags & O_NONBLOCK)
			return -EAGAIN;
		if (wait_event_interruptible(dev->readq, sb_readable(dev)))
			return -ERESTARTSYS;	/* (2) bi tin hieu danh thuc */
		if (sb_lock(dev))		/* (3) lay lai lock */
			return -ERESTARTSYS;
		/* (4) quay lai while: kiem tra lai dieu kien duoi lock */
#endif
	}

	/* Doc toi da len byte, byte cu nhat (tai tail) truoc. */
	n = min3(len, dev->count, dev->size);
	first = min(n, dev->size - dev->tail);

	sb_spin_begin(dev);
	if (copy_to_user(ubuf, dev->buf + dev->tail, first) ||
	    copy_to_user(ubuf + first, dev->buf, n - first)) {
		sb_spin_end(dev);
		/* Con tro user hong: khong xoa byte nao khoi buffer. */
		ret = -EFAULT;
		goto out;
	}
	sb_spin_end(dev);

	dev->tail = (dev->tail + n) % dev->size;
	WRITE_ONCE(dev->count, dev->count - n);
	ret = n;
out:
	sb_unlock(dev);
	if (ret > 0)
		wake_up_interruptible(&dev->writeq);	/* da co cho trong */
	return ret;
}

static ssize_t sbpipe_write(struct file *filp, const char __user *ubuf,
			    size_t len, loff_t *ppos)
{
	struct sbpipe_device *dev = filp->private_data;
	size_t need, n, first;
	ssize_t ret;

	if (len == 0)
		return 0;

	/*
	 * write() <= 64 byte phai duoc luu mot lan: cho den khi du cho cho ca
	 * khoi. write() lon hon chi can con it nhat 1 byte trong, luu duoc bao
	 * nhieu thi tra ve bay nhieu.
	 */
	need = (len <= SBPIPE_ATOMIC) ? len : 1;

	if (sb_lock(dev))
		return -ERESTARTSYS;

	while (dev->size - dev->count < need) {
#ifdef SBPIPE_BUG_SLEEP_LOCKED
		/* LOI CO Y: ngu ma van giu lock -> reader khong vao duoc. */
		if (filp->f_flags & O_NONBLOCK) {
			sb_unlock(dev);
			return -EAGAIN;
		}
		if (wait_event_interruptible(dev->writeq,
					     sb_writable(dev, need))) {
			sb_unlock(dev);
			return -ERESTARTSYS;
		}
#else
		sb_unlock(dev);			/* (1) nha lock truoc khi ngu */
		if (filp->f_flags & O_NONBLOCK)
			return -EAGAIN;
		if (wait_event_interruptible(dev->writeq,
					     sb_writable(dev, need)))
			return -ERESTARTSYS;	/* (2) bi tin hieu danh thuc */
		if (sb_lock(dev))		/* (3) lay lai lock */
			return -ERESTARTSYS;
		/* (4) quay lai while: kiem tra lai dieu kien duoi lock */
#endif
	}

	/* Luu nhieu nhat co the (khong vuot qua so cho trong). */
	n = min3(len, dev->size - dev->count, dev->size);
	first = min(n, dev->size - dev->head);

	/*
	 * Chep thang vao vung trong cua ring buffer. Neu that bai, head/count
	 * giu nguyen nen du lieu dang co trong buffer khong thay doi.
	 */
	sb_spin_begin(dev);
	if (copy_from_user(dev->buf + dev->head, ubuf, first) ||
	    copy_from_user(dev->buf, ubuf + first, n - first)) {
		sb_spin_end(dev);
		ret = -EFAULT;
		goto out;
	}
	sb_spin_end(dev);

	dev->head = (dev->head + n) % dev->size;
	WRITE_ONCE(dev->count, dev->count + n);
	ret = n;
out:
	sb_unlock(dev);
	if (ret > 0)
		wake_up_interruptible(&dev->readq);	/* da co du lieu */
	return ret;
}

static __poll_t sbpipe_poll(struct file *filp, poll_table *wait)
{
	struct sbpipe_device *dev = filp->private_data;
	__poll_t mask = 0;

	poll_wait(filp, &dev->readq, wait);
	poll_wait(filp, &dev->writeq, wait);

	mutex_lock(&dev->lock);
	if (dev->count > 0)
		mask |= EPOLLIN | EPOLLRDNORM;		/* co du lieu de doc */
	if (dev->count < dev->size)
		mask |= EPOLLOUT | EPOLLWRNORM;		/* con cho trong */
	if (dev->count == 0 && dev->nwriters == 0)
		mask |= EPOLLHUP;			/* read() se tra ve 0 */
	mutex_unlock(&dev->lock);

	return mask;
}

static const struct file_operations sbpipe_fops = {
	.owner		= THIS_MODULE,
	.open		= sbpipe_open,
	.release	= sbpipe_release,
	.read		= sbpipe_read,
	.write		= sbpipe_write,
	.poll		= sbpipe_poll,
#if LINUX_VERSION_CODE < KERNEL_VERSION(6, 12, 0)
	.llseek		= no_llseek,
#endif
};

/* ------------------------------------------------------------------ */
/* Khoi tao / huy                                                       */
/* ------------------------------------------------------------------ */
#if LINUX_VERSION_CODE >= KERNEL_VERSION(6, 2, 0)
static char *sbpipe_devnode(const struct device *dev, umode_t *mode)
#else
static char *sbpipe_devnode(struct device *dev, umode_t *mode)
#endif
{
	if (mode)
		*mode = 0666;
	return NULL;
}

static int sbpipe_setup(struct sbpipe_device *dev, int index)
{
	struct device *node;
	int ret;

	dev->devt = MKDEV(MAJOR(first_dev), MINOR(first_dev) + index);
	dev->size = capacity;
	dev->head = 0;
	dev->tail = 0;
	dev->count = 0;
	dev->nreaders = 0;
	dev->nwriters = 0;
	mutex_init(&dev->lock);
	init_waitqueue_head(&dev->readq);
	init_waitqueue_head(&dev->writeq);
#ifdef SBPIPE_BUG_SPIN_SLEEP
	spin_lock_init(&dev->dbg_lock);
#endif

	dev->buf = kvzalloc(dev->size, GFP_KERNEL);
	if (!dev->buf) {
		ret = -ENOMEM;
		goto err_mutex;
	}

	cdev_init(&dev->cdev, &sbpipe_fops);
	dev->cdev.owner = THIS_MODULE;
	ret = cdev_add(&dev->cdev, dev->devt, 1);
	if (ret)
		goto err_buf;

	node = device_create(sbclass, NULL, dev->devt, NULL,
			     DEVICE_NAME "%d", index);
	if (IS_ERR(node)) {
		ret = PTR_ERR(node);
		goto err_cdev;
	}
	return 0;

err_cdev:
	cdev_del(&dev->cdev);
err_buf:
	kvfree(dev->buf);
	dev->buf = NULL;
err_mutex:
	mutex_destroy(&dev->lock);
	return ret;
}

static void sbpipe_teardown(struct sbpipe_device *dev)
{
	device_destroy(sbclass, dev->devt);
	cdev_del(&dev->cdev);
	kvfree(dev->buf);
	dev->buf = NULL;
	mutex_destroy(&dev->lock);
}

static int __init sbpipe_init(void)
{
	int i, ret;

	if (capacity < SBPIPE_ATOMIC || capacity > SBPIPE_MAX_CAP) {
		pr_err("capacity=%u khong hop le (can %d..%u)\n",
		       capacity, SBPIPE_ATOMIC, SBPIPE_MAX_CAP);
		return -EINVAL;
	}

	ret = alloc_chrdev_region(&first_dev, 0, DEVICE_COUNT, DEVICE_NAME);
	if (ret < 0)
		return ret;

#if LINUX_VERSION_CODE >= KERNEL_VERSION(6, 4, 0)
	sbclass = class_create(DEVICE_NAME);
#else
	sbclass = class_create(THIS_MODULE, DEVICE_NAME);
#endif
	if (IS_ERR(sbclass)) {
		ret = PTR_ERR(sbclass);
		goto err_region;
	}
	sbclass->devnode = sbpipe_devnode;

	for (i = 0; i < DEVICE_COUNT; i++) {
		ret = sbpipe_setup(&devices[i], i);
		if (ret)
			goto err_devices;
	}

#if defined(SBPIPE_BUG_NOLOCK)
	pr_notice("bien the loi co y: NOLOCK\n");
#elif defined(SBPIPE_BUG_SLEEP_LOCKED)
	pr_notice("bien the loi co y: SLEEP_LOCKED\n");
#elif defined(SBPIPE_BUG_SPIN_SLEEP)
	pr_notice("bien the loi co y: SPIN_SLEEP\n");
#endif
	pr_info("loaded: major=%u, %d devices, capacity=%u\n",
		MAJOR(first_dev), DEVICE_COUNT, capacity);
	return 0;

err_devices:
	while (--i >= 0)
		sbpipe_teardown(&devices[i]);
	class_destroy(sbclass);
err_region:
	unregister_chrdev_region(first_dev, DEVICE_COUNT);
	return ret;
}

static void __exit sbpipe_exit(void)
{
	int i;

	for (i = DEVICE_COUNT - 1; i >= 0; i--)
		sbpipe_teardown(&devices[i]);
	class_destroy(sbclass);
	unregister_chrdev_region(first_dev, DEVICE_COUNT);
	pr_info("unloaded\n");
}

module_init(sbpipe_init);
module_exit(sbpipe_exit);

MODULE_LICENSE("GPL");
MODULE_AUTHOR("Phung Van Quang");
MODULE_DESCRIPTION("sbpipe: pipe-like character device developed from simplebuf");
