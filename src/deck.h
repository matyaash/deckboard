/* Steam Deck built-in controller, read through hidraw. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Bit positions in the 64-bit button field (see drivers/hid/hid-steam.c). */
#define B(n) (1ull << (n))
enum {
	BI_R2 = 0, BI_L2, BI_R1, BI_L1, BI_Y, BI_B, BI_X, BI_A,
	BI_UP, BI_RIGHT, BI_LEFT, BI_DOWN, BI_VIEW, BI_STEAM, BI_MENU, BI_L5,
	BI_R5, BI_LPAD_CLICK, BI_RPAD_CLICK, BI_LPAD_TOUCH, BI_RPAD_TOUCH,
	BI_L3 = 22, BI_R3 = 26, BI_L4 = 41, BI_R4 = 42, BI_QAM = 50,
};

struct deck_state {
	uint64_t buttons;
	double lx, ly, rx, ry; /* trackpads, -1..1, y up; of a gamepad, rx and ry are the right stick */
	double sx, sy;         /* left stick, -1..1, y up */
	int lp, rp;            /* how hard the trackpads are pressed */
};

int deck_open(void);
/* The mouse that the trackpads are while nobody has switched that off. */
int deck_open_mouse(void);
/* Does another program, a game say, use the controller? who: its name, also for harmless ones. */
bool deck_in_use(int fd, char *who, size_t n);                 /* fd, or -1 */
int deck_read(int fd, struct deck_state *st); /* 1 = state, 0 = nothing more, -1 = gone */
void deck_grab(int fd);              /* stop the built-in mouse/keyboard emulation; repeat ~1/s */
void deck_release(int fd);           /* give the built-in emulation back */
void deck_haptic(int fd, bool right, int duration_us);
