#include <errno.h>
#include <fcntl.h>
#include <linux/kd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#define CONSOLE_DEVICE    "/dev/tty0"
#define DEFAULT_SAMPLES   20
#define SAMPLE_INTERVAL_US 100000
#define LED_SCROLL_BIT    0x01
#define LED_NUM_BIT       0x02
#define LED_CAPS_BIT      0x04

static int parse_samples(int argc, char **argv)
{
	char *end;
	long value;

	if (argc < 2)
		return DEFAULT_SAMPLES;

	errno = 0;
	value = strtol(argv[1], &end, 10);
	if (errno || *end != '\0' || value <= 0) {
		fprintf(stderr, "usage: %s [samples]\n", argv[0]);
		exit(EXIT_FAILURE);
	}

	return (int)value;
}

int main(int argc, char **argv)
{
	int samples = parse_samples(argc, argv);
	int fd;
	int i;

	fd = open(CONSOLE_DEVICE, O_RDONLY);
	if (fd < 0) {
		fprintf(stderr, "open %s: %s\n", CONSOLE_DEVICE, strerror(errno));
		if (errno == EACCES)
			fprintf(stderr, "run as root: sudo %s\n", argv[0]);
		return EXIT_FAILURE;
	}

	for (i = 0; i < samples; i++) {
		char leds = 0;

		if (ioctl(fd, KDGETLED, &leds) < 0) {
			fprintf(stderr, "ioctl KDGETLED: %s\n", strerror(errno));
			close(fd);
			return EXIT_FAILURE;
		}

		printf("raw=%d scroll=%d num=%d caps=%d\n", leds,
		       !!(leds & LED_SCROLL_BIT), !!(leds & LED_NUM_BIT),
		       !!(leds & LED_CAPS_BIT));
		fflush(stdout);
		usleep(SAMPLE_INTERVAL_US);
	}

	close(fd);
	return EXIT_SUCCESS;
}
