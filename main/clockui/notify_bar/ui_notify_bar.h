#pragma once

#include <stdint.h>

void ui_notify_bar_init(const uint8_t *ttf_data,size_t ttf_size);

void ui_notify_bar_open(void);
void ui_notify_bar_close(void);

void ui_notify_bar_refresh(void);
bool ui_notify_bar_is_open(void);
void ui_notify_bar_deinit(void);