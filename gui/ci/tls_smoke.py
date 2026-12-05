#!/usr/bin/env python3
# tls_smoke.py - TLS ソケット (SOCK_STREAM_TLS) のエンドツーエンド確認
# 疑似ゲスト (ファイルプロトコル) から example.com の HTTPS 取得を試す。
# 使い方: python3 tls_smoke.py <hfsnet-host binary> [folder]
import os, struct, subprocess, sys, tempfile, time

REQ_HDR = struct.Struct(">2sBBIHHII")
RES_HDR = struct.Struct(">2sBBIiHHII")
OP_OPEN, OP_CLOSE, OP_CONNECT, OP_SEND, OP_RECV = 1, 2, 3, 4, 5
OP_RESOLVE = 7

failures = []
def check(name, cond, detail=""):
    print(("PASS " if cond else "FAIL ") + name + (f" ({detail})" if detail else ""))
    if not cond:
        failures.append(name)

class SimGuest:
    def __init__(self, folder):
        self.req = os.path.join(folder, "HFSREQ.BIN")
        self.res = os.path.join(folder, "HFSRES.BIN")
        self.seq = 0
    def rpc(self, op, sock=0, port=0, arg=0, addr=0, length=0, payload=b"", timeout=20.0):
        self.seq += 1
        if op == OP_RECV:
            raw = REQ_HDR.pack(b"HN", op, sock, self.seq, port, arg, addr, length)
        else:
            raw = REQ_HDR.pack(b"HN", op, sock, self.seq, port, arg, addr,
                               length if payload == b"" else len(payload)) + payload
        tmp = self.req + ".tmp"
        with open(tmp, "wb") as f:
            f.write(raw)
        os.replace(tmp, self.req)
        t0 = time.time()
        while time.time() - t0 < timeout:
            try:
                with open(self.res, "rb") as f:
                    data = f.read()
            except OSError:
                data = b""
            if len(data) >= RES_HDR.size:
                magic, rop, rsock, rseq, result, rport, _f, rlen, aux = RES_HDR.unpack(data[:RES_HDR.size])
                if magic == b"HN" and rseq == self.seq:
                    return result, rport, rlen, aux, data[RES_HDR.size:]
            time.sleep(0.005)
        raise TimeoutError(f"op={op} seq={self.seq}")

def main():
    binary = sys.argv[1]
    folder = sys.argv[2] if len(sys.argv) > 2 else tempfile.mkdtemp(prefix="hfsnet-tls-")
    os.makedirs(folder, exist_ok=True)
    proc = subprocess.Popen([binary, "--headless", "--poll", "2", folder],
                            stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    try:
        time.sleep(1.0)
        g = SimGuest(folder)
        r, _, _, ip, _ = g.rpc(OP_RESOLVE, payload=b"example.com\x00")
        check("RESOLVE example.com", r == 0 and ip != 0,
              ".".join(str((ip >> s) & 255) for s in (24, 16, 8, 0)))
        r, _, _, _, _ = g.rpc(OP_OPEN, arg=8)
        check("OPEN TLS socket (arg=8)", r == 0)
        r, _, _, _, _ = g.rpc(OP_CONNECT, port=443, addr=ip, timeout=30.0)
        check("CONNECT (TCP+TLS handshake)", r == 0, f"result={r}")
        req = b"GET / HTTP/1.0\r\nHost: example.com\r\nConnection: close\r\n\r\n"
        r, _, _, _, _ = g.rpc(OP_SEND, payload=req)
        check("SEND request", r == len(req), f"sent={r}")
        body = b""
        for _ in range(40):
            r, _, rlen, _, payload = g.rpc(OP_RECV, length=2048, timeout=30.0)
            if r > 0:
                body += payload
                if len(body) > 2000:
                    break
            elif r == 0:
                break
            else:
                time.sleep(0.2)
        check("RECV page", len(body) > 100, f"{len(body)} bytes")
        check("page is Example Domain", b"Example Domain" in body)
        g.rpc(OP_CLOSE)
    finally:
        proc.terminate()
        try:
            out, _ = proc.communicate(timeout=5)
            for line in out.decode(errors="replace").splitlines():
                if "TLS" in line:
                    print("host log:", line)
        except Exception:
            proc.kill()
    print("FAILURES:", failures if failures else "none")
    return 1 if failures else 0

if __name__ == "__main__":
    sys.exit(main())
