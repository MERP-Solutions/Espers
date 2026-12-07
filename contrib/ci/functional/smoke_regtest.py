#!/usr/bin/env python3
"""Quick end-to-end check of a daemon binary on a private regtest chain.

    ESPERSD=src/Espersd python3 contrib/ci/functional/smoke_regtest.py

Starts one node, mines a few blocks, restarts it and checks that the wallet
and block databases come back intact. Takes under a minute; used for
platforms where the full functional tests are not run.
"""
import sys
import time

from harness import Node, reset, stop_all

BLOCKS = 5


def main():
    reset()
    node = Node("smoke", 1, staking=0).start()
    try:
        t = int(time.time())
        for _ in range(BLOCKS):
            t += 300
            node.rpc("setmocktime", t)
            result = node.rpc("generate")
            if not result["submitted"]:
                print("FAIL  block was not accepted:", result)
                return 1
        tip = node.best()
        address = node.rpc("getnewaddress")
        print(f"mined {node.height()} blocks, tip {tip}")

        node.stop()
        node.start()
        ok = (node.height() == BLOCKS and node.best() == tip
              and node.rpc("validateaddress", address).get("ismine") is True)
        print(("PASS" if ok else "FAIL") + "  chain and wallet survive a restart"
              + f" (height {node.height()}, key in wallet: {node.rpc('validateaddress', address).get('ismine')})")
        return 0 if ok else 1
    finally:
        stop_all()


if __name__ == "__main__":
    sys.exit(main())
