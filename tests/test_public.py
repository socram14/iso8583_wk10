#!/usr/bin/env python3
"""Public acceptance check using the supplied course simulator."""
import os
import socket
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SIM = ROOT / 'simulator'
sys.path.insert(0, str(SIM))
from iso8583_common import load_spec, load_message, encode_message, decode_message
from tcp_framing import send_frame, recv_frame


def port():
    with socket.socket() as s:
        s.bind(('127.0.0.1', 0))
        return s.getsockname()[1]


def ready(proc, number):
    for _ in range(100):
        if proc.poll() is not None:
            raise RuntimeError('process exited during startup')
        try:
            with socket.create_connection(('127.0.0.1', number), timeout=.1):
                return
        except OSError:
            time.sleep(.05)
    raise RuntimeError('process did not start listening')


def stop(proc):
    proc.terminate()
    try:
        proc.wait(timeout=3)
    except subprocess.TimeoutExpired:
        proc.kill()
        proc.wait()


def main():
    binary = str(Path(sys.argv[1]).resolve())
    spec_path = SIM / 'specs/nibss-v1.16.json'
    spec = load_spec(spec_path)
    payload = encode_message(load_message(SIM / 'messages/network-sign-on.json'), spec)
    def exchange(number):
        with socket.create_connection(('127.0.0.1', number), timeout=5) as client:
            send_frame(client, payload, 'binary-2')
            reply = decode_message(recv_frame(client, 'binary-2'), spec)
            assert (reply['t'], reply.get('39')) == ('0810', '00'), reply
    a, g = port(), port()
    while g == a:
        g = port()
    server = subprocess.Popen([sys.executable, str(SIM / 'server.py'), '--host', '127.0.0.1', '--port', str(a), '--spec', str(spec_path), '--rules', str(SIM / 'rules/nibss-rules.json'), '--framing', 'binary-2', '--log-view', 'none'], cwd=SIM)
    try:
        ready(server, a)
        exchange(a)
        print('PASS direct authorizer exchange', flush=True)
        env = dict(os.environ, ISO8583_UPSTREAM_TIMEOUT_MS='1500')
        env.pop('ISO8583_DB_PATH', None)
        gateway = subprocess.Popen([binary, f'127.0.0.1:{g}', f'127.0.0.1:{a}'], env=env)
        try:
            ready(gateway, g)
            exchange(g)
            assert gateway.poll() is None
            print('PASS gateway-mediated exchange', flush=True)
        finally:
            stop(gateway)
    finally:
        stop(server)


if __name__ == '__main__':
    if len(sys.argv) != 2:
        sys.exit('Usage: python test_public.py /path/to/gateway')
    main()
