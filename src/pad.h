/* Ordinary gamepads (Xbox, PlayStation, ...), any number at once. */
#pragma once
#include <poll.h>
#include "deck.h"

/* Watching uses the old joystick device: KDE can move the mouse with a gamepad, but
 * stops as soon as another program opens the gamepad's event device. Taking opens
 * that one, for us alone, so nothing else reacts while the keyboard is open. Sharing
 * opens it too, but the keyboard in the background still notices its buttons. */
enum pads_mode { PADS_OFF, PADS_WATCHED, PADS_SHARED, PADS_TAKEN };
enum pad_kind { KIND_DECK, KIND_XBOX, KIND_SONY, KIND_NINTENDO };

#define MAX_PADS 4
#define PAD_FDS (MAX_PADS + 1)

extern struct deck_state pads;		/* all gamepads together, in the Deck's terms */
extern enum pad_kind pads_kind;		/* the one used last */
bool pads_update(enum pads_mode mode);	/* call often; true = pads was read anew */
int pads_count(void);
void pads_poll(struct pollfd *p);	/* fills PAD_FDS entries */
void pads_read(void (*changed)(void));	/* calls changed() for every step, so no tap is lost */
