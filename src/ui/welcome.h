/*
 * frank-video — the welcome screen: a television test card with the name on it.
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once
#include <stdbool.h>

/* Until a key, a button, a click, or about ten seconds; faded out. true: the
 * settings were asked for (F12, Start). clocks: "504 / 126 / 126 MHz" (CPU,
 * PSRAM, flash); notice: a line instead of the version, or NULL */
bool welcome_run(const char *board, const char *version, const char *clocks, const char *notice);
