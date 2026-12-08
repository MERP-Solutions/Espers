Built-in CPU miner
==================

Espers is a hybrid chain: blocks are made by staking (proof-of-stake) or by
mining (proof-of-work, HMQ1725). The wallet and the daemon contain a small CPU
miner. It is off by default.

It exists to keep the chain moving without separate mining software, for
example when no wallet has coins that are able to stake: staked coins are
locked for 90 blocks, so a chain with a single staker stops as soon as all of
that wallet's coins are locked.

Using it
--------

In the wallet's debug console, or with the daemon on the command line:

    setgenerate true        start with one CPU thread
    setgenerate true 4      start with four threads (-1 = all cores)
    setgenerate false       stop
    getmininginfo           "generate", "genproclimit" and "hashespersec" show the state

To start it together with the wallet, put this in `Espers.conf`:

    gen=1
    genproclimit=2

What it does
------------

- It only works while the wallet has at least one connection and is not behind
  its peers.
- It waits until five minutes (the target block spacing) after the last block
  before it starts on the next one. Blocks that come sooner than that raise the
  difficulty, up to doubling it per block, and the network rejects anything
  closer than 210 seconds. Mining at the target spacing keeps the difficulty
  at a level a CPU can follow.
- A found block goes the same way as a block from external mining software
  (`getwork`, `getblocktemplate`).
- The reward (500 ESP plus fees) is paid to a new address of the wallet that
  mined the block. Like any mined or staked coins it can be spent after 90
  blocks.
- `debug.log` shows lines starting with `PoW miner :`, including the difficulty
  it is searching at.

Expect roughly 20,000 to 30,000 hashes per second per thread. At the minimum
difficulty (0.00024414) a block takes about a million hashes: well under a
minute on one thread. This miner is not built to compete with optimised mining
software; when the proof-of-work difficulty is high, leave it off.

After a long stop
-----------------

When the last proof-of-work block is more than about 21 minutes older than the
best block and its difficulty was 1 or higher, the next proof-of-work block is
allowed at the minimum difficulty. That is what makes a restart with a CPU
possible. The same rule exists for proof-of-stake.

Before v0.9.0.0 that reset could fail with a division by zero
(`CBigNum::operator/ : BN_div failed` in `debug.log`), which made mining
impossible after a pause. Mined blocks made right after such a pause are only
understood by v0.9.0.0 and later.

Testing
-------

`contrib/ci/functional/test_cpu_miner.py` runs the miner on a private regtest
network: on and off, block spacing, relay to a peer, payout, the `-gen`
option and shutdown.
