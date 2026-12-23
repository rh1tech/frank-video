/*
 * frank-video — the firmware's flow: welcome, files, player, settings.
 *
 * Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

void fw_ui_run(bool card) __attribute__((noreturn));
bool card_in(void);                 /* main.c */
void fw_poll(void);                 /* console, watchdog: from every loop */
uint32_t fw_pads(void);             /* every gamepad, the stick as the D-pad */
bool fw_wanted(char *path, size_t n);   /* the console's "play FILE" */
void fw_inject_init(void);          /* ui_hal_pico.c: "~C k NAME~" */
