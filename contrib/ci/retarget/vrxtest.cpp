// Regression test for the difficulty retarget (VRX, src/core/blockparams.cpp).
//
// Links the daemon's objects with this file in place of the daemon's main(),
// builds synthetic block-index chains in memory with MainNet parameters and
// prints the next proof-of-work and proof-of-stake target for each. The output
// is compared with expected.txt, so any change to a retarget result shows up.
// "THROW" means the code could not produce a target at all; on MainNet that
// stops every node from creating or accepting a block of that type.
//
// Build and run: contrib/ci/retarget/run.sh (after building the daemon).
#include "core/main.h"
#include "core/chainparams.h"
#include "core/blockparams.h"
#include "consensus/fork.h"
#include <cstdio>
#include <vector>
#include <string>
#include <random>

static std::vector<CBlockIndex*> chain;

static void Reset() { for (CBlockIndex* p : chain) delete p; chain.clear(); }

static void Add(int64_t nTime, bool fPoS, unsigned int nBits)
{
    CBlockIndex* p = new CBlockIndex();
    p->pprev = chain.empty() ? NULL : chain.back();
    p->nHeight = chain.empty() ? 1170000 : chain.back()->nHeight + 1;
    p->nTime = (unsigned int)nTime;
    p->nBits = nBits;
    if (fPoS) p->SetProofOfStake();
    chain.push_back(p);
}

static std::string Next(bool fPoS)
{
    pindexBest = chain.back();
    nBestHeight = pindexBest->nHeight;
    char buf[64];
    try {
        unsigned int n = GetNextTargetRequired(chain.back(), fPoS);
        snprintf(buf, sizeof(buf), "%08x", n);
    } catch (std::exception& e) {
        snprintf(buf, sizeof(buf), "THROW");
    }
    return buf;
}

static unsigned int BitsForDifficulty(double d)
{
    CBigNum bn(~uint256(0) >> 32);   // difficulty 1
    bn *= 1000000;
    bn /= (int64_t)(d * 1000000);
    return bn.GetCompact();
}

int main(int argc, char** argv)
{
    SelectParams(CChainParams::MAIN);
    unsigned int nLimit = Params().ProofOfWorkLimit().GetCompact();
    printf("limit %08x\n", nLimit);

    // --- Scenario: MainNet as it is now -------------------------------------
    // Old chain up to August 2024: alternating types, 5 minutes apart, last
    // proof-of-work block at difficulty 40.95. Then nine stake blocks from
    // 7 December 2026 with the given spacings.
    const int64_t tOld = 1723540000;  // 13 Aug 2024
    const int64_t tNew = 1796655000;  // 7 Dec 2026
    int patterns[][8] = {
        {215,215,215,215,215,215,215,215},
        {300,300,300,300,300,300,300,300},
        {400,250,600,300,230,500,350,280},
        {1500,1500,1500,1500,1500,1500,1500,1500},
        {215,215,215,215,215,215,215,3000},
        {215,230,215,230,215,230,215,230},
    };
    for (auto& pat : patterns) {
        Reset();
        int64_t t = tOld - 300 * 300;
        for (int i = 0; i < 300; i++, t += 300)
            Add(t, i % 4 != 0, i % 4 != 0 ? BitsForDifficulty(66.95) : BitsForDifficulty(40.95));
        t = tNew;
        Add(t, true, BitsForDifficulty(100.4));
        for (int g : pat) { t += g; Add(t, true, nLimit); }
        printf("mainnet-like gaps");
        for (int g : pat) printf(" %d", g);
        printf(" : PoW=%s PoS=%s\n", Next(false).c_str(), Next(true).c_str());
    }

    // --- Differential: random chains -----------------------------------------
    int nChains = argc > 1 ? atoi(argv[1]) : 2000;
    std::mt19937 rng(12345);
    int nThrow = 0;
    for (int c = 0; c < nChains; c++) {
        Reset();
        int64_t t = tNew - (int64_t)(rng() % 4000000);
        double dPoW = 0.0003 * (1 << (rng() % 20)), dPoS = 0.0003 * (1 << (rng() % 20));
        int nLen = 12 + rng() % 30;
        int nPoSBias = rng() % 101;             // share of stake blocks in this chain
        // Prefix with both block types, so each type has an earlier block with a parent
        for (int i = 0; i < 8; i++) { t += 300; Add(t, i % 2, BitsForDifficulty(i % 2 ? dPoS : dPoW)); }
        for (int i = 0; i < nLen; i++) {
            bool fPoS = (int)(rng() % 100) < nPoSBias;
            int r = rng() % 100, gap;
            if      (r < 30) gap = 210 + rng() % 30;       // fast
            else if (r < 60) gap = 240 + rng() % 220;      // around target
            else if (r < 80) gap = 450 + rng() % 900;      // slow
            else if (r < 95) gap = 1350 + rng() % 4000;    // very slow
            else             gap = 100000 + rng() % 70000000; // stall
            t += gap;
            if (fPoS) dPoS *= (0.5 + (rng() % 150) / 100.0); else dPoW *= (0.5 + (rng() % 150) / 100.0);
            if (dPoS < 0.00025) dPoS = 0.00025;
            if (dPoW < 0.00025) dPoW = 0.00025;
            Add(t, fPoS, BitsForDifficulty(fPoS ? dPoS : dPoW));
        }
        std::string a = Next(false), b = Next(true);
        if (a == "THROW" || b == "THROW") nThrow++;
        printf("%d %s %s\n", c, a.c_str(), b.c_str());
    }
    fprintf(stderr, "chains with an exception: %d of %d\n", nThrow, nChains);
    return 0;
}
