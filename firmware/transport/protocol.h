#ifndef PROTOCOL_H
#define PROTOCOL_H

#include <stdbool.h>
#include <stddef.h>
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
    RESULT_OPERATION_FAILED = 0x07,
    RESULT_UNSUPPORTED      = 0x08,
    RESULT_NOT_READY        = 0x09,
    RESULT_FAULT            = 0x0A,
    RESULT_CANCELLED        = 0x0B,
} result_t;

typedef struct {
    uint8_t msg_type;
    uint8_t seq_id;
    uint8_t payload_length;
    uint8_t payload[PROTOCOL_MAX_PAYLOAD_SIZE];
} protocol_frame_t;

typedef struct {
    uint8_t header[PROTOCOL_HEADER_SIZE];
    size_t header_received;
    size_t payload_received;
} protocol_rx_state_t;

typedef enum {
    PROTOCOL_RECV_OK,
    PROTOCOL_RECV_WAIT,
    PROTOCOL_RECV_CLOSED,
    PROTOCOL_RECV_ERROR,
} protocol_recv_result_t;

typedef enum {
    PROTOCOL_RESPONSE_DATA,
    PROTOCOL_RESPONSE_ACK,
    PROTOCOL_RESPONSE_CHANNEL_ACK,
} protocol_response_mode_t;

void protocol_rx_init(protocol_rx_state_t *state);
protocol_recv_result_t protocol_receive_frame(int socket, protocol_rx_state_t *state, protocol_frame_t *frame);
result_t protocol_parse_request(const protocol_frame_t *frame, request_t *request);
bool protocol_send_response(int socket, uint8_t seq_id, protocol_response_mode_t mode, const uint8_t *payload, uint8_t payload_length);
bool protocol_send_error(int socket, uint8_t seq_id, result_t result);

#endif
