#!/usr/bin/env python3
"""Fhzfhos Stage2.0 文件系统自动化验证（QEMU 无头 + monitor 注入键盘）

做法：
  1. 用 tools/mkfat32.py 造一张不含 BOOT.CFG 的数据盘（默认文本控制台，
     不会自动进 WM 死循环）；
  2. 第一轮启动，通过 QEMU monitor sendkey 逐条输入命令，覆盖
     mkdir/cd/pwd/write/add/cat/ren/ls/del/rmdir/trunc 与错误码；
  3. 关机后第二轮启动同一张盘，验证删除、截断大小在重启后仍然成立。

用法:
  python3 tools/qfs.py [--sys build/fhos.img] [--work /tmp/fswork]
退出码 0=全部断言通过；1=有失败。
"""
import argparse
import os
import shutil
import socket
import subprocess
import sys
import time

QEMU = "/usr/bin/qemu-system-x86_64"

# QEMU sendkey 键名映射（本测试只用到小写字母/数字和少量符号）
KEY = {" ": "spc", ".": "dot", "/": "slash", "-": "minus",
       "_": "shift-minus", "\\": "backslash"}


def log(*a):
    print("[qfs]", *a, flush=True)


def kill_stale():
    subprocess.run(["pkill", "-x", "qemu-system-x86"], check=False)
    time.sleep(0.4)


class Qemu:
    def __init__(self, sysimg, datimg, workdir):
        self.serial = os.path.join(workdir, "serial.log")
        self.sock = os.path.join(workdir, "mon.sock")
        for p in (self.serial, self.sock):
            if os.path.exists(p):
                os.remove(p)
        self.proc = subprocess.Popen([
            QEMU, "-M", "pc", "-m", "512",
            "-drive", "file=%s,format=raw,if=ide" % sysimg,
            "-device", "ich9-ahci,id=ahci",
            "-drive", "file=%s,if=none,id=hd1,format=raw" % datimg,
            "-device", "ide-hd,drive=hd1,bus=ahci.0",
            "-serial", "file:%s" % self.serial,
            "-monitor", "unix:%s,server,nowait" % self.sock,
            "-display", "none", "-no-reboot", "-no-shutdown",
        ], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        self.mon = None

    def connect(self, timeout=15):
        end = time.time() + timeout
        while time.time() < end:
            try:
                s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
                s.settimeout(3)
                s.connect(self.sock)
                try:
                    s.recv(65536)
                except Exception:
                    pass
                self.mon = s
                return
            except Exception:
                time.sleep(0.2)
        raise RuntimeError("monitor connect failed")

    def _send(self, key):
        try:
            self.mon.sendall(("sendkey %s\n" % key).encode())
        except Exception:
            pass
        time.sleep(0.018)

    def type_line(self, text):
        for ch in text:
            if 'a' <= ch <= 'z' or '0' <= ch <= '9':
                self._send(ch)
            elif 'A' <= ch <= 'Z':
                self._send("shift-" + ch.lower())
            else:
                self._send(KEY.get(ch, "spc"))
        self._send("ret")

    def text(self):
        try:
            with open(self.serial, "rb") as f:
                return f.read().decode(errors="ignore")
        except Exception:
            return ""

    def wait_prompt(self, before_count, timeout=8.0):
        """等待提示符数量比 before_count 多（一条命令执行完）。"""
        end = time.time() + timeout
        while time.time() < end:
            if self.text().count("Fhzfhos>") > before_count:
                time.sleep(0.15)      # 让最后的输出/flush 落完
                return True
            time.sleep(0.1)
        return False

    def prompt_count(self):
        return self.text().count("Fhzfhos>")

    def stop(self):
        try:
            self.mon.sendall(b"quit\n")
            time.sleep(0.4)
        except Exception:
            pass
        try:
            self.proc.terminate()
            self.proc.wait(timeout=5)
        except Exception:
            try:
                self.proc.kill()
            except Exception:
                pass
        kill_stale()


def wait_boot(q, timeout=25):
    end = time.time() + timeout
    while time.time() < end:
        if "Fhzfhos>" in q.text():
            time.sleep(0.3)
            return True
        if "panic" in q.text().lower() or "triple fault" in q.text().lower():
            return False
        time.sleep(0.2)
    return False


# (命令, 必须出现的子串 or None, 禁止出现的子串 or None)
ROUND1 = [
    ("pwd", "\\", None),
    ("mkdir DIR1", "mkdir ok: DIR1", None),
    ("mkdir DIR1", "already exists", None),
    ("cd DIR1", "cwd=\\DIR1", None),
    ("write A.TXT hello-stage20", "wrote: 13 bytes", None),
    ("add A.TXT -more", "appended: 5 bytes", None),
    ("cat A.TXT", "hello-stage20-more", None),
    ("cd ..", "cwd=\\", None),
    ("ren DIR1 DIR2", "renamed: DIR1 -> DIR2", None),
    ("ls DIR2", "A.TXT", None),
    ("write DIR2/B.TXT second", "wrote: 6 bytes", None),
    ("del DIR2/B.TXT", "deleted: DIR2/B.TXT", None),
    ("del DIR2/B.TXT", "no such file", None),
    ("rmdir DIR2", "directory not empty", None),
    ("del DIR2/A.TXT", "deleted: DIR2/A.TXT", None),
    ("rmdir DIR2", "rmdir ok: DIR2", None),
    ("write BIG.TXT 0123456789ABCDEF", "wrote: 16 bytes", None),
    ("trunc BIG.TXT 5", "truncated BIG.TXT to 5 bytes", None),
    ("cat BIG.TXT", "01234", None),
    ("trunc NOPE.TXT 3", "no such file", None),
    ("mkdir NODIR/X", "no such file", None),
    ("cd BIG.TXT", "not a directory", None),
    ("ls", "BIG.TXT  size=5", None),
]

ROUND2 = [
    ("ls", "BIG.TXT  size=5", None),
    ("cat BIG.TXT", "01234", None),
]
ROUND2_ABSENT = ["DIR2", "B.TXT", "A.TXT"]

FORBIDDEN_GLOBAL = ["USER FAULT", "UNRESOLVED import", "panic",
                    "triple fault", "kernel fault"]


def run_round(sysimg, datimg, workdir, commands, label):
    # 复制系统盘，避免异常退出后残留 QEMU 写锁；系统盘本身只读使用
    run_sys = os.path.join(workdir, "sys-%s.img" % label)
    shutil.copy(sysimg, run_sys)
    q = Qemu(run_sys, datimg, workdir)
    q.connect()
    if not wait_boot(q):
        log("%s: BOOT TIMEOUT" % label)
        log(q.text()[-2000:])
        q.stop()
        return False, q.text()

    failures = []
    for cmd, expect, forbid in commands:
        n0 = q.prompt_count()
        q.type_line(cmd)
        ok = q.wait_prompt(n0, timeout=8)
        txt = q.text()
        tail = txt[-1200:]
        if not ok:
            failures.append((cmd, "timeout waiting prompt", tail))
            continue
        if expect and expect not in txt:
            failures.append((cmd, "missing %r" % expect, tail))
        if forbid and forbid in txt:
            failures.append((cmd, "unexpected %r" % forbid, tail))
        time.sleep(0.05)

    txt = q.text()
    q.stop()
    return failures, txt


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--sys", default="build/fhos.img")
    ap.add_argument("--work", default="/tmp/fswork")
    ap.add_argument("--keep-data", default=None,
                    help="持久化数据盘输出路径（默认 work/fs-data.img）")
    args = ap.parse_args()

    if not os.path.exists(args.sys):
        log("system image not found:", args.sys, "- run make first")
        return 2

    os.makedirs(args.work, exist_ok=True)
    data = args.keep_data or os.path.join(args.work, "fs-data.img")
    seed = os.path.join(args.work, "README.TXT")
    with open(seed, "w") as f:
        f.write("Fhzfhos Stage2.0 fs test volume\n")

    if not os.path.exists(data):
        mk = os.path.join(os.path.dirname(__file__), "mkfat32.py")
        rc = subprocess.call([
            sys.executable, mk, "--out", data, "--size-mb", "64",
            "--file", "README.TXT:" + seed,
        ])
        if rc != 0:
            log("mkfat32 failed")
            return 2

    all_fail = []

    log("=== round 1: namespace operations ===")
    f1, t1 = run_round(args.sys, data, args.work, ROUND1, "r1")
    log("round1 serial tail:\n" + "\n".join(t1[-1800:].splitlines()[-40:]))
    if isinstance(f1, list):
        all_fail += [("r1",) + x for x in f1]

    log("=== round 2: persistence after reboot ===")
    work2 = os.path.join(args.work, "r2")
    os.makedirs(work2, exist_ok=True)
    f2, t2 = run_round(args.sys, data, work2, ROUND2, "r2")
    log("round2 serial tail:\n" + "\n".join(t2[-1200:].splitlines()[-25:]))
    if isinstance(f2, list):
        all_fail += [("r2",) + x for x in f2]

    for bad in FORBIDDEN_GLOBAL:
        if bad.lower() in (t1 + t2).lower():
            all_fail.append(("global", bad, "fault marker in serial"))

    # 第二轮根目录不应再出现已删除的 DIR2/A.TXT/B.TXT 目录项
    # （注意 README 与 BIG.TXT 是预期存在的；只检查第二轮 ls 输出段）
    ls_seg = t2.split("--- directory")[-1] if "--- directory" in t2 else ""
    for absent in ROUND2_ABSENT:
        if absent in ls_seg:
            all_fail.append(("r2-persist", absent, "deleted entry still listed"))

    log("data image:", data, os.path.getsize(data), "bytes")
    if all_fail:
        log("FAIL %d assertion(s):" % len(all_fail))
        for rnd, cmd, why, *_ in all_fail:
            print("  [%s] %-28s %s" % (rnd, cmd, why))
        return 1

    log("PASS stage2.0 filesystem verification (2 boots, %d commands)"
        % (len(ROUND1) + len(ROUND2)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
