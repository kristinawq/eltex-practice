#include <linux/init.h>
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/fs.h>
#include <linux/device.h>
#include <linux/uaccess.h>
#include <linux/mutex.h>
#include <linux/string.h>
#include <linux/err.h>
#include <linux/version.h>

#define DEVICE_NAME  "chardev"
#define CLASS_NAME   "chardev_class"
#define DEVICE_MINOR 0
#define MSG_BUF_SIZE 128
#define DEFAULT_MSG  "Hello from chardev\n"

static int major;
static struct class *chardev_class;
static char msg_buf[MSG_BUF_SIZE];
static size_t msg_len;
static DEFINE_MUTEX(msg_lock);

static ssize_t device_read(struct file *filp, char __user *buffer,
			   size_t length, loff_t *offset)
{
	ssize_t ret;

	if (mutex_lock_interruptible(&msg_lock))
		return -ERESTARTSYS;

	ret = simple_read_from_buffer(buffer, length, offset, msg_buf, msg_len);

	mutex_unlock(&msg_lock);
	return ret;
}

static ssize_t device_write(struct file *filp, const char __user *buffer,
			    size_t length, loff_t *offset)
{
	char tmp[MSG_BUF_SIZE];

	if (length == 0)
		return 0;

	if (length >= MSG_BUF_SIZE) {
		pr_warn("%s: message too long (%zu bytes, max %d)\n",
			DEVICE_NAME, length, MSG_BUF_SIZE - 1);
		return -EINVAL;
	}

	if (copy_from_user(tmp, buffer, length))
		return -EFAULT;

	if (mutex_lock_interruptible(&msg_lock))
		return -ERESTARTSYS;

	memcpy(msg_buf, tmp, length);
	msg_buf[length] = '\0';
	msg_len = length;

	mutex_unlock(&msg_lock);
	return length;
}

static const struct file_operations chardev_fops = {
	.owner = THIS_MODULE,
	.read  = device_read,
	.write = device_write,
};

static int __init chardev_init(void)
{
	struct device *dev;
	int ret;

	strscpy(msg_buf, DEFAULT_MSG, MSG_BUF_SIZE);
	msg_len = strlen(msg_buf);

	major = register_chrdev(0, DEVICE_NAME, &chardev_fops);
	if (major < 0) {
		pr_err("%s: register_chrdev failed: %d\n", DEVICE_NAME, major);
		return major;
	}

#if LINUX_VERSION_CODE >= KERNEL_VERSION(6, 4, 0)
	chardev_class = class_create(CLASS_NAME);
#else
	chardev_class = class_create(THIS_MODULE, CLASS_NAME);
#endif
	if (IS_ERR(chardev_class)) {
		ret = PTR_ERR(chardev_class);
		pr_err("%s: class_create failed: %d\n", DEVICE_NAME, ret);
		goto err_unregister;
	}

	dev = device_create(chardev_class, NULL, MKDEV(major, DEVICE_MINOR),
			    NULL, DEVICE_NAME);
	if (IS_ERR(dev)) {
		ret = PTR_ERR(dev);
		pr_err("%s: device_create failed: %d\n", DEVICE_NAME, ret);
		goto err_class;
	}

	pr_info("%s: registered with major %d, device /dev/%s\n",
		DEVICE_NAME, major, DEVICE_NAME);
	return 0;

err_class:
	class_destroy(chardev_class);
err_unregister:
	unregister_chrdev(major, DEVICE_NAME);
	return ret;
}

static void __exit chardev_exit(void)
{
	device_destroy(chardev_class, MKDEV(major, DEVICE_MINOR));
	class_destroy(chardev_class);
	unregister_chrdev(major, DEVICE_NAME);
	pr_info("%s: unregistered\n", DEVICE_NAME);
}

module_init(chardev_init);
module_exit(chardev_exit);

MODULE_LICENSE("GPL");
MODULE_AUTHOR("Kristina Vasileva <kristino4kawww@mail.ru>");
MODULE_DESCRIPTION("Character device exchanging data with userspace");
MODULE_VERSION("1.0");
