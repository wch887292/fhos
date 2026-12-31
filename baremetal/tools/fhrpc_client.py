#!/usr/bin/env python3
"""
Fhzfhos - FhRPC 串口客户端（fhcode 控制平面侧）

用途：通过串口（COM1 / USB 转串口）与 Fhzfhos 内核通信。
- 实体机：USB 转 RS232(TTL) 模块接主板 COM 针脚
- 虚拟机：QEMU `-serial pipe:/tmp/fhos` 或 `-serial stdio`

帧格式与内核 kernel/fhrpc.c 完全一致：
    [0xAA][CMD][LEN_LO][LEN_HI][PAYLOAD][SUM][0xBB]
    SUM = (CMD + LEN_LO + LEN_HI + PAYLOAD 各字节) & 0xFF

用法：
    python3 fhrpc_client.py --port COM3 ping
    python3 fhrpc_client.py --port /dev/ttyUSB0 info
    python3 fhrpc_client.py --port /dev/ttyUSB0 print "hello from fhcode"
    python3 fhrpc_client.py --port /dev/ttyUSB0 memdump 0x10000 64
    python3 fhrpc_client.py --port /dev/ttyUSB0 reboot
    python3 fhrpc_client.py --port COM3 monitor      # 持续监听日志
"""
import argparse
import sys
import time

FRAME_START = 0xAA
FRAME_END = 0xBB

CMD_PING = 0x01
CMD_LOG = 0x02
CMD_CMD = 0x03
CMD_MEM_DUMP = 0x04
CMD_ACK = 0x05

SUB_PRINT = 0x01
SUB_REBOOT = 0x02
SUB_MEMDUMP = 0x03
SUB_INFO = 0x04
SUB_ECHO = 0x05

CMD_NAMES = {
    CMD_PING: "PING",
    CMD_LOG: "LOG",
    CMD_CMD: "CMD",
    CMD_MEM_DUMP: "MEM_DUMP",
    CMD_ACK: "ACK",
}


# ---------------------------------------------------------------- 帧编解码
def build_frame(cmd: int, payload: bytes = b"") -> bytes:
    if len(payload) > 256:
        raise ValueError("payload 超过 256 字节")
    n = len(payload)
    body = bytes([cmd, n & 0xFF, (n >> 8) & 0xFF]) + payload
    checksum = sum(body) & 0xFF
    return bytes([FRAME_START]) + body + bytes([checksum, FRAME_END])


class FrameParser:
    """逐字节状态机，与内核 feed_byte() 逻辑一一对应"""

    S_START, S_CMD, S_LEN_LO, S_LEN_HI, S_PAYLOAD, S_SUM, S_END = range(7)

    def __init__(self):
        self.state = self.S_START
        self.cmd = 0
        self.need = 0
        self.pos = 0
        self.buf = bytearray()
        self.sum = 0
        self.bad = 0

    def feed(self, b: int):
        """喂一个字节，凑成完整帧时返回 (cmd, payload)，否则 None"""
        if self.state == self.S_START:
            if b == FRAME_START:
                self.state = self.S_CMD
            return None

        if self.state == self.S_CMD:
            self.cmd = b
            self.sum = b
            self.state = self.S_LEN_LO
            return None

        if self.state == self.S_LEN_LO:
            self.need = b
            self.sum += b
            self.state = self.S_LEN_HI
            return None

        if self.state == self.S_LEN_HI:
            self.need |= b << 8
            self.sum += b
            self.pos = 0
            self.buf = bytearray()
            if self.need > 256:
                self.bad += 1
                self.state = self.S_START
                return None
            self.state = self.S_SUM if self.need == 0 else self.S_PAYLOAD
            return None

        if self.state == self.S_PAYLOAD:
            self.buf.append(b)
            self.sum = (self.sum + b) & 0xFF
            self.pos += 1
            if self.pos >= self.need:
                self.state = self.S_SUM
            return None

        if self.state == self.S_SUM:
            if b == (self.sum & 0xFF):
                self.state = self.S_END
            else:
                self.bad += 1
                self.state = self.S_START
            return None

        if self.state == self.S_END:
            self.state = self.S_START
            if b == FRAME_END:
                return self.cmd, bytes(self.buf)
            self.bad += 1
            return None

        self.state = self.S_START
        return None


# ---------------------------------------------------------------- 传输层
class SerialPort:
    def __init__(self, port: str, baud: int = 115200):
        self.port = port
        self.baud = baud
        self.fh = None
        self.kind = None

        if port.startswith("/dev/") or port.startswith("COM") is False:
            self._open_posix()
        else:
            self._open_windows()

    def _open_windows(self):
        try:
            import serial  # pyserial
        except ImportError:
            raise SystemExit("Windows 下需要 pyserial：pip install pyserial")
        self.fh = serial.Serial(self.port, self.baud, timeout=0.2)
        self.kind = "pyserial"

    def _open_posix(self):
        import os
        import termios
        try:
            fd = os.open(self.port, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
        except FileNotFoundError:
            raise SystemExit(f"串口不存在: {self.port}")
        except PermissionError:
            raise SystemExit(f"没有串口权限: {self.port}（试试 sudo 或加入 dialout 组）")

        attrs = termios.tcgetattr(fd)
        attrs[0] = 0
        attrs[1] = 0
        attrs[2] = termios.CS8 | termios.CREAD | termios.CLOCAL
        attrs[3] = 0
        baud_const = getattr(termios, f"B{self.baud}", termios.B115200)
        attrs[4] = baud_const
        attrs[5] = baud_const
        attrs[6][termios.VMIN] = 0
        attrs[6][termios.VTIME] = 1
        termios.tcsetattr(fd, termios.TCSANOW, attrs)

        self.fh = fd
        self.kind = "posix"

    def write(self, data: bytes):
        if self.kind == "pyserial":
            self.fh.write(data)
            self.fh.flush()
        else:
            import os
            os.write(self.fh, data)

    def read(self, n: int = 1) -> bytes:
        if self.kind == "pyserial":
            return self.fh.read(n)
        import os
        try:
            return os.read(self.fh, n)
        except BlockingIOError:
            return b""

    def close(self):
        if self.kind == "pyserial":
            self.fh.close()
        else:
            import os
            os.close(self.fh)


# ---------------------------------------------------------------- 命令封装
class FhRpc:
    def __init__(self, sp: SerialPort):
        self.sp = sp
        self.parser = FrameParser()
        self.logs = []

    def send(self, cmd: int, payload: bytes = b""):
        self.sp.write(build_frame(cmd, payload))

    def wait_frame(self, timeout=2.0, want=None):
        deadline = time.time() + timeout
        while time.time() < deadline:
            chunk = self.sp.read(64)
            if chunk:
                for b in chunk:
                    f = self.parser.feed(b)
                    if not f:
                        continue
                    cmd, payload = f
                    if cmd == CMD_LOG:
                        self.logs.append(payload.decode("utf-8", "replace"))
                        print(f"[LOG] {payload.decode('utf-8', 'replace')}")
                        continue
                    if want is None or cmd == want:
                        return cmd, payload
            time.sleep(0.005)
        return None

    # -- 具体指令
    def ping(self):
        self.send(CMD_PING)
        r = self.wait_frame(2.0, CMD_PING)
        return r is not None and r[1] == b"PONG"

    def info(self):
        self.send(CMD_CMD, bytes([SUB_INFO]))
        r = self.wait_frame(3.0)
        if r and r[0] == CMD_CMD:
            return r[1].decode("utf-8", "replace")
        return None

    def print_text(self, text: str):
        self.send(CMD_CMD, bytes([SUB_PRINT]) + text.encode())
        r = self.wait_frame(2.0, CMD_ACK)
        return r is not None

    def memdump(self, addr: int, length: int):
        # 地址 8 字节小端（u64），长度 2 字节小端
        addr_bytes = bytes((addr >> (8 * i)) & 0xFF for i in range(8))
        p = bytes([SUB_MEMDUMP]) + addr_bytes + \
            bytes([length & 0xFF, (length >> 8) & 0xFF])
        self.send(CMD_CMD, p)
        out = bytearray()
        deadline = time.time() + 5.0
        while time.time() < deadline and len(out) < length:
            r = self.wait_frame(1.0)
            if not r:
                continue
            cmd, payload = r
            if cmd == CMD_MEM_DUMP and len(payload) > 8:
                out.extend(payload[8:])
        return bytes(out[:length])

    def reboot(self):
        self.send(CMD_CMD, bytes([SUB_REBOOT]))
        r = self.wait_frame(2.0, CMD_ACK)
        return r is not None

    def monitor(self, seconds=10):
        end = time.time() + seconds
        while time.time() < end:
            self.wait_frame(0.3)


def hexdump(data: bytes, base: int = 0):
    for i in range(0, len(data), 16):
        chunk = data[i:i + 16]
        hexs = " ".join(f"{b:02x}" for b in chunk)
        asci = "".join(chr(b) if 32 <= b < 127 else "." for b in chunk)
        print(f"{base + i:08x}  {hexs:<47}  |{asci}|")


def main():
    ap = argparse.ArgumentParser(description="Fhzfhos FhRPC 串口客户端")
    ap.add_argument("--port", required=True, help="串口设备，如 COM3 / /dev/ttyUSB0")
    ap.add_argument("--baud", type=int, default=115200)
    ap.add_argument("action", choices=["ping", "info", "print", "memdump", "reboot", "monitor", "dump"])
    ap.add_argument("args", nargs="*")
    ap.add_argument("--seconds", type=float, default=10)
    opts = ap.parse_args()

    sp = SerialPort(opts.port, opts.baud)
    cli = FhRpc(sp)

    try:
        if opts.action == "ping":
            print("PING -> " + ("PONG  通道正常" if cli.ping() else "无应答（检查接线/波特率/内核是否启动）"))

        elif opts.action == "info":
            txt = cli.info()
            print(txt if txt else "无应答")

        elif opts.action == "print":
            if not opts.args:
                raise SystemExit("用法: print \"文本\"")
            ok = cli.print_text(" ".join(opts.args))
            print("已下发" if ok else "无应答")

        elif opts.action == "memdump":
            if len(opts.args) < 1:
                raise SystemExit("用法: memdump <地址(0x..|十进制)> [长度]")
            addr = int(opts.args[0], 0)
            length = int(opts.args[1], 0) if len(opts.args) > 1 else 64
            data = cli.memdump(addr, length)
            hexdump(data, addr)
            if len(data) < length:
                print(f"警告：仅收到 {len(data)}/{length} 字节")

        elif opts.action == "reboot":
            print("重启指令已下发" if cli.reboot() else "无应答")

        elif opts.action == "monitor":
            print(f"监听日志 {opts.seconds}s ...")
            cli.monitor(opts.seconds)

        elif opts.action == "dump":
            cli.monitor(opts.seconds)

    finally:
        sp.close()


if __name__ == "__main__":
    main()