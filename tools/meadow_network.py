"""Loopback probe for the three Meadow schedulers. Run after generate_protocol.py."""
import argparse
import contextlib
import csv
import os
from pathlib import Path
import socket
import struct
import subprocess
import time

from world_bot import receive, request, wire, exact


def check(condition, message):
    if not condition:
        raise RuntimeError(message)


def extension(sock, seq, command, invalid=False):
    import helix_meadow_pb2 as pb
    msg = pb.Request(version=99 if invalid else 1, request_id=seq)
    getattr(msg, command).SetInParent()
    data = b"HMA1" + msg.SerializeToString()
    sock.sendall(struct.pack("!I", len(data)) + data)
    size = struct.unpack("!I", exact(sock, 4))[0]
    check(4 < size <= 65536, "extension size")
    buf = exact(sock, size)
    check(buf.startswith(b"HMA1"), "extension signature")
    result = pb.Response.FromString(buf[4:])
    check(result.version == 1 and result.request_id == seq, "response ID")
    if invalid:
        check(result.status == 3, "invalid version")
    elif command == "radar":
        check(result.HasField("nearby") and result.nearby.population == 64, "population")
        bots = result.nearby.bots
        check(0 < len(bots) <= 16 and len({b.id for b in bots}) == len(bots), "radar IDs")
        check(all(0 <= b.hp <= 100 for b in bots), "bot HP")
    else:
        check(result.status == 1, "action queue")
    return result


def probe(exe, config, model, round_id, output, ai):
    with socket.socket() as reservation:
        reservation.bind(("127.0.0.1", 0))
        port = reservation.getsockname()[1]
    env = {k: v for k, v in os.environ.items() if not k.upper().startswith("HELIX_")}
    env.update(HELIX_NETWORK__IP="127.0.0.1", HELIX_NETWORK__PORT=str(port), HELIX_NETWORK__IO_THREADS="2",
               HELIX_MMO__EXECUTION=model, HELIX_MMO__TICK_MS="50", HELIX_MMO__BATCH_SIZE="64",
               HELIX_TASKS__WORKER_THREADS="4", HELIX_PROTOCOL__SERIALIZER="protobuf",
               HELIX_NETWORK__TRANSPORT="tcp", HELIX_CLUSTER__ENABLED="false")
    env["HELIX_MEADOW__BOTS"] = "64" if ai else "0"
    server = subprocess.Popen([str(exe.resolve()), str(config.resolve())], env=env, stdout=subprocess.PIPE,
                              stderr=subprocess.STDOUT, creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
    try:
        with contextlib.ExitStack() as stack:
            clients, arena = [], []
            for i in range(8):
                deadline = time.monotonic() + 6
                while True:
                    try:
                        s = socket.create_connection(("127.0.0.1", port), 2)
                        break
                    except OSError:
                        if time.monotonic() >= deadline or server.poll() is not None:
                            raise
                        time.sleep(.02)
                stack.callback(s.close)
                s.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
                hello = receive(s).welcome
                if hello.world_id == 2:
                    arena.append((s, hello.entity_id, i))
                clients.append(s)
            check(len(arena) == 4, "room assignment")
            time.sleep(.11)
            hp = 100
            if ai:
                extension(arena[0][0], 999, "burst", invalid=True)
                prior = extension(arena[0][0], 1000, "radar").nearby
            changed = False
            for frame in range(60):
                moves = [wire.MoveCommand(destination=wire.Position(x=i, z=frame/8+1 if ai else frame+1)) for i in range(8)]
                begin = time.perf_counter_ns()
                for s, move in zip(clients, moves):
                    ack = request(s, move=move)
                    check(ack.reply.status == wire.REPLY_STATUS_QUEUED, "move rejected")
                if frame in (5, 20, 35, 50):
                    ack = request(arena[0][0], attack=wire.AttackCommand(target_entity_id=arena[1][1]))
                    check(ack.reply.status == wire.REPLY_STATUS_QUEUED, "attack rejected")
                    hp -= 10
                if ai:
                    if frame % 3 == 0:
                        extension(arena[0][0], 101+frame, "burst")
                    if frame in (8, 23, 38, 53):
                        extension(arena[1][0], 201+frame, "recover")
                        hp = min(100, hp+15)
                    for i, sock in enumerate(clients):
                        scan = extension(sock, 301+frame*8+i, "radar").nearby
                        if sock is arena[0][0] and scan.tick > prior.tick:
                            changed |= list(scan.bots) != list(prior.bots)
                            prior = scan
                accepted = time.perf_counter_ns()
                while True:
                    target = request(arena[1][0], look=wire.LookCommand()).state
                    if target.position.z == moves[arena[1][2]].destination.z and target.health == hp:
                        states = [request(s, look=wire.LookCommand()).state for s in clients]
                        if all(state.position == m.destination and sum(i < 1 << 60 for i in state.visible_entity_ids) == 3
                               for state, m in zip(states, moves)):
                            break
                    check(time.perf_counter_ns()-begin < 2_000_000_000, "state timeout")
                    time.sleep(.001)
                applied = time.perf_counter_ns()
                if frame >= 10:
                    output.writerow([model, round_id, frame-9, (accepted-begin)/1000, (applied-begin)/1000, hp, 128 if ai else 0])
            check(not ai or changed, "frozen bot states")
            check(server.poll() is None, "server exited")
    finally:
        if server.poll() is None:
            server.terminate()
        log = server.communicate(timeout=5)[0].decode(errors="replace")
        check("world_execution="+model in log, log)
    print(model, round_id, "OK", flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for arg in ("exe", "config", "output"):
        parser.add_argument(arg, type=Path)
    parser.add_argument("--ai", action="store_true")
    args = parser.parse_args()
    check(args.config.is_file(), "missing config")
    modes = ["meadow_room", "meadow_parallel", "meadow_graph"]
    with args.output.open("w", encoding="utf8", newline="") as f:
        writer = csv.writer(f)
        writer.writerow(["model", "round", "frame", "ack_batch_us", "observed_batch_us", "target_hp", "bots"])
        for i in range(3):
            for model in modes[i:]+modes[:i]:
                probe(args.exe, args.config, model, i+1, writer, args.ai)
                f.flush()
