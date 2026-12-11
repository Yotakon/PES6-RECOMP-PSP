#!/usr/bin/env python3
"""pes6_mem.py: lee, vuelca y escribe la memoria del juego mientras corre, por Wi-Fi (sin adb).

El port abre un servicio HTTP muy pequeño con PES6_DEBUG_SERVER=1 (puerto PES6_DEBUG_PORT, 8080 por
defecto). Este cliente es el equivalente a la ventana de memoria del depurador remoto de PPSSPP:
mismas direcciones que allí (0x088xxxxx RAM de usuario, 0x09xxxxxx VRAM, 0x0001xxxx scratchpad).

    tools/pes6_mem.py read 0x08A2BDD0 64            # volcado hexadecimal con ASCII
    tools/pes6_mem.py read 0x08A2BDD0 64 --json      # los bytes, en JSON
    tools/pes6_mem.py dump ram.bin 0x08800000 0x100000
    tools/pes6_mem.py poke 0x08A2BDD0 0000803F       # escribe los bytes (hex)
    tools/pes6_mem.py info                           # qué direcciones interesan, ya volcadas

El servidor es de un solo hilo y no toca el juego: lo que se lee es la memoria del propio invitado.
"""
import json
import socket
import sys

DEFAULT_HOST = "192.168.1.2"          # se puede cambiar con --host o PES6_HOST


def host_port(argv):
    host, port = DEFAULT_HOST, 8080
    rest = []
    i = 0
    while i < len(argv):
        if argv[i] == "--host" and i + 1 < len(argv):
            host = argv[i + 1]; i += 2
        elif argv[i] == "--port" and i + 1 < len(argv):
            port = int(argv[i + 1]); i += 2
        else:
            rest.append(argv[i]); i += 1
    import os
    host = os.environ.get("PES6_HOST", host)
    port = int(os.environ.get("PES6_PORT", port))
    return host, port, rest


def request(host, port, method, path, body=b"", timeout=10.0):
    s = socket.create_connection((host, port), timeout)
    head = f"{method} {path} HTTP/1.0\r\nHost: {host}\r\nContent-Length: {len(body)}\r\n\r\n".encode()
    s.sendall(head + body)
    data = b""
    while True:
        chunk = s.recv(65536)
        if not chunk:
            break
        data += chunk
    s.close()
    head_end = data.find(b"\r\n\r\n")
    if head_end < 0:
        raise SystemExit("respuesta vacía (¿está el juego abierto y PES6_DEBUG_SERVER=1?)")
    status = data[:head_end].split(b"\r\n")[0].decode(errors="replace")
    payload = data[head_end + 4:]
    if "200" not in status:
        raise SystemExit(f"{status}\n{payload.decode(errors='replace')}")
    return payload


def main(argv):
    host, port, a = host_port(argv)
    if not a:
        print(__doc__)
        return 2
    cmd = a[0]
    if cmd == "read":
        addr = int(a[1], 0)
        n = int(a[2], 0) if len(a) > 2 and not a[2].startswith("--") else 64
        raw = request(host, port, "GET", f"/ram.bin?addr={addr:#x}&len={n}")
        if "--json" in a:
            print(json.dumps({"addr": addr, "bytes": list(raw)}))
            return 0
        for off in range(0, len(raw), 16):
            row = raw[off:off + 16]
            hexs = " ".join(f"{b:02X}" for b in row)
            text = "".join(chr(b) if 32 <= b < 127 else "." for b in row)
            print(f"{addr + off:08X}: {hexs:<47}  {text}")
        return 0
    if cmd == "dump":
        out = a[1]
        addr = int(a[2], 0) if len(a) > 2 else 0x08800000
        n = int(a[3], 0) if len(a) > 3 else 0x1800000
        raw = request(host, port, "GET", f"/ram.bin?addr={addr:#x}&len={n}", timeout=120.0)
        open(out, "wb").write(raw)
        print(f"{len(raw)} bytes de {addr:#010x} en {out}")
        return 0
    if cmd == "poke":
        addr = int(a[1], 0)
        body = a[2].encode()
        out = request(host, port, "POST", f"/poke?addr={addr:#x}", body)
        print(out.decode(errors="replace").strip())
        return 0
    if cmd == "info":
        print(request(host, port, "GET", "/").decode(errors="replace"))
        print("Direcciones útiles (docs/21): pila de escenas 0x089ECF88, jugadores 0x08A2BDD0,")
        print("balón *0x089C43F4, posesión 0x08A2F618/F64C/F667, marcador *0x090B1110.")
        return 0
    print(__doc__)
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
