#!/usr/bin/env python3
"""Checks the messages that `netlist-lsp` writes on its standard output while
the editor keeps writing to its standard input: each one must be a whole
frame, `Content-Length: N`, a blank line and N bytes of JSON.

The server reads its input on one thread and writes its answers on another.
A long answer (the outline of a large deck) takes a while to write, and the
editor sends more messages meanwhile; the sessions of tests/lsp_*_test.cc run
in the process, on streams of their own, and cannot see that.

    python3 tests/lsp_stdio.py
"""
import json
import os
import subprocess
import sys
import tempfile
import threading
import time

from repo import ROOT

SERVER = os.environ.get("NETLIST_LSP", os.path.join(ROOT, "build", "netlist-lsp"))
# Each request asks for the outline of the deck, an answer of a few MB
SUBCKTS = 20000
REQUESTS = 20


def deck():
    lines = ["* many subckts"]
    for n in range(SUBCKTS):
        lines += [f".subckt cell{n} a b w=1u", f"r{n} a b 1k", f".ends cell{n}"]
    return "\n".join(lines + [".end"]) + "\n"


def main():
    folder = tempfile.TemporaryDirectory()
    path = os.path.join(folder.name, "deck.sp")
    text = deck()
    with open(path, "w") as file:
        file.write(text)
    uri = "file://" + path
    server = subprocess.Popen([SERVER], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                              stderr=subprocess.DEVNULL)
    lock = threading.Lock()

    def send(message):
        data = json.dumps(message).encode()
        with lock:
            server.stdin.write(b"Content-Length: %d\r\n\r\n" % len(data) + data)
            server.stdin.flush()

    send({"jsonrpc": "2.0", "id": 0, "method": "initialize", "params": {"capabilities": {}}})
    send({"jsonrpc": "2.0", "method": "textDocument/didOpen", "params": {"textDocument": {
        "uri": uri, "languageId": "spice", "version": 1, "text": text}}})
    for n in range(1, REQUESTS + 1):
        send({"jsonrpc": "2.0", "id": n, "method": "textDocument/documentSymbol",
              "params": {"textDocument": {"uri": uri}}})
    done = threading.Event()

    def chatter():
        # small messages, all the time the answers are written
        n = 0
        while not done.is_set():
            try:
                send({"jsonrpc": "2.0", "method": "$/cancelRequest", "params": {"id": -1 - n}})
            except OSError:
                return
            n += 1

    threading.Thread(target=chatter, daemon=True).start()
    answered, failure = set(), None
    deadline = time.time() + 120
    while len(answered) <= REQUESTS and failure is None and time.time() < deadline:
        header = b""
        while not header.endswith(b"\r\n\r\n") and len(header) < 100:
            byte = server.stdout.read(1)
            if not byte:
                break
            header += byte
        if not header.startswith(b"Content-Length: ") or not header.endswith(b"\r\n\r\n") \
                or header.count(b"\r\n") != 2 or not header[16:-4].isdigit():
            failure = f"a broken header after {len(answered)} answers: {header[:60]!r}"
            break
        body = server.stdout.read(int(header[16:-4]))
        try:
            message = json.loads(body)
        except ValueError:
            failure = f"a broken body after {len(answered)} answers: {body[:60]!r}"
            break
        if "id" in message:
            answered.add(message["id"])
    done.set()
    server.kill()
    server.wait()
    if failure is None and len(answered) <= REQUESTS:
        failure = f"{len(answered)} answers of {REQUESTS + 1} in time"
    if failure is not None:
        print(f"FAIL  {failure}")
        return 1
    print(f"PASS  {len(answered)} answers, every frame whole")
    return 0


if __name__ == "__main__":
    sys.exit(main())
