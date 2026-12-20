#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <unistd.h>
#include <linux/netlink.h>

#include "netlink_proto.h"

#define DEFAULT_MESSAGE  "Hello from userspace"
#define MAX_SEND_MESSAGE 1024
#define RECV_BUF_SIZE    2048
#define RECV_TIMEOUT_SEC 3

int main(int argc, char **argv)
{
	const char *message = argc > 1 ? argv[1] : DEFAULT_MESSAGE;
	size_t payload_len = strlen(message) + 1;
	char recv_buf[RECV_BUF_SIZE] __attribute__((aligned(NLMSG_ALIGNTO)));
	struct sockaddr_nl src_addr;
	struct sockaddr_nl dest_addr;
	struct nlmsghdr *nlh;
	struct nlmsghdr *reply;
	struct timeval timeout = { .tv_sec = RECV_TIMEOUT_SEC };
	struct iovec iov;
	struct msghdr msg;
	ssize_t received;
	int sock;

	if (payload_len > MAX_SEND_MESSAGE) {
		fprintf(stderr, "message is too long for the client (max %d)\n",
			MAX_SEND_MESSAGE - 1);
		return EXIT_FAILURE;
	}

	sock = socket(AF_NETLINK, SOCK_RAW, NETLINK_DEMO);
	if (sock < 0) {
		perror("socket (is the module loaded?)");
		return EXIT_FAILURE;
	}

	if (setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &timeout,
		       sizeof(timeout)) < 0) {
		perror("setsockopt");
		close(sock);
		return EXIT_FAILURE;
	}

	memset(&src_addr, 0, sizeof(src_addr));
	src_addr.nl_family = AF_NETLINK;
	src_addr.nl_pid = getpid();

	if (bind(sock, (struct sockaddr *)&src_addr, sizeof(src_addr)) < 0) {
		perror("bind");
		close(sock);
		return EXIT_FAILURE;
	}

	memset(&dest_addr, 0, sizeof(dest_addr));
	dest_addr.nl_family = AF_NETLINK;

	nlh = calloc(1, NLMSG_SPACE(payload_len));
	if (!nlh) {
		perror("calloc");
		close(sock);
		return EXIT_FAILURE;
	}

	nlh->nlmsg_len = NLMSG_LENGTH(payload_len);
	nlh->nlmsg_pid = getpid();
	nlh->nlmsg_seq = 1;
	memcpy(NLMSG_DATA(nlh), message, payload_len);

	iov.iov_base = nlh;
	iov.iov_len = nlh->nlmsg_len;

	memset(&msg, 0, sizeof(msg));
	msg.msg_name = &dest_addr;
	msg.msg_namelen = sizeof(dest_addr);
	msg.msg_iov = &iov;
	msg.msg_iovlen = 1;

	printf("Sending to kernel: %s\n", message);

	if (sendmsg(sock, &msg, 0) < 0) {
		perror("sendmsg");
		free(nlh);
		close(sock);
		return EXIT_FAILURE;
	}

	free(nlh);

	received = recv(sock, recv_buf, sizeof(recv_buf), 0);
	if (received < 0) {
		if (errno == EAGAIN || errno == EWOULDBLOCK)
			fprintf(stderr, "no reply from kernel within %d s\n",
				RECV_TIMEOUT_SEC);
		else
			perror("recv");
		close(sock);
		return EXIT_FAILURE;
	}

	reply = (struct nlmsghdr *)recv_buf;
	if (!NLMSG_OK(reply, (unsigned int)received)) {
		fprintf(stderr, "malformed reply from kernel\n");
		close(sock);
		return EXIT_FAILURE;
	}

	printf("Reply from kernel: %.*s\n", (int)NLMSG_PAYLOAD(reply, 0),
	       (char *)NLMSG_DATA(reply));

	close(sock);
	return EXIT_SUCCESS;
}
