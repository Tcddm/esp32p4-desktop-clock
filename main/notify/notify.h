#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define NOTIFY_FLAG_READ (1u<<0)

typedef enum{
    NOTIFY_PRIO_LOW,
    NOTIFY_PRIO_NORMAL,
    NOTIFY_PRIO_HIGH,
    NOTIFY_PRIO_CRIT
} notify_prio_t;

typedef enum{
    NOTIFY_SRC_SYS,
    NOTIFY_SRC_WIFI,
    NOTIFY_SRC_TIME,
    NOTIFY_SRC_MUSIC,
    NOTIFY_SRC_SENSOR,
    NOTIFY_SRC_APP
} notify_src_t;

typedef struct{
    uint32_t id;
    uint8_t src;
    uint8_t prio;
    uint8_t flags; //bit0 read
    uint32_t ts; //epoch，未校时填0
    uint16_t ttl_s; //0=不过期
    char key[16];
    char title[30];
    char body[96];
} notify_msg_t;

void notify_init(void);

uint32_t notify_push(const notify_msg_t *msg);
uint32_t notify_post(uint8_t src,uint8_t prio,uint16_t ttl,
                     const char *key,const char *title,const char *body);

bool notify_mark_read(uint32_t id);
bool notify_dismiss(uint32_t id);
void notify_clear(void);
void notify_tick(void);

uint32_t notify_unread(void);
size_t notify_snapshot(notify_msg_t *out,size_t max);
uint32_t notify_version(void);
