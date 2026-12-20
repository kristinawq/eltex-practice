#include <linux/init.h>
#include <linux/module.h>
#include <linux/kernel.h>

static int __init hello_init(void)
{
	pr_info("hello: Hello, World! Module loaded.\n");
	return 0;
}

static void __exit hello_exit(void)
{
	pr_info("hello: Goodbye, World! Module unloaded.\n");
}

module_init(hello_init);
module_exit(hello_exit);

MODULE_LICENSE("Student Free License");
MODULE_AUTHOR("Kristina Vasileva <kristino4kawww@mail.ru>");
MODULE_DESCRIPTION("Hello World kernel module: lab work 1, module 5");
MODULE_VERSION("1.0");
