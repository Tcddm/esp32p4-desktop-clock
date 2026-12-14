#pragma once

#include <stdbool.h>
#include "esp_err.h"

esp_err_t net_time_init(void);
bool net_time_synced(void);
