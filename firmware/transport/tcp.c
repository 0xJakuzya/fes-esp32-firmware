#include "tcp.h"
#include "commands.h"
#include "heartbeat.h"
#include "protocol.h"
#include "stimulation.h"
#include <stdint.h>
#include <sys/time.h>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "lwip/sockets.h"

static SemaphoreHandle_t s_client_slot;

static bool tcp_set_socket_timeouts(int socket_fd);
static bool tcp_process_frame(int socket_fd, const protocol_frame_t *frame);
static void tcp_client_task(void *arg);

static void tcp_server_task(void *arg) 
{
    
    (void)arg;
    
    int server_socket_fd = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    
    if (server_socket_fd < 0) {
        vTaskDelete(NULL);
        return;
    }
    
    struct sockaddr_in address = {
        .sin_family = AF_INET, .sin_port = htons(TCP_SERVER_PORT), .sin_addr.s_addr = htonl(INADDR_ANY),
    };
    
    if (bind(server_socket_fd, (struct sockaddr *)&address, sizeof(address)) != 0 || listen(server_socket_fd, 1) != 0) {
        close(server_socket_fd);
        vTaskDelete(NULL);
        return;
    }
    
    while (true) {
        int client_socket_fd = accept(server_socket_fd, NULL, NULL);
        
        if (client_socket_fd < 0) {
            vTaskDelay(pdMS_TO_TICKS(10));
            continue;
        }
        
        if (xSemaphoreTake(s_client_slot, 0) != pdTRUE) {
            if (tcp_set_socket_timeouts(client_socket_fd)) protocol_send_error(client_socket_fd, 0, RESULT_DEVICE_BUSY);
            close(client_socket_fd);
            continue;
        }
        
        if (xTaskCreatePinnedToCore(tcp_client_task, "tcp_client", TRANSPORT_TASK_STACK_SIZE,
                (void *)(intptr_t)client_socket_fd, TRANSPORT_TASK_PRIORITY, NULL, TRANSPORT_TASK_CORE) != pdPASS) {
            close(client_socket_fd);
            xSemaphoreGive(s_client_slot);
        }
    }
}

static void tcp_client(int socket_fd) 
{
    tcp_set_socket_timeouts(socket_fd);
    heartbeat_init();

    while (true) {

        protocol_frame_t frame;
        protocol_recv_result_t receive_result = protocol_receive_frame(socket_fd, &frame);
        
        if (receive_result == PROTOCOL_RECV_WAIT) {
            vTaskDelay(pdMS_TO_TICKS(10));
            continue;
        }

        if (receive_result == PROTOCOL_RECV_CLOSED) break;
        if (receive_result != PROTOCOL_RECV_OK) break;
        if (!tcp_process_frame(socket_fd, &frame)) break;
    }
}

void tcp_server_start(void) 
{
    s_client_slot = xSemaphoreCreateBinary();
    if (s_client_slot == NULL) return;
    xSemaphoreGive(s_client_slot);
    heartbeat_start();
    if (xTaskCreatePinnedToCore(tcp_server_task, "tcp_server", TRANSPORT_TASK_STACK_SIZE, NULL, 
        TRANSPORT_TASK_PRIORITY, NULL, TRANSPORT_TASK_CORE) != pdPASS) return;
}

static bool tcp_set_socket_timeouts(int socket_fd) 
{
    struct timeval receive_timeout = {.tv_usec = TCP_CLIENT_RECV_TIMEOUT_MS * 1000};
    struct timeval send_timeout = {.tv_usec = TCP_CLIENT_SEND_TIMEOUT_MS * 1000};
    return setsockopt(socket_fd, SOL_SOCKET, SO_RCVTIMEO, &receive_timeout, sizeof(receive_timeout)) == 0 &&
           setsockopt(socket_fd, SOL_SOCKET, SO_SNDTIMEO, &send_timeout, sizeof(send_timeout)) == 0;
}

static bool tcp_process_frame(int socket_fd, const protocol_frame_t *frame) 
{
    request_t request;
    if (frame->msg_type != MSG_TYPE_COMMAND) return protocol_send_error(socket_fd, frame->seq_id, RESULT_INVALID_TYPE);
    if (!protocol_parse_request(frame, &request)) return protocol_send_error(socket_fd, frame->seq_id, RESULT_INVALID_LENGTH);
    heartbeat_feed();
    return command_handler(socket_fd, &request);
}

static void tcp_client_task(void *arg) 
{
    int socket_fd = (int)(intptr_t)arg;
    tcp_client(socket_fd);
    stimulation_stop_all();
    heartbeat_stop();
    close(socket_fd);
    xSemaphoreGive(s_client_slot);
    vTaskDelete(NULL);
}
