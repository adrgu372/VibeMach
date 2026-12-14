#!/usr/bin/env python3
"""Local UDP echo for the desktop's explicit link test; never binds LAN/WAN."""
import socket, subprocess, threading, sys
PORT=40555
with socket.socket(socket.AF_INET,socket.SOCK_DGRAM) as sock:
    sock.bind(('127.0.0.1', PORT))
    sock.settimeout(.2)
    done=threading.Event()
    def echo():
        while not done.is_set():
            try:
                data, peer = sock.recvfrom(64)
                if len(data)==16 and data[:8]==b'VIBEPING':
                    sock.sendto(data,peer)
            except socket.timeout: pass
    worker=threading.Thread(target=echo,daemon=True);worker.start()
    try:
        print('[NETWORK] loopback-only UDP test endpoint ready',flush=True)
        raise SystemExit(subprocess.call(sys.argv[1:]))
    finally:
        done.set();worker.join(timeout=1)
