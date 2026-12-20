#define pr_fmt(fmt) KBUILD_MODNAME ": " fmt

#include <linux/init.h>
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/netfilter.h>
#include <linux/netfilter_ipv4.h>
#include <linux/ip.h>
#include <linux/inet.h>
#include <linux/list.h>
#include <linux/rculist.h>
#include <linux/rcupdate.h>
#include <linux/slab.h>
#include <linux/mutex.h>
#include <linux/proc_fs.h>
#include <linux/seq_file.h>
#include <linux/uaccess.h>
#include <linux/string.h>
#include <linux/atomic.h>
#include <net/net_namespace.h>

#define PROC_ENTRY_NAME "ipblock"
#define PROC_ENTRY_MODE 0644
#define MAX_BLOCKED     64
#define CMD_BUF_SIZE    64
#define CMD_ADD         "add"
#define CMD_DEL         "del"
#define CMD_CLEAR       "clear"

struct blocked_ip {
	__be32 addr;
	atomic_long_t hits;
	struct list_head node;
	struct rcu_head rcu;
};

static LIST_HEAD(blocked_list);
static DEFINE_MUTEX(list_lock);
static unsigned int blocked_count;
static struct proc_dir_entry *proc_entry;

static struct blocked_ip *find_entry(__be32 addr)
{
	struct blocked_ip *entry;

	list_for_each_entry(entry, &blocked_list, node) {
		if (entry->addr == addr)
			return entry;
	}

	return NULL;
}

static int ipblock_add(__be32 addr)
{
	struct blocked_ip *entry;
	int ret = 0;

	if (mutex_lock_interruptible(&list_lock))
		return -ERESTARTSYS;

	if (blocked_count >= MAX_BLOCKED) {
		ret = -ENOSPC;
		goto out;
	}

	if (find_entry(addr)) {
		ret = -EEXIST;
		goto out;
	}

	entry = kzalloc(sizeof(*entry), GFP_KERNEL);
	if (!entry) {
		ret = -ENOMEM;
		goto out;
	}

	entry->addr = addr;
	atomic_long_set(&entry->hits, 0);
	list_add_tail_rcu(&entry->node, &blocked_list);
	blocked_count++;
	pr_info("added %pI4\n", &addr);

out:
	mutex_unlock(&list_lock);
	return ret;
}

static int ipblock_del(__be32 addr)
{
	struct blocked_ip *entry;
	int ret = 0;

	if (mutex_lock_interruptible(&list_lock))
		return -ERESTARTSYS;

	entry = find_entry(addr);
	if (!entry) {
		ret = -ENOENT;
		goto out;
	}

	list_del_rcu(&entry->node);
	blocked_count--;
	kfree_rcu(entry, rcu);
	pr_info("removed %pI4\n", &addr);

out:
	mutex_unlock(&list_lock);
	return ret;
}

static int ipblock_clear(void)
{
	struct blocked_ip *entry;
	struct blocked_ip *tmp;

	if (mutex_lock_interruptible(&list_lock))
		return -ERESTARTSYS;

	list_for_each_entry_safe(entry, tmp, &blocked_list, node) {
		list_del_rcu(&entry->node);
		kfree_rcu(entry, rcu);
	}
	blocked_count = 0;
	pr_info("list cleared\n");

	mutex_unlock(&list_lock);
	return 0;
}

static unsigned int ipblock_hook(void *priv, struct sk_buff *skb,
				 const struct nf_hook_state *state)
{
	const struct iphdr *iph;
	struct blocked_ip *entry;
	unsigned int verdict = NF_ACCEPT;

	if (!skb)
		return NF_ACCEPT;

	iph = ip_hdr(skb);

	rcu_read_lock();
	list_for_each_entry_rcu(entry, &blocked_list, node) {
		if (entry->addr == iph->daddr) {
			atomic_long_inc(&entry->hits);
			verdict = NF_DROP;
			break;
		}
	}
	rcu_read_unlock();

	if (verdict == NF_DROP)
		pr_info_ratelimited("dropped packet to %pI4\n", &iph->daddr);

	return verdict;
}

static struct nf_hook_ops ipblock_ops = {
	.hook     = ipblock_hook,
	.pf       = NFPROTO_IPV4,
	.hooknum  = NF_INET_LOCAL_OUT,
	.priority = NF_IP_PRI_FIRST,
};

static int ipblock_show(struct seq_file *m, void *v)
{
	struct blocked_ip *entry;

	mutex_lock(&list_lock);

	seq_printf(m, "Blocked IPv4 addresses: %u\n", blocked_count);
	list_for_each_entry(entry, &blocked_list, node) {
		seq_printf(m, "%pI4\tdropped: %ld\n", &entry->addr,
			   atomic_long_read(&entry->hits));
	}

	mutex_unlock(&list_lock);
	return 0;
}

static int ipblock_open(struct inode *inode, struct file *file)
{
	return single_open(file, ipblock_show, NULL);
}

static ssize_t ipblock_write(struct file *file, const char __user *ubuf,
			     size_t count, loff_t *ppos)
{
	char buf[CMD_BUF_SIZE];
	char *cmd;
	char *arg;
	__be32 addr;
	int ret;

	if (count == 0)
		return 0;

	if (count >= CMD_BUF_SIZE)
		return -EINVAL;

	if (copy_from_user(buf, ubuf, count))
		return -EFAULT;

	buf[count] = '\0';
	arg = strim(buf);
	cmd = strsep(&arg, " \t");

	if (!strcmp(cmd, CMD_CLEAR)) {
		ret = ipblock_clear();
	} else if (!strcmp(cmd, CMD_ADD) || !strcmp(cmd, CMD_DEL)) {
		if (!arg)
			return -EINVAL;

		arg = skip_spaces(arg);
		if (!in4_pton(arg, -1, (u8 *)&addr, -1, NULL)) {
			pr_warn("invalid address: %s\n", arg);
			return -EINVAL;
		}

		ret = !strcmp(cmd, CMD_ADD) ? ipblock_add(addr) :
					      ipblock_del(addr);
	} else {
		pr_warn("unknown command: %s\n", cmd);
		return -EINVAL;
	}

	if (ret)
		return ret;

	return count;
}

static const struct proc_ops ipblock_proc_ops = {
	.proc_open    = ipblock_open,
	.proc_read    = seq_read,
	.proc_lseek   = seq_lseek,
	.proc_release = single_release,
	.proc_write   = ipblock_write,
};

static int __init ipblock_init(void)
{
	int ret;

	proc_entry = proc_create(PROC_ENTRY_NAME, PROC_ENTRY_MODE, NULL,
				 &ipblock_proc_ops);
	if (!proc_entry) {
		pr_err("failed to create /proc/%s\n", PROC_ENTRY_NAME);
		return -ENOMEM;
	}

	ret = nf_register_net_hook(&init_net, &ipblock_ops);
	if (ret) {
		pr_err("failed to register netfilter hook: %d\n", ret);
		proc_remove(proc_entry);
		return ret;
	}

	pr_info("loaded, control file /proc/%s\n", PROC_ENTRY_NAME);
	return 0;
}

static void __exit ipblock_exit(void)
{
	struct blocked_ip *entry;
	struct blocked_ip *tmp;

	proc_remove(proc_entry);
	nf_unregister_net_hook(&init_net, &ipblock_ops);
	synchronize_rcu();

	list_for_each_entry_safe(entry, tmp, &blocked_list, node) {
		list_del(&entry->node);
		kfree(entry);
	}

	pr_info("unloaded\n");
}

module_init(ipblock_init);
module_exit(ipblock_exit);

MODULE_LICENSE("GPL");
MODULE_AUTHOR("Kristina Vasileva <kristino4kawww@mail.ru>");
MODULE_DESCRIPTION("Netfilter module dropping outgoing packets to blacklisted IPv4 addresses");
MODULE_VERSION("1.0");
