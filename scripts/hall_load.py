"""Run a private aemu_postoffice copy on loopback. No external target option."""
import argparse
import ctypes
import hashlib
import json
import os
from pathlib import Path
import shutil
import socket
import struct
import subprocess
import tempfile
import time
from contextlib import closing

HOST = "127.0.0.1"
CLOCK = time.perf_counter
LEVELS = (25, 50, 100, 250, 500, 1000)


def usage(proc):
    if os.name == "nt":
        kernel = ctypes.WinDLL("kernel32")
        handle = ctypes.c_void_p(int(proc._handle))
        times = (ctypes.c_ulonglong * 4)()
        if not kernel.GetProcessTimes(handle, *(ctypes.byref(times, i*8) for i in range(4))):
            raise ctypes.WinError()
        memory = (ctypes.c_size_t * 16)()
        if not kernel.K32GetProcessMemoryInfo(handle, memory, ctypes.sizeof(memory)):
            raise ctypes.WinError()
        return (times[2]+times[3])/1e7, memory[1+8//ctypes.sizeof(ctypes.c_size_t)]
    root = Path('/proc') / str(proc.pid)
    fields = (root/'stat').read_text().rsplit(')', 1)[1].split()
    return ((int(fields[11])+int(fields[12]))/os.sysconf('SC_CLK_TCK'),
            int((root/'statm').read_text().split()[1])*os.sysconf('SC_PAGE_SIZE'))


def scan(clients):
    # Poll in small batches to stay below Windows select limits. Timestamp receipt
    # at the client, including scheduling and server tick time.
    import select
    waiting = {}
    for client in clients:
        waiting[client] = CLOCK()
        client.sendall(b'\x04')
    deadline = CLOCK()+5
    samples = []
    while waiting and CLOCK() < deadline:
        pending = list(waiting)
        for i in range(0, len(pending), 250):
            ready = select.select(pending[i:i+250], [], [], .002)[0]
            for client in ready:
                if client.recv(1) != b'\x05':
                    raise RuntimeError("expected scan-complete on empty server")
                samples.append(1000*(CLOCK()-waiting.pop(client)))
    if waiting:
        raise TimeoutError(f"{len(waiting)} missing scan replies")
    return samples


def measure(proc, port, count, rounds):
    clients = []
    try:
        for i in range(count):
            client = socket.create_connection((HOST, port), timeout=5)
            clients.append(client)
            client.sendall(struct.pack('!B6s128s9s', 1, b'\x02\x00'+(i+1).to_bytes(4,'big'),
                                       f'Lab{i}'.encode(), b'ULES01213'))
            if len(clients) % 20 == 0:
                scan(clients[-20:])  # pace admission to the server tick
        scan(clients)
        cpu, rss = usage(proc)
        started = CLOCK()
        samples = []
        for _ in range(rounds):
            samples.extend(scan(clients))
            rss = max(rss, usage(proc)[1])
        elapsed = CLOCK()-started
        used = usage(proc)[0]-cpu
        samples.sort()
        return dict(clients=count, replies=len(samples), missing=count*rounds-len(samples),
                    seconds=round(elapsed, 3), cpu_one_core_pct=round(100*used/elapsed, 2),
                    sampled_rss_mib=round(rss/2**20, 2),
                    scan_payload_bytes_per_second=round(2*len(samples)/elapsed),
                    p50_ms=round(samples[(len(samples)-1)//2], 2),
                    p95_ms=round(samples[(len(samples)*95-1)//100], 2))
    finally:
        for client in clients:
            client.close()


def relay_capacity(proc, port, count=250):
    """Pairs in independent rooms, 16 PDP ports each. Check the actual data path."""
    from contextlib import ExitStack

    def mac(index):
        return b'\x02\x00' + (index+1).to_bytes(4, 'big')

    with ExitStack() as stack:
        def connect(offset):
            return stack.enter_context(socket.create_connection((HOST, port+offset), timeout=5))

        controls = []
        for i in range(count):
            client = connect(0)
            controls.append(client)
            client.sendall(struct.pack('!B6s128s9sB8s', 1, mac(i), f'Lab{i}'.encode(),
                                       b'ULES01213', 2, f'L{i//2:07}'.encode()))
            if i % 10 == 9:
                time.sleep(.075)
        time.sleep(1)
        relays = []
        last = CLOCK()
        for lane in range(16):
            for i in range(count):
                peer = connect(1)
                peer.sendall(struct.pack('<i8sH8sH', 0, mac(i), 2000+lane, b'', 0))
                relays.append(peer)
                if len(relays) % 10 == 0:
                    time.sleep(.04)
                if CLOCK()-last > 3:
                    for client in controls:
                        client.sendall(b'\x00')
                    last = CLOCK()
            if lane in (0, 3, 7, 11, 15):
                time.sleep(.8)
                cpu, rss = usage(proc)
                start = CLOCK()
                for j, peer in enumerate(relays):
                    row, i = divmod(j, count)
                    peer.sendall(struct.pack('<8sHII', mac(i ^ 1), 2000+row, 4, j))
                for j, peer in enumerate(relays):
                    row, i = divmod(j, count)
                    expected = struct.pack('<8sHII', mac(i ^ 1), 2000+row, 4, j ^ 1)
                    data = bytearray()
                    while len(data) < len(expected):
                        chunk = peer.recv(len(expected)-len(data))
                        if not chunk:
                            raise RuntimeError(f'relay closed at {j}')
                        data.extend(chunk)
                    if data != expected:
                        raise RuntimeError(f'unexpected relay delivery at {j}')
                elapsed = CLOCK()-start
                print(json.dumps(dict(verified_pdp=len(relays), controls=count,
                                      batch_ms=round(elapsed*1000, 2),
                                      cpu_seconds=round(usage(proc)[0]-cpu, 3),
                                      rss_mib=round(rss/2**20, 2))), flush=True)
        extra = connect(1)
        extra.sendall(struct.pack('<i8sH8sH', 0, mac(0), 2016, b'', 0))
        try:
            rejected = extra.recv(1) == b''
        except ConnectionResetError:
            rejected = True
        except socket.timeout:
            rejected = None
        print(json.dumps(dict(extra_connection_closed=rejected)), flush=True)
    time.sleep(2)
    if proc.poll() is not None:
        raise RuntimeError("server exited after mass disconnect")
    print(json.dumps(dict(after_disconnect_replies=measure(proc, port, count, 1)['replies'])), flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('binary', type=Path)
    parser.add_argument('--rounds', type=int, default=10, choices=range(1, 101))
    parser.add_argument('--maximum', type=int, choices=LEVELS, default=250)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument('--relay-capacity', action='store_true')
    mode.add_argument('--ctest', type=Path, help='Run the local relay regression instead of a ramp')
    args = parser.parse_args()
    binary = args.binary.resolve(strict=True)
    with tempfile.TemporaryDirectory() as temp:
        work = Path(temp)
        exe = Path(shutil.copy2(binary, work))
        for name in ('game_db.json', 'banlist.json', 'social_filter.json'):
            shutil.copyfile(binary.with_name(name), work/name)
        config = json.loads(binary.with_name('config.json').read_text(encoding='utf8'))
        ports = []
        while len(ports) < 3:
            with closing(socket.socket()) as probe:
                probe.bind((HOST, 0))
                port = probe.getsockname()[1]
                if not ports and port < 65535:
                    ports.extend((port, port+1))
                elif ports and port not in ports:
                    ports.append(port)
        config.update(ip_addr='::FFFF:127.0.0.1', adhocctl_port=ports[0], port=ports[1],
                      http_status_server_port=ports[2], adhocctl_max_num_sessions_per_ip=1000,
                      adhocctl_max_num_sessions=1000, enable_adhocctl=True, strict_mode=True,
                      max_num_sessions=4000, max_num_sessions_per_mac=20)
        (work/'config.json').write_text(json.dumps(config), encoding='utf8')
        print(json.dumps(dict(sha256=hashlib.sha256(exe.read_bytes()).hexdigest(),
                              rounds=args.rounds, per_ip=1000, relay_traffic=bool(args.ctest or args.relay_capacity))), flush=True)
        with subprocess.Popen([str(exe)], cwd=work, stdout=subprocess.DEVNULL,
                              stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL) as proc:
            try:
                time.sleep(1.5)
                if args.relay_capacity:
                    relay_capacity(proc, ports[0])
                    return
                if args.ctest:
                    env = dict(os.environ, MHF_ADHOC_TEST_SERVER=f'{HOST}:{ports[0]}',
                               MHF_HALL_LOOPBACK=f'{HOST}:{ports[0]}',
                               MHF_ADHOC_TEST_JITTER='1', MHF_ADHOC_TEST_STRICT='1')
                    subprocess.run(['ctest','--test-dir',str(args.ctest),'-C','Release',
                                    '--no-tests=error','-V','-R','^(psp_adhocctl_server|mhfu_hall_relay)$'],
                                   env=env, check=True, timeout=100)
                    return
                for n in LEVELS:
                    if n > args.maximum:
                        break
                    if proc.poll() is not None:
                        raise RuntimeError(f"server exited: {proc.returncode}")
                    result = measure(proc, ports[0], n, args.rounds)
                    time.sleep(1.2)
                    result['rejoin'] = measure(proc, ports[0], n, 1)['replies']
                    print(json.dumps(result), flush=True)
                    time.sleep(1.2)
            finally:
                if proc.poll() is None:
                    proc.terminate()
                    try:
                        proc.wait(5)
                    except subprocess.TimeoutExpired:
                        proc.kill()


if __name__ == '__main__':
    main()
