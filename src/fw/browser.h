/*
 * frank-video — the file browser: the card's films
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once
#include <stdbool.h>
#include <stddef.h>

typedef enum { BROWSER_PLAY, BROWSER_MENU } browser_result_t;
/* Until a film is chosen (its path) or the settings are asked for. path, going
 * in: the film to stand on, "" none. note: the footer's line at first, or NULL */
browser_result_t browser_run(const char *board, const char *version, char *path, size_t n, const char *note);
/* the film after this one in its folder; false: it was the last */
bool browser_next(char *path, size_t n);
