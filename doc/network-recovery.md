Espers network recovery
=======================

### Navigation of these documents
- [Back to General Readme](../README.md)

This note explains why an Espers network without its original Demi-nodes stops,
what the community build changes about that, and how to bring the chain back.
It is based on a review of the v0.8.9.1 source, not on observation of the live
network.


Why the network stops without Demi-nodes
----------------------------------------

Demi-nodes are a fixed list of trusted nodes (`Demi.conf`, nine addresses in
v0.8.9.1). In v0.8.9.1 they are a single point of failure in four places:

1. **Block hand-off.** A wallet that mines or stakes a block does not add it to
   its own chain. It sends the block to connected Demi-nodes only
   (`NewBlockRelay`). With no Demi-node connected, or with `deminodes=0`, every
   found block is dropped with "block relay failed".
2. **Sync.** With `deminodes=1` a wallet only downloads blocks from a
   registered Demi-node (`SyncSelectStart`). With none reachable it never syncs.
3. **Choosing between branches.** Only a block relayed by a Demi-node may move
   a wallet to a branch that is not higher than its own, or more than one block
   higher (`Reorganize`). Proof-of-work and proof-of-stake blocks carry
   different amounts of chain trust, so this happens regularly. Without a
   Demi-node such a wallet stays on the losing branch for good.
4. **Staking after a pause.** The stake thread refuses to stake when the best
   block is older than 8 hours. v0.8.9.0 added a one-off exception for block
   1178164 to restart the chain once; any later pause of more than 8 hours
   stops proof-of-stake again.

Proof-of-work through `getwork`/`getblocktemplate` is not affected by point 4,
but it is by point 1.

Nothing in these four points is a block validity rule. They decide what a
wallet does with valid blocks, so they can be changed without a hard fork.


What the community build changes
--------------------------------

While a registered Demi-node is connected, behaviour is unchanged. When the
Demi-node system is disabled (`deminodes=0`) or none of the registered
Demi-nodes is connected:

- a found block is validated and accepted locally and announced to all peers;
- the wallet syncs from ordinary peers;
- the branch with the most chain trust wins, also when it is not the higher
  one. The rolling checkpoint still applies: a branch that forks off more than
  about 120 blocks back is rejected.

Independently of Demi-nodes:

- the stake thread stakes on an old best block again once the network has
  looked stalled for 10 minutes. Stalled means: this wallet is past its initial
  download, has at least one peer, and no connected peer reported a longer
  chain. `stallrecovery=0` restores the old behaviour.

Wallets running v0.8.9.1 accept blocks produced this way; block validity rules
and the protocol version are unchanged.


Joining the running network
---------------------------

The chain was restarted on 7 December 2026. To join it, install the community
build and put these two lines in `Espers.conf` (remove older `addnode=` lines,
their addresses no longer answer):

```
deminodes=0
addnode=espers.merp.nl:22448
```

New installations get this by default, and the same host is the wallet's DNS
seed, so a wallet that has too few peers looks it up by itself.

The section below is the procedure for the case that the chain has stopped
again and no node is producing blocks.


Restarting the chain
--------------------

You need at least two nodes that can reach each other, and one of them must
have the block chain up to the last block (an old wallet data directory is
enough).

1. Back up `wallet.dat` on every machine.
2. Install the community build on both nodes.
3. In `Espers.conf` set `deminodes=0`, remove the old `addnode=` lines and add
   an `addnode=` line for the other node. Open TCP port 22448 on at least one
   of them.
4. Start both and wait until `getinfo` shows a connection and the same block
   height on both.
5. Produce a block, either way:
   - **Proof-of-stake:** unlock a wallet that holds mature coins. About ten
     minutes after the wallets have agreed that the network is stalled the
     stake thread starts; `debug.log` shows "stall recovery".
   - **Proof-of-work:** point an HMQ1725 miner at the wallet's `getwork` /
     `getblocktemplate` RPC.
6. When the height increases on both nodes the chain is moving. Publish the
   address of the reachable node so that others can `addnode` it.

How hard the first block is depends on the difficulty stored in the last blocks
of the chain, which this review could not look at. The retarget (VRX) resets
the difficulty of a block type to the minimum when the last block of that type
is more than about 20 minutes older than the best block and its difficulty was
1 or higher; below 1 it is already low and is left to the normal retarget. So
in a chain that ended on a run of one type, the other type is normally cheap.

If you would rather keep the Demi-node model, run your own: list the addresses
of your trusted nodes in `Demi.conf` (same list on every wallet), or add them
at run time with `registerdeminode`, and keep `deminodes=1`.


What has and has not been tested
--------------------------------

`contrib/ci/functional/test_network_recovery.py` runs on a private regtest
network and covers block hand-off with and without a reachable Demi-node, sync
from ordinary peers, the switch to a branch with more chain trust, and stall
recovery for staking. Before the changes, the same scenarios showed the
failures listed above.

Not tested:

- anything on MainNet, including how the changed and the unchanged wallets
  behave together on the real chain;
- the difficulty retarget at MainNet heights (regtest stays below the heights
  where Velocity and VRX start);
- the Qt wallet beyond compiling it.

Treat the first MainNet restart as an experiment: two or three operators who
talk to each other, backups made, small amounts.


Known issues that were left alone
---------------------------------

- `-demimaxdepth` and `-demireorgtype` have no effect. The variables they set
  are declared `static` in a header, so each source file has its own copy and
  the code that reads them never sees the configured value. Fixing this changes
  the reorganize depth for every wallet that has `demimaxdepth=200` in its
  configuration (the default file has it), so it needs its own decision.
- `FutureDrift()` passes a block height to `IsProtocolV3()`, which expects a
  timestamp. The 10 minute drift is therefore always used. This is a validity
  rule; changing it would be a fork.
- A wallet whose only peer is a Demi-node never receives its own block back
  from it and waits on an orphan until another peer supplies it.
- Without Demi-nodes the chain is protected only by its own proof-of-work and
  stake, like any small coin. With little hash power and few stakers a
  majority attack is cheap.
- The alert key and the (unused) spork key belong to the original developer.
- The newest hard-coded checkpoint is block 1134000.
