#pragma once

#include <stdbool.h>
#include <stdint.h>

void ui_notify_bar_init(void);

void ui_notify_bar_open(void);
void ui_notify_bar_close(void);

void ui_notify_bar_refresh(void);
bool ui_notify_bar_is_open(void);
void ui_notify_bar_deinit(void);