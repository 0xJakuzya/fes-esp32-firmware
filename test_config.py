host = "192.168.20.15"
port = 8000
timeout = 1.0
heartbeat_interval = 1.0
command_delay = 0.025
channels = 8

msg_command = 0xCC
msg_data = 0xDD
msg_error = 0xEE
max_payload = 128

set_channel_param = 0x02
get_channel_param = 0x03
start_channel = 0x04
stop_channel = 0x05
alarm = 0x06
get_heartbeat = 0x07
get_battery = 0x0A

errors = {
    0x01: "INVALID_PARAM", 0x02: "INVALID_LENGTH", 0x03: "INVALID_TYPE",
    0x04: "UNKNOWN_CMD", 0x05: "BUSY", 0x06: "DEVICE_BUSY",
    0x07: "OPERATION_FAILED", 0x08: "UNSUPPORTED", 0x09: "NOT_READY",
    0x0A: "FAULT", 0x0B: "CANCELLED",
}

states = {0: "DISABLED", 1: "READY", 2: "RUNNING"}

