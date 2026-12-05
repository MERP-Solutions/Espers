#!/usr/bin/env python3
"""Functional tests: the network must keep working when no Demi-node is reachable.

Run from the repository root after building the daemon:

    ESPERSD=src/Espersd python3 contrib/ci/functional/test_network_recovery.py

Everything runs on private regtest nodes on localhost. Takes about 15 minutes,
mostly because the stake thread sleeps in whole minutes.

  1  A found block is accepted locally and relayed when Demi-nodes are disabled.
  2  Same when Demi-nodes are enabled but none of the registered ones is reachable,
     and a late joiner in that situation still syncs from an ordinary peer.
  3  With a registered Demi-node connected the original behaviour is kept: the block
     goes to the Demi-node only and comes back through normal relay.
  4  A node on a higher branch with less chain trust switches to the better branch
     (reverse reorganize) when there is no Demi-node to authorize it.
  5  Staking resumes after the whole network stalled for longer than the 8 hour sync
     window; with -stallrecovery=0 it does not.
"""
import sys
import time

from harness import Node, clone, mocktime, reset, stop_all, wait_for

results = []
SPACING = 210     # minimum block spacing accepted for new blocks
CHAIN = 5010      # rolling checkpoints (needed by any reorganize) start at height 5000


def check(name, ok, detail=""):
    results.append((name, ok))
    print(("PASS  " if ok else "FAIL  ") + name + ("  | " + detail if detail and not ok else ""), flush=True)


def generate(node, nodes, clock):
    clock["t"] += 300
    mocktime(nodes, clock["t"])
    return node.rpc("generate")


def stake_until(staker, nodes, t, want_height, real_timeout):
    """Stake timestamps are searched forward in time: nudge the clock until a block appears."""
    end = time.time() + real_timeout
    while time.time() < end and staker.height() < want_height:
        t += 32
        mocktime(nodes, t)
        time.sleep(3)
    return t


def test_relay(deminodes, label):
    reset()
    dead = ["127.0.0.1:1"] if deminodes else []
    b = Node("b", 2, deminodes=deminodes, demi=dead).start()
    a = Node("a", 1, deminodes=deminodes, demi=dead, connect=[f"127.0.0.1:{b.port}"]).start()
    nodes = [a, b]
    wait_for(lambda: a.peers() >= 1 and b.peers() >= 1, 30)
    clock = {"t": int(time.time())}
    r = generate(a, nodes, clock)
    ok = wait_for(lambda: b.height() == 1, 20)
    check(f"{label}: found block is accepted locally and relayed", r["submitted"] and r["height"] == 1 and ok,
          f"{r} b={b.height()}")
    generate(b, nodes, clock)
    ok = wait_for(lambda: a.height() == 2 and a.best() == b.best(), 20)
    check(f"{label}: a block from the other node propagates back", ok, f"a={a.height()} b={b.height()}")
    return a, b, nodes, clock


def test_demi_unreachable():
    a, b, nodes, clock = test_relay(1, "Demi-nodes enabled but unreachable")
    for _ in range(2):
        generate(a, nodes, clock)
    # Set the clock before connecting: blocks dated ahead of the wall clock would be
    # rejected as "too far in the future" and not asked for again.
    late = Node("late", 3, deminodes=1, demi=["127.0.0.1:1"]).start()
    mocktime([late], clock["t"])
    late.rpc("addnode", f"127.0.0.1:{a.port}", "onetry")
    ok = wait_for(lambda: late.height() == 4, 40)
    check("Demi-nodes enabled but unreachable: late joiner syncs from an ordinary peer", ok, f"late={late.height()}")


def test_demi_connected():
    reset()
    b = Node("b", 2, deminodes=0).start()
    a = Node("a", 1, deminodes=1, demi=[f"127.0.0.1:{b.port}"], connect=[f"127.0.0.1:{b.port}"]).start()
    c = Node("c", 3, deminodes=0, connect=[f"127.0.0.1:{b.port}", f"127.0.0.1:{a.port}"]).start()
    nodes = [a, b, c]
    wait_for(lambda: all(n.peers() >= 2 for n in nodes), 40)
    clock = {"t": int(time.time())}
    r = generate(a, nodes, clock)
    ok = wait_for(lambda: all(n.height() == 1 for n in nodes), 30)
    check("Demi-node connected: block goes to the Demi-node and is not accepted locally first",
          ok and r["submitted"] and r["height"] == 0 and "Relayed Block" in a.log()
          and "no Demi-node available" not in a.log(), f"{r} heights={[n.height() for n in nodes]}")
    generate(b, nodes, clock)
    ok = wait_for(lambda: all(n.height() == 2 for n in nodes) and a.best() == b.best() == c.best(), 30)
    check("Demi-node connected: the network keeps moving", ok, f"heights={[n.height() for n in nodes]}")


def build_chain():
    reset()
    a = Node("a", 1, staking=0).start()
    # End the chain about a day in the past: nodes started on it see a stale best block and
    # do not stake before the test has set their clock.
    t = int(time.time()) - (CHAIN + 400) * SPACING
    for _ in range(CHAIN):
        t += SPACING
        a.rpc("setmocktime", t)
        if not a.rpc("generate")["submitted"]:
            break
    check(f"a lone node builds a chain of {CHAIN} blocks", a.height() == CHAIN, f"height={a.height()}")
    a.stop()
    clone("a", "b")
    clone("a", "c")
    return t


def test_reverse_reorganize(tip_time):
    # B (peer: C) stakes one proof-of-stake block; proof-of-stake carries far more chain trust here
    c = Node("c", 3, staking=0).start()
    b = Node("b", 2, staking=1, connect=[f"127.0.0.1:{c.port}"]).start()
    wait_for(lambda: b.peers() >= 1, 30)
    t = tip_time + 300
    mocktime([b, c], t)
    t = stake_until(b, [b, c], t, CHAIN + 1, 300)
    ok = wait_for(lambda: c.height() == CHAIN + 1, 20)
    check("setup: a proof-of-stake block is staked and relayed",
          ok and b.height() == CHAIN + 1 and b.tip_flags().startswith("proof-of-stake"), f"b={b.height()} c={c.height()}")
    pos_tip = b.best()
    b.stop()
    c.stop()

    # A, isolated, mines two proof-of-work blocks: higher chain, less trust
    a = Node("a", 1, staking=0).start()
    for _ in range(2):
        t += SPACING
        a.rpc("setmocktime", t)
        a.rpc("generate")
    check("setup: the other branch is two proof-of-work blocks long", a.height() == CHAIN + 2, f"a={a.height()}")
    a.stop()

    b = Node("b", 2, staking=0).start()
    a = Node("a", 1, staking=0, connect=[f"127.0.0.1:{b.port}"]).start()
    mocktime([a, b], t + 5)
    ok = wait_for(lambda: a.best() == pos_tip, 90)
    check("node on the higher but weaker branch reorganizes to the branch with more chain trust",
          ok and a.height() == CHAIN + 1 and "Authorized a Peer reverse-reorganize" in a.log(),
          f"a={a.height()} on_better_branch={a.best() == pos_tip}")
    check("the node on the better branch stays on it", b.best() == pos_tip)
    a.stop()
    b.stop()


def stall_run(extra):
    c = Node("c", 3, staking=0).start()
    b = Node("b", 2, staking=1, connect=[f"127.0.0.1:{c.port}"], extra=extra)
    mark = len(b.log())                 # only look at what this run logs
    b.start()
    wait_for(lambda: b.peers() >= 1, 30)
    # The best block is now far more than 8 hours old for everybody. The clock is set ahead of
    # the wall clock on purpose: IsInitialBlockDownload() remembers the real time of its first
    # call, and a mock clock earlier than that looks like "still syncing".
    t = int(time.time()) + 9 * 3600
    mocktime([b, c], t)
    h0 = b.height()
    seen = wait_for(lambda: "network looks stalled" in b.log()[mark:], 200, 5)
    early = b.height() != h0
    t += 11 * 60                        # the stall has now lasted longer than the confirmation time
    mocktime([b, c], t)
    wait_for(lambda: "stall recovery, staking" in b.log()[mark:], 200, 5)
    stake_until(b, [b, c], t, h0 + 1, 200)
    followed = wait_for(lambda: c.height() == b.height(), 20)
    out = dict(seen=seen, early=early, staked=b.height() == h0 + 1, followed=followed, flags=b.tip_flags())
    b.stop()
    c.stop()
    return out


def test_stall_recovery():
    r = stall_run([])
    check("stake thread recognises a stalled network and waits before acting", r["seen"] and not r["early"], str(r))
    check("staking resumes on the stale best block and the peer follows",
          r["staked"] and r["followed"] and r["flags"].startswith("proof-of-stake"), str(r))
    r = stall_run(["stallrecovery=0"])
    check("with -stallrecovery=0 nothing is staked on a stale best block", not r["seen"] and not r["staked"], str(r))


def main():
    try:
        test_relay(0, "Demi-nodes disabled")
        test_demi_unreachable()
        test_demi_connected()
        tip_time = build_chain()
        test_reverse_reorganize(tip_time)
        test_stall_recovery()
    finally:
        stop_all()
    failed = [name for name, ok in results if not ok]
    print(f"\n{len(results) - len(failed)}/{len(results)} checks passed")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
