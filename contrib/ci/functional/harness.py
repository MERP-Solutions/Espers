"""Minimal regtest harness for Espersd functional tests.

Starts private regtest nodes on localhost, talks JSON-RPC to them and uses the
regtest-only RPC commands `generate` and `setmocktime` to drive the chain.
Nothing here touches MainNet or ~/.ESP.
"""
import base64
import json
import os
import shutil
import subprocess
import tempfile
import time
import urllib.error
import urllib.request

ESPERSD = os.path.abspath(os.environ.get("ESPERSD", "src/Espersd"))
ROOT = os.environ.get("ESPERS_TEST_DIR") or tempfile.mkdtemp(prefix="espers-functional-")
_OPENER = urllib.request.build_opener(urllib.request.ProxyHandler({}))  # never go through a proxy
_nodes = []


class Node:
    def __init__(self, name, idx, deminodes=0, demi=None, connect=None, staking=0, extra=()):
        self.name = name
        self.port, self.rpcport = 41000 + idx, 42000 + idx
        self.dir = os.path.join(ROOT, name)
        self.deminodes, self.demi = deminodes, demi or []
        self.connect, self.staking, self.extra = connect or [], staking, extra
        self.proc = None
        _nodes.append(self)

    def write_conf(self):
        net_dir = os.path.join(self.dir, "regtest")
        os.makedirs(net_dir, exist_ok=True)
        lines = ["#89131 version", "server=1", "listen=1", f"port={self.port}", f"rpcport={self.rpcport}",
                 "rpcuser=test", "rpcpassword=test", "rpcallowip=127.0.0.1", "dnsseed=0", "upnp=0",
                 f"deminodes={self.deminodes}", f"staking={self.staking}"]
        # connect= keeps the node from dialing anything but the listed peers
        lines += [f"connect={c}" for c in self.connect] or ["connect=127.0.0.1:1"]
        lines += list(self.extra)
        demi = "#89131 version\n" + "".join(d + "\n" for d in self.demi)
        # The daemon reads <datadir>/Espers.conf and then <datadir>/regtest/Espers.conf; if the
        # second one is missing it writes a default file with the MainNet addnode list.
        for d in (self.dir, net_dir):
            with open(os.path.join(d, "Espers.conf"), "w") as f:
                f.write("\n".join(lines) + "\n")
            with open(os.path.join(d, "Demi.conf"), "w") as f:
                f.write(demi)

    def start(self):
        self.write_conf()
        self.proc = subprocess.Popen([ESPERSD, "-regtest", f"-datadir={self.dir}"],
                                     stdout=subprocess.DEVNULL, stderr=subprocess.STDOUT)
        for _ in range(360):
            try:
                self.rpc("getblockcount")
                return self
            except Exception:
                if self.proc.poll() is not None:
                    raise RuntimeError(f"{self.name} exited during startup, see {self.dir}/debug.log")
                time.sleep(0.5)
        raise RuntimeError(f"{self.name}: RPC did not come up")

    def rpc(self, method, *params):
        req = urllib.request.Request(
            f"http://127.0.0.1:{self.rpcport}/",
            data=json.dumps({"method": method, "params": list(params), "id": 1}).encode(),
            headers={"Authorization": "Basic " + base64.b64encode(b"test:test").decode(),
                     "Content-Type": "application/json"})
        try:
            body = _OPENER.open(req, timeout=120).read()
        except urllib.error.HTTPError as e:
            body = e.read()
        reply = json.loads(body)
        if reply.get("error"):
            raise RuntimeError(f"{self.name} {method}: {reply['error']}")
        return reply["result"]

    def stop(self):
        if self.proc and self.proc.poll() is None:
            try:
                self.rpc("stop")
            except Exception:
                pass
            try:
                self.proc.wait(timeout=90)
            except subprocess.TimeoutExpired:
                self.proc.kill()
                self.proc.wait()
        self.proc = None

    def height(self):
        return self.rpc("getblockcount")

    def best(self):
        return self.rpc("getbestblockhash")

    def tip_flags(self):
        return self.rpc("getblock", self.best())["flags"]

    def peers(self):
        return len(self.rpc("getpeerinfo"))

    def log(self):
        path = os.path.join(self.dir, "debug.log")
        if not os.path.exists(path):
            return ""
        with open(path, errors="replace") as f:
            return f.read()


def wait_for(cond, timeout=60, step=0.5):
    end = time.time() + timeout
    while time.time() < end:
        if cond():
            return True
        time.sleep(step)
    return False


def stop_all():
    for n in _nodes:
        n.stop()


def reset():
    """Stop every node of this run and start from empty data directories."""
    stop_all()
    del _nodes[:]
    shutil.rmtree(ROOT, ignore_errors=True)
    os.makedirs(ROOT)


def clone(src, dst):
    """Copy a stopped node's data directory (chain and wallet) to a new node name."""
    shutil.copytree(os.path.join(ROOT, src), os.path.join(ROOT, dst))
    log = os.path.join(ROOT, dst, "debug.log")
    if os.path.exists(log):
        os.remove(log)


def mocktime(nodes, t):
    for n in nodes:
        n.rpc("setmocktime", int(t))
