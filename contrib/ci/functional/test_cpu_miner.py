#!/usr/bin/env python3
"""Functional test: the built-in proof-of-work miner (setgenerate / -gen).

Run from the repository root after building the daemon:

    ESPERSD=src/Espersd python3 contrib/ci/functional/test_cpu_miner.py

Everything runs on private regtest nodes on localhost and takes about two minutes.

  1  The miner is off unless asked for.
  2  setgenerate true mines proof-of-work blocks that pay this wallet and reach the peer.
  3  It waits for the target block spacing instead of mining as fast as it can.
  4  setgenerate false stops it.
  5  -gen=1 in the configuration starts it, and a node without connections does not mine.
"""
import sys
import time

from harness import Node, mocktime, reset, stop_all, wait_for

results = []
TARGET = 300      # target block spacing: the miner does not start on a block before this


def check(name, ok, detail=""):
    results.append((name, ok))
    print(("PASS  " if ok else "FAIL  ") + name + ("  | " + detail if detail and not ok else ""), flush=True)


def block_at(node, height):
    return node.rpc("getblock", node.rpc("getblockhash", height))


def past_download_grace(nodes, t):
    """A node counts as still downloading for 15 seconds after it first looks at an old best
    block (here: genesis). The test clock stands still, so move it past that."""
    time.sleep(7)
    t += 20
    mocktime(nodes, t)
    return t


def test_setgenerate():
    reset()
    b = Node("b", 2).start()
    a = Node("a", 1, connect=[f"127.0.0.1:{b.port}"]).start()
    nodes = [a, b]
    wait_for(lambda: a.peers() >= 1 and b.peers() >= 1, 30)
    t = int(time.time())
    mocktime(nodes, t)

    info = a.rpc("getmininginfo")
    check("miner is off by default", a.rpc("getgenerate") is False and info["generate"] is False, str(info))
    time.sleep(8)
    check("nothing is mined while it is off", a.height() == 0, f"height={a.height()}")

    a.rpc("setgenerate", True, 2)
    info = a.rpc("getmininginfo")
    check("setgenerate true turns it on with the requested threads",
          a.rpc("getgenerate") is True and info["generate"] is True and info["genproclimit"] == 2, str(info))
    t = past_download_grace(nodes, t)
    ok = wait_for(lambda: a.height() == 1, 30)
    check("a block is mined and accepted locally", ok, f"height={a.height()}")
    ok = wait_for(lambda: b.height() == 1 and b.best() == a.best(), 20)
    check("the mined block reaches the peer", ok, f"a={a.height()} b={b.height()}")
    blk = block_at(a, 1)
    check("the block is proof-of-work", "proof-of-work" in blk["flags"], blk["flags"])
    mine = [tx for tx in a.rpc("listtransactions", "*", 10) if tx.get("category") in ("immature", "generate")]
    theirs = [tx for tx in b.rpc("listtransactions", "*", 10) if tx.get("category") in ("immature", "generate")]
    check("the reward is paid to the mining wallet only", len(mine) == 1 and not theirs, f"a={mine} b={theirs}")

    # Too early for the next block: the clock is short of the target spacing
    t += TARGET - 60
    mocktime(nodes, t)
    time.sleep(12)
    check("no block before the target spacing has passed", a.height() == 1, f"height={a.height()}")
    t += 70
    mocktime(nodes, t)
    ok = wait_for(lambda: a.height() == 2, 30)
    check("the next block comes once the target spacing has passed", ok, f"height={a.height()}")

    for want in range(3, 8):
        t += TARGET + 10
        mocktime(nodes, t)
        if not wait_for(lambda: a.height() >= want, 30):
            break
        time.sleep(1)
    ok = wait_for(lambda: b.height() == 7 and b.best() == a.best(), 20)
    check("a run of blocks is mined one per spacing and the peer follows", a.height() == 7 and ok,
          f"a={a.height()} b={b.height()}")
    times = [block_at(a, h)["time"] for h in range(1, 8)]
    gaps = [y - x for x, y in zip(times, times[1:])]
    check("every block is at least the target spacing after the one before it", min(gaps) >= TARGET, str(gaps))

    a.rpc("setgenerate", False)
    check("setgenerate false turns it off", a.rpc("getgenerate") is False)
    time.sleep(3)
    t += TARGET + 10
    mocktime(nodes, t)
    time.sleep(12)
    check("nothing is mined after it is turned off", a.height() == 7, f"height={a.height()}")
    return t


def test_gen_option():
    reset()
    lone = Node("lone", 3, extra=("gen=1", "genproclimit=1")).start()
    t = int(time.time())
    mocktime([lone], t)
    t = past_download_grace([lone], t)
    time.sleep(8)
    check("-gen=1 starts the miner", lone.rpc("getgenerate") is True)
    check("a node without connections does not mine", lone.height() == 0, f"height={lone.height()}")
    peer = Node("peer", 4, connect=[f"127.0.0.1:{lone.port}"]).start()
    mocktime([lone, peer], t)
    wait_for(lambda: lone.peers() >= 1, 30)
    t = past_download_grace([lone, peer], t)
    ok = wait_for(lambda: lone.height() >= 1, 40)
    check("it starts mining once a peer is connected", ok, f"height={lone.height()}")
    ok = wait_for(lambda: peer.height() >= 1 and peer.best() == lone.best(), 20)
    check("and the peer receives the block", ok, f"lone={lone.height()} peer={peer.height()}")
    start = time.time()
    lone.stop()
    check("the node shuts down cleanly while the miner is on", time.time() - start < 60,
          f"{time.time() - start:.0f}s")


def main():
    try:
        test_setgenerate()
        test_gen_option()
    finally:
        stop_all()
    failed = [name for name, ok in results if not ok]
    print(f"\n{len(results) - len(failed)}/{len(results)} checks passed")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
