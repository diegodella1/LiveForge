#!/usr/bin/env python3
"""Send LiveForge's Program and Preview tally to an IPv4 TSL UMD v5 receiver."""

import argparse
from getpass import getpass
from http.client import HTTPConnection, HTTPException
from ipaddress import IPv4Address
import json
import socket
from struct import error as StructureError, pack, unpack_from
import time


def port(value):
    number = int(value)
    if not 1 <= number <= 65535:
        raise argparse.ArgumentTypeError("Enter a port from 1 to 65535.")
    return number


def index(value):
    number = int(value)
    if not 0 <= number <= 65534:
        raise argparse.ArgumentTypeError("Enter an index from 0 to 65534.")
    return number


def mapping(value):
    display, separator, source = value.partition("=")
    if not separator or not source or len(source) > 80:
        raise argparse.ArgumentTypeError("Enter DISPLAY=SOURCE_ID.")
    return index(display), source


def read_state(api_port, token):
    connection = HTTPConnection("127.0.0.1", api_port, timeout=0.8)
    try:
        connection.request("GET", "/v1/state", headers={"Authorization": f"Bearer {token}"})
        response = connection.getresponse()
        if response.status != 200:
            raise ValueError(f"LiveForge returned HTTP {response.status}")
        state = json.loads(response.read(1024 * 1024))
        if state.get("version") != 1:
            raise ValueError("Unsupported LiveForge state version")
        return state
    finally:
        connection.close()


def printable_label(value):
    return "".join(character if character.isprintable() else " " for character in value)


def display_states(state, bindings):
    sources = {source["id"]: source for source in state["inputs"]}
    result = {}
    for display, source_id in bindings.items():
        source = sources.get(source_id)
        if source is None:
            result[display] = (False, False, "")
            continue
        tally = state["videoTally"].get(str(source["slot"]), {})
        result[display] = (tally.get("program", False), tally.get("preview", False), printable_label(source["name"]))
    return result


def datagram(screen, displays):
    payload = bytearray(pack("<BBH", 0, 1, screen))
    for display, (program, preview, name) in displays.items():
        # Right lamp is Program, left lamp is Preview. The text gives Program priority.
        text_tally = 1 if program else 2 if preview else 0
        control = (3 << 6) | (int(preview) * 2 << 4) | (text_tally << 2) | int(program)
        label = name.encode("utf-16le")[:72].decode("utf-16le", errors="ignore").encode("utf-16le")
        payload.extend(pack("<HHH", display, control, len(label)))
        payload.extend(label)
    return pack("<H", len(payload)) + payload


def send_tally(api_port, token, receiver, screen, bindings):
    previous = {}
    last_sent = 0
    connected = False
    error_message = ""
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as sender:
        try:
            while True:
                try:
                    current = display_states(read_state(api_port, token), bindings)
                except (OSError, HTTPException, KeyError, TypeError, ValueError) as error:
                    message = f"LiveForge tally unavailable ({error}). Waiting for a fresh snapshot."
                    if message != error_message:
                        print(message, flush=True)
                    error_message = message
                    current = {display: (False, False, label) for display, (_, _, label) in previous.items()}
                    connected = False
                else:
                    if not connected:
                        print("LiveForge tally connected.", flush=True)
                    connected = True
                    error_message = ""
                now = time.monotonic()
                if current and (current != previous or now - last_sent >= 2):
                    sender.sendto(datagram(screen, current), receiver)
                    if current != previous:
                        for display, (program, preview, label) in current.items():
                            print(f"{display}  Program {'on' if program else 'off'}  "
                                  f"Preview {'on' if preview else 'off'}  {label or '(unavailable)'}", flush=True)
                    last_sent = now
                    previous = current
                time.sleep(0.1)
        except KeyboardInterrupt:
            pass
        finally:
            if previous:
                off = {display: (False, False, label) for display, (_, _, label) in previous.items()}
                sender.sendto(datagram(screen, off), receiver)


def listen_tally(udp_port):
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as receiver:
        receiver.bind(("127.0.0.1", udp_port))
        print(f"Listening for TSL UMD v5 on 127.0.0.1:{udp_port}. Press Ctrl+C to stop.", flush=True)
        previous = b""
        try:
            while True:
                packet = receiver.recv(2048)
                if packet == previous:
                    continue
                try:
                    length, version, flags, screen = unpack_from("<HBBH", packet)
                    if length != len(packet) - 2 or version != 0 or flags != 1:
                        continue
                    offset = 6
                    rows = []
                    while offset < len(packet):
                        display, control, size = unpack_from("<HHH", packet, offset)
                        start = offset + 6
                        offset = start + size
                        if offset > len(packet):
                            raise ValueError("Incomplete display message")
                        label = printable_label(packet[start:offset].decode("utf-16le"))
                        rows.append(f"Screen {screen} display {display}  "
                                    f"Program {'on' if control & 3 == 1 else 'off'}  "
                                    f"Preview {'on' if (control >> 4) & 3 == 2 else 'off'}  {label}")
                except (StructureError, ValueError):
                    continue
                if rows:
                    print("\n".join(rows), flush=True)
                previous = packet
        except KeyboardInterrupt:
            pass


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--api-port", type=port, help="Port shown in LiveForge Remote control.")
    parser.add_argument("--receiver", type=IPv4Address, default=IPv4Address("127.0.0.1"))
    parser.add_argument("--port", type=port, default=62000, help="UDP port of the tally receiver.")
    parser.add_argument("--screen", type=index, default=0)
    parser.add_argument("--map", type=mapping, action="append", default=[], metavar="DISPLAY=SOURCE_ID")
    parser.add_argument("--list", action="store_true", help="List IDs of the currently available sources and exit.")
    parser.add_argument("--listen", action="store_true", help="Show incoming tally from the rehearsal sender on loopback.")
    args = parser.parse_args()
    if args.listen:
        try:
            listen_tally(args.port)
        except OSError as error:
            parser.exit(1, f"{error}\n")
        return
    if not args.api_port:
        parser.error("Enter the Remote control port with --api-port.")
    bindings = dict(args.map)
    if not args.list and (not 1 <= len(args.map) <= 16 or len(bindings) != len(args.map)):
        parser.error("Provide one to sixteen distinct display mappings with --map.")
    if args.receiver.is_multicast or args.receiver.is_unspecified or args.receiver == IPv4Address("255.255.255.255"):
        parser.error("Enter the IPv4 address of one tally receiver.")
    token = getpass("LiveForge access code: ").strip()
    if not token:
        parser.error("Enter the access code shown in LiveForge Remote control.")
    try:
        if args.list:
            for source in read_state(args.api_port, token)["inputs"]:
                print(f'{source["id"]}  {printable_label(source["name"])}')
        else:
            send_tally(args.api_port, token, (str(args.receiver), args.port), args.screen, bindings)
    except (OSError, HTTPException, KeyError, TypeError, ValueError) as error:
        parser.exit(1, f"{error}\n")


if __name__ == "__main__":
    main()
