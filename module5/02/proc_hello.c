#include <linux/init.h>
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/proc_fs.h>
#include <linux/uaccess.h>
#include <linux/mutex.h>
#include <linux/string.h>
#include <linux/version.h>

#if LINUX_VERSION_CODE < KERNEL_VERSION(5, 6, 0)
#error "This module requires Linux kernel 5.6 or newer (struct proc_ops)"
#endif

#define PROC_ENTRY_NAME "hello_proc"
#define PROC_ENTRY_MODE 0644
#define MSG_BUF_SIZE    128
#define DEFAULT_MSG     "Hello from kernel\n"

static char msg_buf[MSG_BUF_SIZE];
static size_t msg_len;
static struct proc_dir_entry *proc_entry;
static DEFINE_MUTEX(msg_lock);

static ssize_t hello_proc_read(struct file *file, char __user *ubuf,
			       size_t count, loff_t *ppos)
{
	ssize_t ret;

	if (mutex_lock_interruptible(&msg_lock))
		return -ERESTARTSYS;

	ret = simple_read_from_buffer(ubuf, count, ppos, msg_buf, msg_len);

	mutex_unlock(&msg_lock);
	return ret;
}

static ssize_t hello_proc_write(struct file *file, const char __user *ubuf,
				size_t count, loff_t *ppos)
{
	char tmp[MSG_BUF_SIZE];

	if (count == 0)
		return 0;

	if (count >= MSG_BUF_SIZE) {
		pr_warn("%s: message too long (%zu bytes, max %d)\n",
			PROC_ENTRY_NAME, count, MSG_BUF_SIZE - 1);
		return -EINVAL;
	}

	if (copy_from_user(tmp, ubuf, count))
		return -EFAULT;

	if (mutex_lock_interruptible(&msg_lock))
		return -ERESTARTSYS;

	memcpy(msg_buf, tmp, count);
	msg_buf[count] = '\0';
	msg_len = count;

	mutex_unlock(&msg_lock);
	return count;
}

static const struct proc_ops hello_proc_ops = {
	.proc_read  = hello_proc_read,
	.proc_write = hello_proc_write,
};

static int __init hello_proc_init(void)
{
	strscpy(msg_buf, DEFAULT_MSG, MSG_BUF_SIZE);
	msg_len = strlen(msg_buf);

	proc_entry = proc_create(PROC_ENTRY_NAME, PROC_ENTRY_MODE, NULL,
				 &hello_proc_ops);
	if (!proc_entry) {
		pr_err("%s: failed to create /proc/%s\n",
		       PROC_ENTRY_NAME, PROC_ENTRY_NAME);
		return -ENOMEM;
	}

	pr_info("%s: /proc/%s created\n", PROC_ENTRY_NAME, PROC_ENTRY_NAME);
	return 0;
}

static void __exit hello_proc_exit(void)
{
	proc_remove(proc_entry);
	pr_info("%s: /proc/%s removed\n", PROC_ENTRY_NAME, PROC_ENTRY_NAME);
}

module_init(hello_proc_init);
module_exit(hello_proc_exit);

MODULE_LICENSE("GPL");
MODULE_AUTHOR("Kristina Vasileva <kristino4kawww@mail.ru>");
MODULE_DESCRIPTION("Kernel module exchanging data with userspace via /proc");
MODULE_VERSION("1.0");
