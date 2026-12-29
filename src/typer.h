/* Virtual keyboard device (uinput). */
#pragma once
#include <stdbool.h>
int typer_open(void); /* fd, or -1 */
void typer_key(int fd, int code, bool down);
int typer_caps(int fd); /* drain LED feedback: 1 on, 0 off, -1 no news */
