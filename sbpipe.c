#define pr_fmt(fmt) "sbpipe: " fmt

#include <linux/module.h>
#include <linux/init.h>
#include <linux/kernel.h>
#include <linux/fs.h>
#include <linux/cdev.h>
#include <linux/device.h>
#include <linux/err.h>
#include <linux/errno.h>
#include <linux/uaccess.h>
#include <linux/slab.h>
#include <linux/mm.h>
#include <linux/mutex.h>
#include <linux/wait.h>
#include <linux/poll.h>
#include <linux/minmax.h>

#if defined(SBPIPE_BROKEN_NOLOCK) && defined(SBPIPE_BROKEN_SLEEP_LOCKED)
#error "Chon toi da mot loai loi"
#endif

#define DEVICE_NAME		"sbpipe"
#define SBPIPE_NDEV		2
#define SBPIPE_ATOMIC	64

#define SBPIPE_MAX_CAPACITY (1 << 20)

static unsigned int capacity  = 4096;
module_param(capacity, uint, 0444);
MODULE_PARM_DESC(capacity, "kich co ring buffer");

struct sbpipe_dev {
	struct cdev			cdev;
	dev_t				devt;
	struct mutex		lock;
	wait_queue_head_t	readq;
	wait_queue_head_t	writeq;
	char				*buf;

	size_t				rd;
	size_t				count;
	unsigned int		nwriters;
};

static struct sbpipe_dev sbdevs[SBPIPE_NDEV];
static struct class *sbclass;
static dev_t base_devt;

static inline int sb_lock(struct sbpipe_dev *d) {
	#ifdef SBPIPE_BROKEN_NOLOCK
		return 0;
	#else
		return mutex_lock_interruptible(&d->lock);
	#endif
}

static inline void sb_unlock(struct sbpipe_dev *d)
{
#ifndef SBPIPE_BROKEN_NOLOCK
	mutex_unlock(&d->lock);
#endif
}


static inline size_t sb_space(const struct sbpipe_dev *d) {
	size_t cnt = READ_ONCE(d->count);
	return cnt >= capacity ? 0 : capacity - cnt;
}

static inline bool sb_readable(const struct sbpipe_dev *d) {
	return READ_ONCE(d->count) > 0 || READ_ONCE(d->nwriters) == 0;
}

static int sbpipe_open(struct inode *inode, struct file *filp)
{
	struct sbpipe_dev *d = container_of(inode->i_cdev, struct sbpipe_dev, cdev);

	filp->private_data = d;

	if (filp->f_mode & FMODE_WRITE) {
			mutex_lock(&d->lock);
			WRITE_ONCE(d->nwriters, d->nwriters + 1);
			mutex_unlock(&d->lock);
	}

	pr_debug("mo device co minor %u (%s%s)\n", MINOR(d->devt),
		(filp->f_mode & FMODE_READ) ? "r" : "",
		(filp->f_mode & FMODE_WRITE) ? "w" : "");

	return stream_open(inode, filp);
}

static int sbpipe_release(struct inode *inode, struct file *filp) {
	struct sbpipe_dev *d = filp->private_data;

	if (filp->f_mode & FMODE_WRITE) {
		mutex_lock(&d->lock);
		WRITE_ONCE(d->nwriters, d->nwriters - 1);
		mutex_unlock(&d->lock);
		/*
		 * If that was the last writer, readers sleeping on an empty buffer
		 * must wake up and return 0 (EOF). Pollers sleep on readq too.
		 */
		wake_up_interruptible(&d->readq);
	}

	pr_debug("release driver co minor %u\n", MINOR(d->devt));
	return 0;
}

static ssize_t sbpipe_read(struct file *filp, char __user *ubuf,
                           size_t len, loff_t *ppos)

{
	struct sbpipe_dev *d = filp->private_data;
	size_t n, first;

	if (len == 0)
		return 0;

	if (sb_lock(d))
		return -ERESTARTSYS;

	while (d->count == 0) {
		if (d->nwriters == 0) {
			sb_unlock(d);
			return 0;
		}
		
		if (filp->f_flags & O_NONBLOCK) {
			sb_unlock(d);
			return -EAGAIN;
		}

#ifdef SBPIPE_BROKEN_SLEEP_LOCKED
		if (wait_event_interruptible(d->readq, sb_readable(d))) {
			sb_unlock(d);
			return -ERESTARTSYS;
		}
#else
		sb_unlock(d);
		if (wait_event_interruptible(d->readq, sb_readable(d)))
			return -ERESTARTSYS;
		if (sb_lock(d))
			return -ERESTARTSYS;
#endif

	}	

	n = min3(len, d->count, (size_t)capacity);
	first = min_t(size_t, n, capacity - d->rd);

	if (copy_to_user(ubuf, d->buf + d->rd, first)||
		copy_to_user(ubuf + first, d->buf, n - first)) {
		sb_unlock(d);
		return -EFAULT;
	}

	d->rd = (d->rd + n) % capacity;
	WRITE_ONCE(d->count, d->count - n);
	sb_unlock(d);

	wake_up_interruptible(&d->writeq);
	return n;

}

static ssize_t sbpipe_write(struct file *filp, const char __user *ubuf,
				size_t len, loff_t *ppos)
{
	struct sbpipe_dev *d = filp->private_data;
	size_t need, n, wr, first;

	if (len == 0)
		return 0;

	need = (len <= SBPIPE_ATOMIC) ? len : 1;

	if (sb_lock(d))
		return -ERESTARTSYS;

	while (sb_space(d) < need) {
		if (filp->f_flags & O_NONBLOCK) {
			sb_unlock(d);
			return -EAGAIN;
		}

#ifdef SBPIPE_BROKEN_SLEEP_LOCKED
		if (wait_event_interruptible(d->writeq, sb_space(d) >= need)) {
			sb_unlock(d);
			return -ERESTARTSYS;
		}
#else
		sb_unlock(d);
		if (wait_event_interruptible(d->writeq, sb_space(d) >= need))
			return -ERESTARTSYS;
		if (sb_lock(d))
			return -ERESTARTSYS;
#endif
	}

	n = min(len, sb_space(d));
	wr = (d->rd + d->count) % capacity;
	first = min_t(size_t, n, capacity - wr);

	if (copy_from_user(d->buf + wr, ubuf, first) ||
	    copy_from_user(d->buf, ubuf + first, n - first)) {
		sb_unlock(d);
		return -EFAULT;
	}

	WRITE_ONCE(d->count, d->count + n);
	sb_unlock(d);

	wake_up_interruptible(&d->readq);
	return n;
}

static __poll_t sbpipe_poll(struct file *filp, poll_table *wait)
{
	struct sbpipe_dev *d = filp->private_data;
	__poll_t mask = 0;
	size_t cnt;

	poll_wait(filp, &d->readq, wait);
	poll_wait(filp, &d->writeq, wait);

	cnt = READ_ONCE(d->count);
	if (cnt > 0)
		mask |= EPOLLIN | EPOLLRDNORM;
	if (cnt < capacity)
		mask |= EPOLLOUT | EPOLLWRNORM;
	if ((filp->f_mode & FMODE_READ) && cnt == 0 && READ_ONCE(d->nwriters) == 0)
		mask |= EPOLLHUP;

	return mask;
}


static const struct file_operations sbpipe_fops = {
	.owner   = THIS_MODULE,
	.open    = sbpipe_open,
	.release = sbpipe_release,
	.read    = sbpipe_read,
	.write   = sbpipe_write,
	.poll    = sbpipe_poll,
};

static int sbpipe_setup(struct sbpipe_dev *d, unsigned int idx)
{
	struct device *node;
	int ret;

	d->buf = kvzalloc(capacity, GFP_KERNEL);
	if (!d->buf)
		return -ENOMEM;

	d->rd = 0;
	d->count = 0;
	d->nwriters = 0;

	mutex_init(&d->lock);
	init_waitqueue_head(&d->readq);
	init_waitqueue_head(&d->writeq);
	d->devt = MKDEV(MAJOR(base_devt), MINOR(base_devt) + idx);

	cdev_init(&d->cdev, &sbpipe_fops);
	d->cdev.owner = THIS_MODULE;
	ret = cdev_add(&d->cdev, d->devt, 1);
	if (ret)
		goto err_buf;

	node = device_create(sbclass, NULL, d->devt, NULL, DEVICE_NAME "%u", idx);

	if (IS_ERR(node)) {
		ret = PTR_ERR(node);
		goto err_cdev;
	}

	return 0;

err_cdev:
	cdev_del(&d->cdev);
err_buf:
	mutex_destroy(&d->lock);
	kvfree(d->buf);
	d->buf = NULL;
	return ret;
}

static void sbpipe_teardown(struct sbpipe_dev *d)
{
	device_destroy(sbclass, d->devt);
	cdev_del(&d->cdev);
	mutex_destroy(&d->lock);
	kvfree(d->buf);
	d->buf = NULL;

}

static int __init sbpipe_init(void)
{
	unsigned int i;
	int ret;

	if (capacity < SBPIPE_ATOMIC || capacity > SBPIPE_MAX_CAPACITY) {
		pr_err("kich co bo nho khong hop le");
		return -EINVAL;
	}

	ret = alloc_chrdev_region(&base_devt, 0, SBPIPE_NDEV, DEVICE_NAME);
	if (ret < 0)
		return ret;

	sbclass = class_create(DEVICE_NAME);
	if (IS_ERR(sbclass)) {
		ret = PTR_ERR(sbclass);
		goto err_region;
	}

	for (i = 0; i < SBPIPE_NDEV; i++) {
		ret = sbpipe_setup(&sbdevs[i], i);
		if (ret)
			goto err_devices;
	}

#if defined(SBPIPE_BROKEN_NOLOCK)
	pr_notice("Loi tu tao: khong khoa trong doc va ghi\n");
#elif defined(SBPIPE_BROKEN_SLEEP_LOCKED)
	pr_notice("Loi tu tao: ngu khi dang giu khoa\n");
#endif

	pr_info("Dang ky %u thiet bi (major=%u, capacity=%u)\n",
		SBPIPE_NDEV, MAJOR(base_devt), capacity);
	return 0;

err_devices:
	while (i--)
		sbpipe_teardown(&sbdevs[i]);
	class_destroy(sbclass);

err_region:
	unregister_chrdev_region(base_devt, SBPIPE_NDEV);
	return ret;
}

static void __exit sbpipe_exit(void)
{
	unsigned int i;

	for (i = 0; i < SBPIPE_NDEV; i++)
		sbpipe_teardown(&sbdevs[i]);
	class_destroy(sbclass);
	unregister_chrdev_region(base_devt, SBPIPE_NDEV);
	pr_info("Huy dang ky driver\n");
}

module_init(sbpipe_init);
module_exit(sbpipe_exit);

MODULE_LICENSE("GPL");
MODULE_AUTHOR("Cao Quang Vinh");

