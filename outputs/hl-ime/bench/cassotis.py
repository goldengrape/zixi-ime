"""Replay MSPY on a *separate* Cassotis Linux 2.11/2.13 service.
Uses the documented CSIM API, never contacts the desktop service. No commits.
"""
import argparse
import contextlib
import json
import os
from pathlib import Path
import socket
import struct
import subprocess
import sys
import tempfile
import time

HEADER = struct.Struct('<4sHHHHIQQQI')


def string(s):
    data = s.encode('utf-8')
    return struct.pack('<I', len(data)) + data


def result(buf):
    pos = 0

    def unpack(fmt):
        nonlocal pos
        data = struct.unpack_from('<' + fmt, buf, pos)
        pos += struct.calcsize('<' + fmt)
        return data

    def read_string():
        nonlocal pos
        n, = unpack('I')
        pos += n
        return buf[pos-n:pos].decode('utf-8')

    schema, _, handled, _, flags, selected, _, _, err = unpack('HHBHBiiiI')
    commit, preedit, query, hint, msg = [read_string() for _ in range(5)]
    if err or msg:
        raise ValueError((err, msg))
    if schema not in (2, 3, 4):
        raise ValueError('Unsupported result schema')
    n, = unpack('I')
    candidates = []
    for _ in range(n):
        unpack('BBBBiiiI')
        candidates.append(read_string())
        read_string()
    if selected > 0:
        raise ValueError(('Unexpected selection', selected))
    return dict(candidates=candidates, handled=handled, query=query, preedit=preedit,
                commit=commit, hint=hint, flags=flags)


class Client:
    def __init__(self, connection):
        self.socket = connection
        self.request = self.generation = 0
        state = bytearray(self.send(12, context=0))
        if state[0] not in (12, 14):
            raise ValueError(('Unsupported configuration schema', state[0]))
        state[4:7] = bytes([0, 0, 1])  # Chinese, simplified, Microsoft
        state[7] &= ~(4 | 32)  # Disable fuzzy pinyin and automatic English
        state[14] = 9
        self.send(13, state, context=0)
        verify = self.send(12, context=0)
        if verify[4:8] != state[4:8]:
            raise RuntimeError('MSPY not set')
        self.send(5)
        self.send(8, struct.pack('<HHB', 1, 0, 1))

    def recv(self, n):
        buf = bytearray()
        while len(buf) < n:
            data = self.socket.recv(n-len(buf))
            if not data:
                raise EOFError
            buf.extend(data)
        return buf

    def send(self, op, payload=b'', context=1):
        self.request += 1
        self.generation += int(context and op != 5)
        packet = HEADER.pack(b'CSIM', 1, 0, op, 0, 0, self.request, context,
                             self.generation if context else 0, len(payload))
        self.socket.sendall(packet + payload)
        hdr = HEADER.unpack(self.recv(HEADER.size))
        if hdr[0] != b'CSIM' or hdr[6] != self.request or hdr[-1] > 2**24:
            raise ValueError('Invalid response')
        buf = self.recv(hdr[-1])
        if hdr[5] & 2 or hdr[3] == 15:
            raise RuntimeError((op, buf[8:].decode()))
        return buf

    def replay(self, code, left='', trace=False):
        self.send(7)
        self.send(9, struct.pack('<HHi', 1, 0, len(left.encode('utf-16-le'))//2) + string(left))
        times, steps, committed = [], [], ''
        for k in code:
            payload = struct.pack('<HHHHIIIQ', 1, 0, 0, 0, 0, 0, 0, time.monotonic_ns()//10**6) + string(k)
            t0 = time.perf_counter_ns()
            r = result(self.send(10, payload))
            times.append((time.perf_counter_ns()-t0)//1000)
            committed += r['commit']
            if not r['handled']:
                committed += k
            steps.append(committed + next(iter(r['candidates']), ''))
            if trace:
                print(k, r, times[-1], file=sys.stderr)
        return dict(code=code, left=left, query=r['query'], preedit=r['preedit'], committed=committed, us=times, predictions=steps,
                    candidates=[committed + t for t in r['candidates'][:9]] or
                               ([committed] if committed else []))


@contextlib.contextmanager
def engine(prefix):
    binary = prefix / 'libexec/cassotis-ime/cassotis-engine'
    dictionary = prefix / 'share/cassotis-ime'
    with tempfile.TemporaryDirectory(prefix='hl-cas-', dir='/tmp') as home:
        env = dict(HOME=home, XDG_DATA_HOME=home, XDG_CONFIG_HOME=home,
                   XDG_CACHE_HOME=home, XDG_RUNTIME_DIR=home, LANG='C.UTF-8',
                   PATH='/usr/bin:/bin')
        path = home + '/bench.sock'
        print(subprocess.check_output([binary, '--version'], env=env).decode().strip(),
              file=sys.stderr)
        args = [binary, '--serve', '--socket', path, '--dictionary', dictionary/'dict_sc.db',
                '--dictionary-traditional', dictionary/'dict_tc.db',
                '--user-dictionary', home + '/temp.db']
        proc = subprocess.Popen(args, cwd=home, env=env, stdin=subprocess.DEVNULL,
                                stdout=subprocess.DEVNULL)
        try:
            with socket.socket(socket.AF_UNIX) as sock:
                sock.settimeout(15)
                for _ in range(500):
                    if proc.poll() is not None:
                        raise RuntimeError('Could not start engine')
                    try:
                        sock.connect(path)
                        break
                    except (FileNotFoundError, ConnectionRefusedError):
                        time.sleep(.02)
                else:
                    raise TimeoutError('startup timed out')
                c = Client(sock)
                c.replay('wzrrudpn')
                time.sleep(1)
                c.replay('jn tm t; qi hf hk'.replace(' ', ''))
                libs = Path(f'/proc/{proc.pid}/maps').read_text()
                if 'libonnxruntime' not in libs:
                    raise RuntimeError('Cassotis ONNX runtime not loaded')
                print('ONNX loaded, fresh profile, Microsoft double pinyin', file=sys.stderr)
                yield c
        finally:
            if proc.poll() is None:
                proc.terminate()
            try:
                proc.wait(timeout=3)
            except subprocess.TimeoutExpired:
                proc.kill()
                proc.wait()


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('prefix', type=Path, help='e.g. path/to/extracted/usr')
    p.add_argument('tsv', type=Path, nargs='?')
    p.add_argument('--limit', type=int)
    args = p.parse_args()
    with engine(args.prefix.resolve()) as client:
        if not args.tsv:
            client.replay('wzrrudpn', trace=True)
            client.replay('bzj;', trace=True)
            client.replay('jiqi', '人工智能和', trace=True)
        else:
            for i, line in enumerate(args.tsv.open()):
                if args.limit and i >= args.limit:
                    break
                code, gold, *tail = line.rstrip('\n').split('\t')
                row = client.replay(code, tail[0] if tail else '')
                print(json.dumps(row, ensure_ascii=False, separators=(',', ':')), flush=True)
                if (i+1) % 100 == 0:
                    print(i+1, time.strftime('%T'), file=sys.stderr)
