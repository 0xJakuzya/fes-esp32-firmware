#ifndef HEARTBEAT_H
#define HEARTBEAT_H

#include <stdbool.h>
#include <stdint.h>

#define HEARTBEAT_TASK_TICK_MS        10U
#define HEARTBEAT_TASK_STACK_SIZE     2560U
#define HEARTBEAT_TASK_PRIORITY       5U
#define HEARTBEAT_TASK_CORE           0U

#define HEARTBEAT_DEFAULT_TIMEOUT_MS  3000U
#define HEARTBEAT_MIN_TIMEOUT_MS      100U
#define HEARTBEAT_MAX_TIMEOUT_MS      60000U

bool heartbeat_start(void);
void heartbeat_init(void);
void heartbeat_stop(void);
bool heartbeat_is_active(void);
bool heartbeat_feed(void);
void heartbeat_set_timeout(uint16_t timeout_ms);

#endif
