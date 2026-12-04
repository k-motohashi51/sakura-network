#!/usr/bin/env python3
"""Log in once or manage the credentials kept on the GR-SAKURA."""
import argparse
import binascii
import fcntl
import getpass
import os
import re
import select
import sys
import termios
import time
import tty
import warnings

from provision_rng import board_port, send


def lines(fd, timeout=150):
    buffer = bytearray()
    while True:
        ready, _, _ = select.select([fd], [], [], timeout)
        if not ready:
            raise TimeoutError("基板からの応答がタイムアウトしました。CHECK で接続状態を確認してください。")
        chunk = os.read(fd, 1024)
        if not chunk:
            raise SystemExit("USB接続が切れました。")
        buffer.extend(chunk)
        while b"\n" in buffer:
            line, _, tail = buffer.partition(b"\n")
            buffer = tail
            yield line.rstrip(b"\r").decode("ascii", "replace")
        if len(buffer) > 1024:
            raise SystemExit("USB応答の形式が異なります。")


def send_packet(fd, packet):
    # The board has a 256-byte CDC RX ring.
    for index in range(0, len(packet), 48):
        send(fd, memoryview(packet)[index:index + 48])
        time.sleep(0.02)


def send_credentials(fd, command="LOGIN DATA"):
    if not sys.stdin.isatty():
        raise SystemExit("Macのターミナルで直接実行してください。")
    with warnings.catch_warnings():
        warnings.simplefilter("error", getpass.GetPassWarning)
        login_id = input("LoginID: ").encode("utf-8")
        password = getpass.getpass("パスワード（非表示）: ").encode("utf-8")
    if not 1 <= len(login_id) <= 64 or not 1 <= len(password) <= 256:
        raise SystemExit("LoginIDは1～64バイト、パスワードは1～256バイトで入力してください。")
    payload = bytearray(binascii.hexlify(login_id))
    payload.extend(b" " + binascii.hexlify(password) + b"!")
    packet = bytearray(f"{command} {len(payload):04d}:".encode("ascii"))
    packet.extend(payload)
    packet.append(13)
    try:
        send_packet(fd, packet)
    finally:
        packet[:] = bytes(len(packet))
        payload[:] = bytes(len(payload))


def login(fd):
    send(fd, b"\rLOGIN\r")
    requested = accepted = online = False
    for line in lines(fd):
        # Do not log arbitrary serial data, in particular a reflected credential frame.
        if line.startswith(("LOGIN DATA", "RNG INIT")):
            continue
        if line.startswith(("LOGIN ", "ACCESS ", "HTTP STATUS ", "TLS FAIL ", "TCP TIMEOUT ")):
            print(line, flush=True)
        if line == "LOGIN READY credentials":
            if requested:
                raise SystemExit("認証情報の再要求を受けたため終了します。")
            requested = True
            try:
                send_credentials(fd)
            except BaseException:
                send(fd, b"\x00\rLOGIN CANCEL\r")
                raise
        elif line == "LOGIN SKIP already-online":
            return 0
        elif line in ("LOGIN BUSY", "LOGIN CANCELLED") or line.startswith("LOGIN FAIL "):
            return 1
        elif line == "LOGIN OK":
            accepted = True
        elif line.startswith("ACCESS "):
            online = line == "ACCESS ONLINE https-204"
        elif line == "LOGIN DONE":
            return 0 if accepted and online else 1


def credential_reply(fd):
    states = {"empty", "stored", "legacy", "incomplete", "occupied", "error", "FAIL busy",
              "FAIL input", "FAIL not-empty", "FAIL storage", "FAIL no-site"}
    for line in lines(fd, timeout=15):
        if line.startswith("CRED ") and line[5:] in states:
            return line[5:]


def sync_board(fd):
    # The first CDC command after a power cycle can be lost. Retry only the handshake.
    for _ in range(3):
        send(fd, b"\rPING\r")
        try:
            for line in lines(fd, timeout=3):
                if line == "PONG":
                    return
        except TimeoutError:
            continue
    raise SystemExit("基板からPINGの応答がありません。USB接続を確認してください。")


def manage(fd, action):
    send(fd, b"\rCRED?\r")
    state = credential_reply(fd)
    if action == "store" and state == "empty":
        send_credentials(fd, "CRED SAVE")
        state = credential_reply(fd)
    elif action == "store" and state == "stored":
        print("登録済みです。入れ替えるには clear の後に store を実行してください。")
        return 1
    elif action == "clear" and state in ("stored", "legacy", "incomplete"):
        send(fd, b"CRED CLEAR\r")
        state = credential_reply(fd)
    print("CRED", state)
    if action == "status":
        return 0 if state in ("empty", "stored") else 1
    return 0 if state == ("stored" if action == "store" else "empty") else 1


def hostname(value):
    if not 1 <= len(value) <= 253 or not all(
        re.fullmatch(r"[a-zA-Z0-9](?:[a-zA-Z0-9-]{0,61}[a-zA-Z0-9])?", label)
        for label in value.split(".")
    ):
        raise ValueError("スキーム・ポート・パスを含まないASCIIのホスト名を入力してください。")
    return value.lower()


def site_reply(fd):
    states = {"empty", "incomplete", "occupied", "error", "saved",
              "FAIL busy", "FAIL input", "FAIL storage", "FAIL not-empty", "FAIL credentials"}
    for line in lines(fd, timeout=15):
        if line.startswith("SITE ready "):
            return "ready " + hostname(line[len("SITE ready "):])
        if line.startswith("SITE ") and line[5:] in states:
            return line[5:]


def site_status(fd):
    send(fd, b"SITE?\r")
    return site_reply(fd)


def configure(fd):
    state = site_status(fd)
    if state != "empty":
        print("SITE", state)
        print("入れ替えるには clear で認証情報を削除し、forget で接続先を削除してください。")
        return 1
    send(fd, b"CRED?\r")
    cred = credential_reply(fd)
    if cred != "empty":
        print("CRED", cred)
        print("登録済みの認証情報は clear で削除してから接続先を設定してください。")
        return 1
    primary = hostname(input("認証ポータルのホスト名: ").strip())
    alias = input("転送検出用の別名（省略可）: ").strip()
    servers = input("NTPホスト名（空白区切り、最大3件、省略可）: ").split()
    if len(servers) > 3:
        raise ValueError("NTPの候補は最大3件です。")
    spec = ",".join([primary, hostname(alias) if alias else "", *map(hostname, servers)]).encode("ascii")
    if len(spec) >= 512:
        raise ValueError("設定は区切りを含めて511バイト以内にしてください。")
    send_packet(fd, f"SITE SET {len(spec):04d}:".encode("ascii") + spec + b"!\r")
    state = site_reply(fd)
    if state == "saved":
        state = site_status(fd)
    print("SITE", state)
    return 0 if state == "ready " + primary else 1


def run(fd, action):
    if action == "configure":
        return configure(fd)
    if action == "forget":
        send(fd, b"SITE CLEAR\r")
        state = site_reply(fd)
        print("SITE", state)
        return 0 if state == "empty" else 1
    if action != "clear":
        state = site_status(fd)
        print("SITE", state, flush=True)
        if action in ("login", "store") and not state.startswith("ready "):
            print("先に configure で認証ポータルを登録してください。")
            return 1
    return login(fd) if action == "login" else manage(fd, action)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("action", choices=("configure", "login", "store", "status", "clear", "forget"),
                        nargs="?", default="login")
    action = parser.parse_args().action
    fd = os.open(board_port(), os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
    try:
        fcntl.ioctl(fd, termios.TIOCEXCL)
        old = termios.tcgetattr(fd)
        try:
            tty.setraw(fd)
            attrs = termios.tcgetattr(fd)
            attrs[4] = attrs[5] = termios.B115200
            termios.tcsetattr(fd, termios.TCSAFLUSH, attrs)
            sync_board(fd)
            return run(fd, action)
        finally:
            termios.tcsetattr(fd, termios.TCSANOW, old)
    finally:
        os.close(fd)


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (TimeoutError, ValueError) as error:
        sys.exit(str(error))
    except (KeyboardInterrupt, EOFError):
        sys.exit("入力を中止しました。")
