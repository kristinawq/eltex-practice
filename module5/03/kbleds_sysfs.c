#include <linux/init.h>
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/kobject.h>
#include <linux/sysfs.h>
#include <linux/workqueue.h>
#include <linux/jiffies.h>
#include <linux/tty.h>
#include <linux/tty_driver.h>
#include <linux/kd.h>
#include <linux/vt_kern.h>
#include <linux/console_struct.h>

#define SYSFS_DIR_NAME    "kbleds"
#define BLINK_INTERVAL_MS 200
#define LED_MASK_OFF      0U
#define LED_MASK_MAX      0x07U
#define LEDS_RESTORE      0xFFUL
#define LED_SCROLL_BIT    0x01U
#define LED_NUM_BIT       0x02U
#define LED_CAPS_BIT      0x04U

static struct kobject *kbleds_kobj;
static unsigned int led_mask = LED_MASK_OFF;
static bool leds_lit;
static struct delayed_work blink_work;

static int kbleds_set(unsigned long value)
{
	struct vc_data *vc;
	struct tty_struct *tty;
	int ret = -ENODEV;

	vc = vc_cons[fg_console].d;
	if (!vc)
		return ret;

	tty = tty_port_tty_get(&vc->port);
	if (!tty)
		return ret;

	if (tty->driver && tty->driver->ops && tty->driver->ops->ioctl)
		ret = tty->driver->ops->ioctl(tty, KDSETLED, value);

	tty_kref_put(tty);
	return ret;
}

static void kbleds_work_fn(struct work_struct *work)
{
	unsigned int mask = READ_ONCE(led_mask);

	if (mask != LED_MASK_OFF) {
		leds_lit = !leds_lit;
		kbleds_set(leds_lit ? mask : LEDS_RESTORE);
	} else if (leds_lit) {
		leds_lit = false;
		kbleds_set(LEDS_RESTORE);
	}

	schedule_delayed_work(&blink_work, msecs_to_jiffies(BLINK_INTERVAL_MS));
}

static ssize_t mask_show(struct kobject *kobj, struct kobj_attribute *attr,
			 char *buf)
{
	return sysfs_emit(buf, "%u\n", READ_ONCE(led_mask));
}

static ssize_t mask_store(struct kobject *kobj, struct kobj_attribute *attr,
			  const char *buf, size_t count)
{
	unsigned int value;
	int ret;

	ret = kstrtouint(buf, 0, &value);
	if (ret)
		return ret;

	if (value > LED_MASK_MAX) {
		pr_warn("kbleds: invalid mask %u, allowed range is 0..%u\n",
			value, LED_MASK_MAX);
		return -EINVAL;
	}

	WRITE_ONCE(led_mask, value);

	pr_info("kbleds: mask=%u (scroll=%u num=%u caps=%u)\n", value,
		!!(value & LED_SCROLL_BIT), !!(value & LED_NUM_BIT),
		!!(value & LED_CAPS_BIT));

	return count;
}

static struct kobj_attribute mask_attribute = __ATTR_RW(mask);

static int __init kbleds_init(void)
{
	int ret;

	kbleds_kobj = kobject_create_and_add(SYSFS_DIR_NAME, kernel_kobj);
	if (!kbleds_kobj)
		return -ENOMEM;

	ret = sysfs_create_file(kbleds_kobj, &mask_attribute.attr);
	if (ret) {
		pr_err("kbleds: failed to create sysfs file\n");
		kobject_put(kbleds_kobj);
		return ret;
	}

	INIT_DELAYED_WORK(&blink_work, kbleds_work_fn);
	schedule_delayed_work(&blink_work, msecs_to_jiffies(BLINK_INTERVAL_MS));

	pr_info("kbleds: loaded, control file /sys/kernel/%s/%s\n",
		SYSFS_DIR_NAME, mask_attribute.attr.name);
	return 0;
}

static void __exit kbleds_exit(void)
{
	cancel_delayed_work_sync(&blink_work);
	kbleds_set(LEDS_RESTORE);
	sysfs_remove_file(kbleds_kobj, &mask_attribute.attr);
	kobject_put(kbleds_kobj);
	pr_info("kbleds: unloaded\n");
}

module_init(kbleds_init);
module_exit(kbleds_exit);

MODULE_LICENSE("GPL");
MODULE_AUTHOR("Kristina Vasileva <kristino4kawww@mail.ru>");
MODULE_DESCRIPTION("Blink keyboard LEDs via KDSETLED ioctl, controlled through sysfs");
MODULE_VERSION("1.0");
