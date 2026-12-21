/* SPDX-License-Identifier: GPL-3.0-or-later */
/* webOS 4 Starfish video plane. Only the helper's main thread calls ACB. */
#pragma once
#include <stddef.h>

int acb_probe(void *player, char *why, size_t n);
int acb_start(const char *app, char *why, size_t n);
int acb_bind(void *player, char *why, size_t n);
void acb_place(const int area[4]);
void acb_update(int loaded, const char *video, const char *audio);
int acb_loaded(void);
void acb_playing(void);
void acb_stop(void);
