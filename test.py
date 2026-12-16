import socket
import struct
import threading
from decimal import Decimal, InvalidOperation
from queue import Empty, Queue
from time import monotonic, sleep
import test_config as config

class DeviceError(Exception):
    pass

def check_result(code):
    if code:
        raise DeviceError(config.errors.get(code, f"UNKNOWN_ERROR ({code})"))

def receive_exact(sock, size):
    data = bytearray()
    while len(data) < size:
        chunk = sock.recv(size - len(data))
        if not chunk:
            raise ConnectionError("Device closed the TCP connection")
        data.extend(chunk)
    return bytes(data)

class Client:
    def __init__(self, sock):
        self.sock = sock
        self.sequence = 0
        self.next_send = 0.0

    def send_command(self, command, params=b""):
        seq = self.sequence
        self.sequence = (seq + 1) % 256
        
        body = bytes((command,)) + params
        remaining = self.next_send - monotonic()
        if remaining > 0:
            sleep(remaining)
        self.sock.sendall(bytes((config.msg_command, seq, len(body))) + body)
        self.next_send = monotonic() + config.command_delay
        
        msg_type, reply_seq, size = receive_exact(self.sock, 3)

        if size > config.max_payload or reply_seq != seq:
            raise ConnectionError("Invalid response header")
        
        payload = receive_exact(self.sock, size)

        if msg_type == config.msg_error and size == 1 and payload[0]:
            check_result(payload[0])

        if msg_type != config.msg_data:
            raise ConnectionError(f"Unexpected response type: {msg_type}")
        
        return payload

    def ack(self, command, params=b"", ch=None):
        payload = self.send_command(command, params)
        if len(payload) == 1:
            check_result(payload[0])

        elif ch is not None and len(payload) == 2 and payload[0] == ch:
            check_result(payload[1])

        else:
            raise ConnectionError("Invalid confirmation payload")

    def set_channel(self, ch, current, freq, width):
        self.ack(config.set_channel_param, struct.pack("<BHBH", ch, current, freq, width), ch)
        print(f"CH {ch}: set {current / 100:.2f} mA, {freq} Hz, {width} us")

    def get_channel(self, ch):
        payload = self.send_command(config.get_channel_param, bytes((ch,)))
        if len(payload) != 7 or payload[0] != ch:
            raise ConnectionError("Invalid channel response")
        _, status, current, freq, width = struct.unpack("<BBHBH", payload)
        state = config.states.get(status, f"UNKNOWN ({status})")
        print(f"CH {ch}: {state}, {current / 100:.2f} mA, {freq} Hz, {width} us")

    def battery(self):
        payload = self.send_command(config.get_battery)
        if len(payload) != 1 or payload[0] > 100:
            raise ConnectionError("Invalid battery response")
        print(f"Battery: {payload[0]}%")

def channel(value):
    ch = int(value)
    if not 0 <= ch < config.channels:
        raise ValueError(f"Channel must be 0..{config.channels - 1}")
    return ch

def selected_channels(value):
    return range(config.channels) if value == "all" else (channel(value),)

def run_command(client, line):
    args = line.lower().split()
    if not args:
        return

    name, *params = args
    if name == "set" and len(params) == 4:
        channels = selected_channels(params[0])
        current = Decimal(params[1]) * 100
        freq, width = map(int, params[2:])

        if not current.is_finite() or not 0 <= current <= 8000 or current != int(current):
            raise ValueError("Current must be 0..80 mA with up to 2 decimal places")
        
        if not 1 <= freq <= 100 or not 100 <= width <= 300:
            raise ValueError("Frequency: 1..100 Hz, width: 100..300 us")
        
        for ch in channels:
            try:
                client.set_channel(ch, int(current), freq, width)
            except DeviceError as err:
                print(f"CH {ch}: {err}")

    elif name in ("start", "stop") and len(params) == 1:
        channels = selected_channels(params[0])
        command = config.start_channel if name == "start" else config.stop_channel
        for ch in channels:
            try:
                client.ack(command, bytes((ch,)), ch)
                print(f"CH {ch}: {name} OK")
            except DeviceError as err:
                print(f"CH {ch}: {err}")

    elif name == "get" and len(params) == 1:
        for ch in selected_channels(params[0]):
            try:
                client.get_channel(ch)
            except DeviceError as err:
                print(f"CH {ch}: {err}")

    elif name == "battery" and not params:
        try:
            client.battery()
        except DeviceError as err:
            print(f"Battery: {err}")

    else:
        print("Commands: set CH/all CURRENT FREQUENCY WIDTH | start CH/all | stop CH/all | get CH/all | battery | exit")

def read_commands(commands, ready):
    while True:
        try:
            line = input("fes> ")
        except EOFError:
            line = "exit"
        commands.put(line)
        if line.strip().lower() == "exit":
            return
        ready.wait()
        ready.clear()

def main():
    try:
        with socket.create_connection((config.host, config.port), timeout=config.timeout) as sock:
            client = Client(sock)
            client.ack(config.get_heartbeat)
            print(f"Connected to {config.host}:{config.port}")
            commands, ready = Queue(), threading.Event()
            threading.Thread(target=read_commands, args=(commands, ready), daemon=True).start()
            deadline = monotonic() + config.heartbeat_interval
            while True:
                if monotonic() >= deadline:
                    client.ack(config.get_heartbeat)
                    deadline = monotonic() + config.heartbeat_interval
                try:
                    line = commands.get(timeout=max(0, deadline - monotonic()))
                except Empty:
                    continue
                if line.strip().lower() == "exit":
                    client.ack(config.alarm)
                    break
                try:
                    run_command(client, line)
                except (ValueError, InvalidOperation) as err:
                    print(f"Invalid input: {err}")
                finally:
                    ready.set()
    except KeyboardInterrupt:
        print("\nDisconnected")
    except (OSError, DeviceError) as err:
        print(f"Connection closed: {err}")

if __name__ == "__main__":
    main()
