#ifndef HEARTBEAT_H
#define HEARTBEAT_H

#include <stdbool.h>
#include <stdint.h>
#include "protocol.h"

#define HEARTBEAT_TASK_TICK_MS    50
#define HEARTBEAT_TASK_STACK_SIZE 2560
#define HEARTBEAT_DEFAULT_TIMEOUT_MS 3000
#define HEARTBEAT_MIN_TIMEOUT_MS     100
#define HEARTBEAT_SET_PAYLOAD_SIZE   2
#define HEARTBEAT_TASK_PRIORITY      5
#define HEARTBEAT_TASK_CORE          0

void heartbeat_start(void);
void heartbeat_init(void);
void heartbeat_stop(void);
void heartbeat_feed(void);
bool heartbeat_get_command(int socket, uint8_t seq_id, const request_t *request);
bool heartbeat_set_command(int socket, uint8_t seq_id, const request_t *request);

#endif
