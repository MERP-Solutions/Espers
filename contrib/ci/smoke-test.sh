#!/usr/bin/env bash
# Smoke test for a freshly built Espersd.
#
# Starts the daemon offline in a throwaway data directory, waits for the RPC
# interface, checks that it reports the genesis chain state and shuts it down.
# It never connects to the network and never touches ~/.ESP.
#
# Usage: contrib/ci/smoke-test.sh path/to/Espersd [expected-bdb-version]
#   expected-bdb-version  optional, e.g. "6.2.32": fail if the binary was
#                         linked against a different Berkeley DB (wallet.dat
#                         files are not portable between BDB versions).
set -euo pipefail

BIN="${1:?usage: smoke-test.sh path/to/Espersd [expected-bdb-version]}"
EXPECT_BDB="${2:-}"
BIN="$(cd "$(dirname "$BIN")" && pwd)/$(basename "$BIN")"

if [ -n "$EXPECT_BDB" ]; then
    # Read the whole strings output before matching: an early-exiting grep
    # would break the pipe and trip "set -o pipefail".
    FOUND_BDB="$(strings -a "$BIN" | grep -o 'Berkeley DB [0-9][0-9.]*:' | sort -u | head -n 1 || true)"
    if [ "$FOUND_BDB" != "Berkeley DB ${EXPECT_BDB}:" ]; then
        echo "FAIL: binary is not linked against Berkeley DB ${EXPECT_BDB} (found: ${FOUND_BDB:-none})" >&2
        exit 1
    fi
    echo "ok: linked against Berkeley DB ${EXPECT_BDB}"
fi

HELP="$("$BIN" --help 2>&1 || true)"
echo "${HELP%%$'\n'*}"
case "$HELP" in
    "Espers version "*) ;;
    *) echo "FAIL: binary does not start" >&2; exit 1 ;;
esac

DATADIR="$(mktemp -d)"
RPCPORT=22999
cleanup() {
    "$BIN" -datadir="$DATADIR" -rpcport="$RPCPORT" stop >/dev/null 2>&1 || true
    if [ -n "${PID:-}" ]; then
        for _ in $(seq 1 30); do kill -0 "$PID" 2>/dev/null || break; sleep 1; done
        kill -9 "$PID" 2>/dev/null || true
    fi
    rm -rf "$DATADIR"
}
trap cleanup EXIT

# Offline: no listening socket, no outgoing connections, no Demi-node lookups.
cat > "$DATADIR/Espers.conf" <<EOF
rpcuser=smoketest
rpcpassword=$(head -c 24 /dev/urandom | od -An -tx1 | tr -d ' \n')
rpcport=$RPCPORT
rpcallowip=127.0.0.1
listen=0
connect=0
dnsseed=0
upnp=0
deminodes=0
EOF

"$BIN" -datadir="$DATADIR" -printtoconsole > "$DATADIR/console.log" 2>&1 &
PID=$!

INFO=""
for _ in $(seq 1 120); do
    if ! kill -0 "$PID" 2>/dev/null; then
        echo "FAIL: daemon exited during startup" >&2
        tail -n 40 "$DATADIR/console.log" >&2
        exit 1
    fi
    if INFO="$("$BIN" -datadir="$DATADIR" -rpcport="$RPCPORT" getinfo 2>/dev/null)"; then
        break
    fi
    INFO=""
    sleep 1
done

if [ -z "$INFO" ]; then
    echo "FAIL: RPC did not come up within 120s" >&2
    tail -n 40 "$DATADIR/console.log" >&2
    exit 1
fi

echo "$INFO"
echo "$INFO" | grep -q '"blocks" : 0'      || { echo "FAIL: unexpected block height" >&2; exit 1; }
echo "$INFO" | grep -q '"testnet" : false' || { echo "FAIL: not on mainnet params" >&2; exit 1; }

GENESIS="$("$BIN" -datadir="$DATADIR" -rpcport="$RPCPORT" getblockhash 0)"
echo "genesis: $GENESIS"
[ "$GENESIS" = "000008d508d6e6577991a2f65fd974aea83c0644e6a0e1a3db047488e04398a3" ] \
    || { echo "FAIL: unexpected genesis hash" >&2; exit 1; }

echo "ok: smoke test passed"
