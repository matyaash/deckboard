#include "typer.h"
#include <fcntl.h>
#include <linux/uinput.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

int typer_open(void)
{
	const char *test = getenv("DECKBOARD_TEST_KEYS");
	if (test)
		return open(test, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0600);
	int fd = open("/dev/uinput", O_RDWR | O_NONBLOCK | O_CLOEXEC);
	if (fd < 0) {
		perror("deckboard: /dev/uinput");
		return -1;
	}
	ioctl(fd, UI_SET_EVBIT, EV_KEY);
	ioctl(fd, UI_SET_EVBIT, EV_LED);
	ioctl(fd, UI_SET_LEDBIT, LED_CAPSL);
	for (int k = KEY_ESC; k <= KEY_COMPOSE; k++)
		ioctl(fd, UI_SET_KEYBIT, k);
	struct uinput_setup s = {.id = {.bustype = BUS_VIRTUAL, .vendor = 0x1209, .product = 0xdecb}};
	strcpy(s.name, "Deckboard virtual keyboard");
	if (ioctl(fd, UI_DEV_SETUP, &s) < 0 || ioctl(fd, UI_DEV_CREATE) < 0) {
		perror("deckboard: creating the virtual keyboard");
		close(fd);
		return -1;
	}
	return fd;
}

void typer_key(int fd, int code, bool down)
{
	struct input_event e[2] = {{.type = EV_KEY, .code = code, .value = down},
				   {.type = EV_SYN, .code = SYN_REPORT}};
	if (write(fd, e, sizeof e) != sizeof e)
		perror("deckboard: typing");
}

int typer_caps(int fd)
{
	struct input_event e;
	int caps = -1;
	while (read(fd, &e, sizeof e) == sizeof e)
		if (e.type == EV_LED && e.code == LED_CAPSL)
			caps = !!e.value;
	return caps;
}
