#ifndef COMMAND_HANDLER_H
#define COMMAND_HANDLER_H

#include <stdbool.h>
#include "protocol.h"

bool command_handler(int socket, const request_t *request);
#endif
