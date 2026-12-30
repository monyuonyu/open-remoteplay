#!/usr/bin/env python3
"""A PS5 for smoke-test.sh that only says it's on, while the file console-on exists.

The emulator reaches this machine as 10.0.2.2, one of the addresses the app asks."""
import os
import socket

s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
s.bind(("127.0.0.1", 9302))
while True:
    question, sender = s.recvfrom(2048)
    if question.startswith(b"SRCH") and os.path.exists("console-on"):
        s.sendto(b"HTTP/1.1 200 Ok\nhost-id:0A0B0C0D0E0F\nhost-type:PS5\nhost-name:Living room\nhost-request-port:997\n"
                 b"device-discovery-protocol-version:00030010\nsystem-version:00000000\n", sender)
