#include <linux/init.h>
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/netlink.h>
#include <linux/skbuff.h>
#include <linux/string.h>
#include <linux/atomic.h>
#include <net/net_namespace.h>
#include <net/sock.h>

#include "netlink_proto.h"

#define REPLY_BUF_SIZE (NETLINK_DEMO_MAX_PAYLOAD + 64)

static struct sock *nl_sk;
static atomic_t msg_counter = ATOMIC_INIT(0);

static void send_reply(u32 portid, u32 seq, const char *reply)
{
	struct sk_buff *skb_out;
	struct nlmsghdr *nlh_out;
	size_t len = strlen(reply) + 1;
	int ret;

	skb_out = nlmsg_new(len, GFP_KERNEL);
	if (!skb_out) {
		pr_err("netlink_demo: failed to allocate reply skb\n");
		return;
	}

	nlh_out = nlmsg_put(skb_out, 0, seq, NLMSG_DONE, len, 0);
	if (!nlh_out) {
		pr_err("netlink_demo: failed to build reply header\n");
		kfree_skb(skb_out);
		return;
	}

	NETLINK_CB(skb_out).dst_group = 0;
	memcpy(nlmsg_data(nlh_out), reply, len);

	ret = nlmsg_unicast(nl_sk, skb_out, portid);
	if (ret < 0)
		pr_warn("netlink_demo: failed to send reply: %d\n", ret);
}

static void nl_recv_msg(struct sk_buff *skb)
{
	struct nlmsghdr *nlh = nlmsg_hdr(skb);
	char reply[REPLY_BUF_SIZE];
	u32 portid;
	int payload_len;
	int text_len;
	int number;
	const char *data;

	if (!nlmsg_ok(nlh, skb->len)) {
		pr_warn("netlink_demo: malformed message ignored\n");
		return;
	}

	portid = NETLINK_CB(skb).portid;
	payload_len = nlmsg_len(nlh);
	data = nlmsg_data(nlh);
	number = atomic_inc_return(&msg_counter);

	if (payload_len >= NETLINK_DEMO_MAX_PAYLOAD) {
		pr_warn("netlink_demo: message from %u too long (%d bytes, max %d)\n",
			portid, payload_len, NETLINK_DEMO_MAX_PAYLOAD - 1);
		scnprintf(reply, sizeof(reply),
			  "error: message too long (max %d bytes)",
			  NETLINK_DEMO_MAX_PAYLOAD - 1);
		send_reply(portid, nlh->nlmsg_seq, reply);
		return;
	}

	text_len = strnlen(data, payload_len);
	if (text_len == 0) {
		pr_warn("netlink_demo: empty message from %u\n", portid);
		scnprintf(reply, sizeof(reply), "error: empty message");
		send_reply(portid, nlh->nlmsg_seq, reply);
		return;
	}

	pr_info("netlink_demo: message #%d from %u: %.*s\n", number, portid,
		text_len, data);

	scnprintf(reply, sizeof(reply),
		  "Kernel received: %.*s (message #%d, %d bytes)",
		  text_len, data, number, text_len);
	send_reply(portid, nlh->nlmsg_seq, reply);
}

static int __init netlink_demo_init(void)
{
	struct netlink_kernel_cfg cfg = {
		.input = nl_recv_msg,
	};

	nl_sk = netlink_kernel_create(&init_net, NETLINK_DEMO, &cfg);
	if (!nl_sk) {
		pr_err("netlink_demo: failed to create netlink socket\n");
		return -ENOMEM;
	}

	pr_info("netlink_demo: loaded, protocol %d\n", NETLINK_DEMO);
	return 0;
}

static void __exit netlink_demo_exit(void)
{
	netlink_kernel_release(nl_sk);
	pr_info("netlink_demo: unloaded\n");
}

module_init(netlink_demo_init);
module_exit(netlink_demo_exit);

MODULE_LICENSE("GPL");
MODULE_AUTHOR("Kristina Vasileva <kristino4kawww@mail.ru>");
MODULE_DESCRIPTION("Netlink exchange between kernel and userspace");
MODULE_VERSION("1.0");
