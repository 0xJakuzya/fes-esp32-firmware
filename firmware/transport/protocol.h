#ifndef PROTOCOL_H
#define PROTOCOL_H

#include <stdbool.h>
#include <stdint.h>

#define PROTOCOL_MAX_PAYLOAD_SIZE 128
#define PROTOCOL_HEADER_SIZE 3

typedef struct {
    uint8_t seq_id;
    uint8_t command_id;
    uint8_t payload_length;
    uint8_t payload[PROTOCOL_MAX_PAYLOAD_SIZE - 1];
} request_t;

typedef enum {
    MSG_TYPE_COMMAND = 0xCC,
    MSG_TYPE_DATA    = 0xDD,
    MSG_TYPE_ERROR   = 0xEE,
} msg_type_t;

typedef enum {
    RESULT_OK             = 0x00,
    RESULT_INVALID_PARAM  = 0x01,
    RESULT_INVALID_LENGTH = 0x02,
    RESULT_INVALID_TYPE   = 0x03,
    RESULT_UNKNOWN_CMD    = 0x04,
    RESULT_BUSY           = 0x05,
    RESULT_DEVICE_BUSY    = 0x06,
} result_t;

typedef struct {
    uint8_t msg_type;
    uint8_t seq_id;
    uint8_t payload_length;
    uint8_t payload[PROTOCOL_MAX_PAYLOAD_SIZE];
} protocol_frame_t;

typedef enum {
    PROTOCOL_RECV_OK,
    PROTOCOL_RECV_WAIT,
    PROTOCOL_RECV_CLOSED,
    PROTOCOL_RECV_ERROR,
} protocol_recv_result_t;

protocol_recv_result_t protocol_receive_frame(int socket, protocol_frame_t *frame);
bool protocol_parse_request(const protocol_frame_t *frame, request_t *request);
bool protocol_send_response(int socket, uint8_t seq_id, const uint8_t *payload, uint8_t payload_length);
bool protocol_send_error(int socket, uint8_t seq_id, result_t result);
bool protocol_send_ack(int socket, uint8_t seq_id);
bool protocol_send_channel_ack(int socket, uint8_t seq_id, uint8_t channel);

#endif
