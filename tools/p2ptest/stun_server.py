import socket
import struct
import sys

COOKIE = 0x2112A442
BINDING_REQUEST = 0x0001
BINDING_SUCCESS = 0x0101
XOR_MAPPED_ADDRESS = 0x0020
FAMILY_IPV4 = 0x01


def answer(req, addr):
    if len(req) < 20:
        return None
    mtype, mlen, cookie = struct.unpack_from(">HHI", req, 0)
    if mtype != BINDING_REQUEST or cookie != COOKIE:
        return None
    txid = req[8:20]
    ip = struct.unpack(">I", socket.inet_aton(addr[0]))[0] ^ COOKIE
    port = addr[1] ^ (COOKIE >> 16)
    attr = struct.pack(">HHBBHI", XOR_MAPPED_ADDRESS, 8, 0, FAMILY_IPV4, port, ip)
    return struct.pack(">HHI", BINDING_SUCCESS, len(attr), COOKIE) + txid + attr


def main():
    port = int(sys.argv[1]) if len(sys.argv) > 1 else 3478
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.bind(("127.0.0.1", port))
    print("stun on 127.0.0.1:%d" % port, flush=True)
    while True:
        req, addr = s.recvfrom(2048)
        out = answer(req, addr)
        if out:
            s.sendto(out, addr)
            print("answered %s:%d" % addr, flush=True)


if __name__ == "__main__":
    main()
