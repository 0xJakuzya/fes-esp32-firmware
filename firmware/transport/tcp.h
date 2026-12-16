#ifndef TCP_H
#define TCP_H

#define TCP_SERVER_PORT              8000

#define TRANSPORT_TASK_STACK_SIZE    4096
#define TRANSPORT_TASK_PRIORITY      5
#define TRANSPORT_TASK_CORE          0

#define TCP_CLIENT_RECV_TIMEOUT_MS 50
#define TCP_CLIENT_SEND_TIMEOUT_MS 200

void tcp_server_start(void);

#endif
