// Copyright (c) 2009-2010 Satoshi Nakamoto
// Copyright (c) 2009-2012 The Bitcoin developers
// Copyright (c) 2013 The NovaCoin developers
// Copyright (c) 2016-2025 The CryptoCoderz Team / Espers
// Distributed under the MIT/X11 software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include "core/blockparams.h"
#include "database/txdb.h"
#include "miner.h"

#include <memory>
#include "kernel.h"
#include "xnode/xnodemngr.h"
#include "xnode/xnodereward.h"

using namespace std;

//////////////////////////////////////////////////////////////////////////////
//
// BitcoinMiner
//

extern unsigned int nMinerSleep;

int static FormatHashBlocks(void* pbuffer, unsigned int len)
{
    unsigned char* pdata = (unsigned char*)pbuffer;
    unsigned int blocks = 1 + ((len + 8) / 64);
    unsigned char* pend = pdata + 64 * blocks;
    memset(pdata + len, 0, 64 * blocks - len);
    pdata[len] = 0x80;
    unsigned int bits = len * 8;
    pend[-1] = (bits >> 0) & 0xff;
    pend[-2] = (bits >> 8) & 0xff;
    pend[-3] = (bits >> 16) & 0xff;
    pend[-4] = (bits >> 24) & 0xff;
    return blocks;
}

static const unsigned int pSHA256InitState[8] =
{0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};

void SHA256Transform(void* pstate, void* pinput, const void* pinit)
{
    SHA256_CTX ctx;
    unsigned char data[64];

    SHA256_Init(&ctx);

    for (int i = 0; i < 16; i++)
        ((uint32_t*)data)[i] = ByteReverse(((uint32_t*)pinput)[i]);

    for (int i = 0; i < 8; i++)
        ctx.h[i] = ((uint32_t*)pinit)[i];

    SHA256_Update(&ctx, data, sizeof(data));
    for (int i = 0; i < 8; i++)
        ((uint32_t*)pstate)[i] = ctx.h[i];
}

// Some explaining would be appreciated
class COrphan
{
public:
    CTransaction* ptx;
    set<uint256> setDependsOn;
    double dPriority;
    double dFeePerKb;

    COrphan(CTransaction* ptxIn)
    {
        ptx = ptxIn;
        dPriority = dFeePerKb = 0;
    }
};

uint64_t nLastBlockTx = 0;
uint64_t nLastBlockSize = 0;
int64_t nLastCoinStakeSearchInterval = 0;
int nSubmitHeight = 0;
 
// We want to sort transactions by priority and fee, so:
typedef boost::tuple<double, double, CTransaction*> TxPriority;
class TxPriorityCompare
{
    bool byFee;
public:
    TxPriorityCompare(bool _byFee) : byFee(_byFee) { }
    bool operator()(const TxPriority& a, const TxPriority& b)
    {
        if (byFee)
        {
            if (a.get<1>() == b.get<1>())
                return a.get<0>() < b.get<0>();
            return a.get<1>() < b.get<1>();
        }
        else
        {
            if (a.get<0>() == b.get<0>())
                return a.get<1>() < b.get<1>();
            return a.get<0>() < b.get<0>();
        }
    }
};

// CreateNewBlock: create new block (without proof-of-work/proof-of-stake)
CBlock* CreateNewBlock(CReserveKey& reservekey, bool fProofOfStake, int64_t* pFees)
{
    // Set self as network peer sending block
    GetRelayPeerAddr = "127.0.0.1";

    // Create new block
#ifdef WIN32
    // Windows
    //
    // We assume we are using MINGW with GCC version greater than 6.3.0
    unique_ptr<CBlock> pblock(new CBlock());
#else
    // Linux / Mac_OS
    //
    // We ensure we are using GCC version greater than 6.3.0
    // Otherwise default to legacy compatibility
    #ifdef __GNUC__
        #define GCC_VERSION (__GNUC__ * 10000 \
                            + __GNUC_MINOR__ * 100 \
                            + __GNUC_PATCHLEVEL__)

        /* Test for GCC > 6.3.0 */
        #if GCC_VERSION > 60300
            unique_ptr<CBlock> pblock(new CBlock());
        #else
            auto_ptr<CBlock> pblock(new CBlock());
        #endif
    #endif
#endif

    if (!pblock.get()) {
        return NULL;
    }

    CBlockIndex* pindexPrev = pindexBest;
    int nHeight = pindexPrev->nHeight + 1;

    // Create coinbase tx
    CTransaction txNew;
    txNew.vin.resize(1);
    txNew.vin[0].prevout.SetNull();
    txNew.vout.resize(1);

    if (!fProofOfStake) {
        CPubKey pubkey;
        if (!reservekey.GetReservedKey(pubkey)) {
            return NULL;
        }
        txNew.vout[0].scriptPubKey.SetDestination(pubkey.GetID());
    } else {
        // Height first in coinbase required for block.version=2
        txNew.vin[0].scriptSig = (CScript() << nHeight) + COINBASE_FLAGS;
        assert(txNew.vin[0].scriptSig.size() <= 100);
        txNew.vout[0].SetEmpty();
    }

    // Add our coinbase tx as first transaction
    pblock->vtx.push_back(txNew);

    // Largest block you're willing to create:
    unsigned int nBlockMaxSize = GetArg("-blockmaxsize", MAX_BLOCK_SIZE_GEN/2);
    // Limit to betweeen 1K and MAX_BLOCK_SIZE-1K for sanity:
    nBlockMaxSize = std::max((unsigned int)1000, std::min((unsigned int)(MAX_BLOCK_SIZE-1000), nBlockMaxSize));

    // How much of the block should be dedicated to high-priority transactions,
    // included regardless of the fees they pay
    unsigned int nBlockPrioritySize = GetArg("-blockprioritysize", 27000);
    nBlockPrioritySize = std::min(nBlockMaxSize, nBlockPrioritySize);

    // Minimum block size you want to create; block will be filled with free transactions
    // until there are no more or the block reaches this size:
    unsigned int nBlockMinSize = GetArg("-blockminsize", 0);
    nBlockMinSize = std::min(nBlockMaxSize, nBlockMinSize);

    // Fee-per-kilobyte amount considered the same as "free"
    // Be careful setting this: if you set it to zero then
    // a transaction spammer can cheaply fill blocks using
    // 1-satoshi-fee transactions. It should be set above the real
    // cost to you of processing a transaction.
    int64_t nMinTxFee = MIN_TX_FEE;
    if (mapArgs.count("-mintxfee")) {
        ParseMoney(mapArgs["-mintxfee"], nMinTxFee);
    }

    pblock->nBits = GetNextTargetRequired(pindexPrev, fProofOfStake);

    // Collect memory pool transactions into the block
    int64_t nFees = 0;
    {
        LOCK2(cs_main, mempool.cs);
        CTxDB txdb("r");

        // Priority order to process transactions
        list<COrphan> vOrphan; // list memory doesn't move
        map<uint256, vector<COrphan*> > mapDependers;

        // This vector will be sorted into a priority queue:
        vector<TxPriority> vecPriority;
        vecPriority.reserve(mempool.mapTx.size());
        for (map<uint256, CTransaction>::iterator mi = mempool.mapTx.begin(); mi != mempool.mapTx.end(); ++mi)
        {
            CTransaction& tx = (*mi).second;
            if (tx.IsCoinBase() || tx.IsCoinStake() || !IsFinalTx(tx, nHeight))
                continue;

            COrphan* porphan = NULL;
            double dPriority = 0;
            int64_t nTotalIn = 0;
            bool fMissingInputs = false;
            BOOST_FOREACH(const CTxIn& txin, tx.vin)
            {
                // Read prev transaction
                CTransaction txPrev;
                CTxIndex txindex;
                if (!txPrev.ReadFromDisk(txdb, txin.prevout, txindex))
                {
                    // This should never happen; all transactions in the memory
                    // pool should connect to either transactions in the chain
                    // or other transactions in the memory pool.
                    if (!mempool.mapTx.count(txin.prevout.hash))
                    {
                        LogPrintf("ERROR: mempool transaction missing input\n");
                        if (fDebug) assert("mempool transaction missing input" == 0);
                        fMissingInputs = true;
                        if (porphan)
                            vOrphan.pop_back();
                        break;
                    }

                    // Has to wait for dependencies
                    if (!porphan)
                    {
                        // Use list for automatic deletion
                        vOrphan.push_back(COrphan(&tx));
                        porphan = &vOrphan.back();
                    }
                    mapDependers[txin.prevout.hash].push_back(porphan);
                    porphan->setDependsOn.insert(txin.prevout.hash);
                    nTotalIn += mempool.mapTx[txin.prevout.hash].vout[txin.prevout.n].nValue;
                    continue;
                }
                int64_t nValueIn = txPrev.vout[txin.prevout.n].nValue;
                nTotalIn += nValueIn;

                int nConf = txindex.GetDepthInMainChain();
                dPriority += (double)nValueIn * nConf;
            }
            if (fMissingInputs) continue;

            // Priority is sum(valuein * age) / txsize
            unsigned int nTxSize = ::GetSerializeSize(tx, SER_NETWORK, PROTOCOL_VERSION);
            dPriority /= nTxSize;

            // This is a more accurate fee-per-kilobyte than is used by the client code, because the
            // client code rounds up the size to the nearest 1K. That's good, because it gives an
            // incentive to create smaller transactions.
            double dFeePerKb =  double(nTotalIn-tx.GetValueOut()) / (double(nTxSize)/1000.0);

            if (porphan)
            {
                porphan->dPriority = dPriority;
                porphan->dFeePerKb = dFeePerKb;
            }
            else
                vecPriority.push_back(TxPriority(dPriority, dFeePerKb, &(*mi).second));
        }

        // Collect transactions into block
        map<uint256, CTxIndex> mapTestPool;
        uint64_t nBlockSize = 1000;
        uint64_t nBlockTx = 0;
        int nBlockSigOps = 100;
        bool fSortedByFee = (nBlockPrioritySize <= 0);

        TxPriorityCompare comparer(fSortedByFee);
        std::make_heap(vecPriority.begin(), vecPriority.end(), comparer);

        while (!vecPriority.empty())
        {
            // Take highest priority transaction off the priority queue:
            double dPriority = vecPriority.front().get<0>();
            double dFeePerKb = vecPriority.front().get<1>();
            CTransaction& tx = *(vecPriority.front().get<2>());

            std::pop_heap(vecPriority.begin(), vecPriority.end(), comparer);
            vecPriority.pop_back();

            // Size limits
            unsigned int nTxSize = ::GetSerializeSize(tx, SER_NETWORK, PROTOCOL_VERSION);
            if (nBlockSize + nTxSize >= nBlockMaxSize)
                continue;

            // Legacy limits on sigOps:
            unsigned int nTxSigOps = GetLegacySigOpCount(tx);
            if (nBlockSigOps + nTxSigOps >= MAX_BLOCK_SIGOPS)
                continue;

            // Timestamp limit
            if (tx.nTime > GetAdjustedTime() || (fProofOfStake && tx.nTime > pblock->vtx[0].nTime))
                continue;

            // Transaction fee
            int64_t nMinFee = GetMinFee(nBlockSize, GMF_BLOCK);

            // Skip free transactions if we're past the minimum block size:
            if (fSortedByFee && (dFeePerKb < nMinTxFee) && (nBlockSize + nTxSize >= nBlockMinSize))
                continue;

            // Prioritize by fee once past the priority size or we run out of high-priority
            // transactions:
            if (!fSortedByFee &&
                ((nBlockSize + nTxSize >= nBlockPrioritySize) || (dPriority < COIN * 144 / 250)))
            {
                fSortedByFee = true;
                comparer = TxPriorityCompare(fSortedByFee);
                std::make_heap(vecPriority.begin(), vecPriority.end(), comparer);
            }

            // Connecting shouldn't fail due to dependency on other memory pool transactions
            // because we're already processing them in order of dependency
            map<uint256, CTxIndex> mapTestPoolTmp(mapTestPool);
            MapPrevTx mapInputs;
            bool fInvalid;
            if (!tx.FetchInputs(txdb, mapTestPoolTmp, true, false, mapInputs, fInvalid))
                continue;

            int64_t nTxFees = tx.GetValueMapIn(mapInputs)-tx.GetValueOut();
            if (nTxFees < nMinFee)
                continue;

            nTxSigOps += GetP2SHSigOpCount(tx, mapInputs);
            if (nBlockSigOps + nTxSigOps >= MAX_BLOCK_SIGOPS)
                continue;

            // Note that flags: we don't want to set mempool/IsStandard()
            // policy here, but we still have to ensure that the block we
            // create only contains transactions that are valid in new blocks.
            if (!tx.ConnectInputs(mapInputs, mapTestPoolTmp, CDiskTxPos(1,1,1), pindexPrev, false, true, MANDATORY_SCRIPT_VERIFY_FLAGS))
                continue;
            mapTestPoolTmp[tx.GetHash()] = CTxIndex(CDiskTxPos(1,1,1), tx.vout.size());
            swap(mapTestPool, mapTestPoolTmp);

            // Added
            pblock->vtx.push_back(tx);
            nBlockSize += nTxSize;
            ++nBlockTx;
            nBlockSigOps += nTxSigOps;
            nFees += nTxFees;

            if (fDebug && GetBoolArg("-printpriority", false))
            {
                LogPrintf("priority %.1f feeperkb %.1f txid %s\n",
                       dPriority, dFeePerKb, tx.GetHash().ToString());
            }

            // Add transactions that depend on this one to the priority queue
            uint256 hash = tx.GetHash();
            if (mapDependers.count(hash))
            {
                BOOST_FOREACH(COrphan* porphan, mapDependers[hash])
                {
                    if (!porphan->setDependsOn.empty())
                    {
                        porphan->setDependsOn.erase(hash);
                        if (porphan->setDependsOn.empty())
                        {
                            vecPriority.push_back(TxPriority(porphan->dPriority, porphan->dFeePerKb, porphan->ptx));
                            std::push_heap(vecPriority.begin(), vecPriority.end(), comparer);
                        }
                    }
                }
            }
        }

        nLastBlockTx = nBlockTx;
        nLastBlockSize = nBlockSize;

        if (fDebug && GetBoolArg("-printpriority", false))
            LogPrintf("CreateNewBlock(): total size %u\n", nBlockSize);

        if (!fProofOfStake)
            pblock->vtx[0].vout[0].nValue = GetProofOfWorkReward(nHeight, nFees);

        if (pFees)
            *pFees = nFees;

        // Fill in header
        pblock->hashPrevBlock  = pindexPrev->GetBlockHash();
        pblock->nTime          = max(pindexPrev->GetPastTimeLimit()+1, pblock->GetMaxTransactionTime());
        if (!fProofOfStake)
            pblock->UpdateTime();
        pblock->nNonce         = 0;
    }

    return pblock.release();
}

void IncrementExtraNonce(CBlock* pblock, CBlockIndex* pindexPrev, unsigned int& nExtraNonce)
{
    // Update nExtraNonce
    static uint256 hashPrevBlock;
    if (hashPrevBlock != pblock->hashPrevBlock)
    {
        nExtraNonce = 0;
        hashPrevBlock = pblock->hashPrevBlock;
    }
    ++nExtraNonce;

    unsigned int nHeight = pindexPrev->nHeight+1; // Height first in coinbase required for block.version=2
    pblock->vtx[0].vin[0].scriptSig = (CScript() << nHeight << CBigNum(nExtraNonce)) + COINBASE_FLAGS;
    assert(pblock->vtx[0].vin[0].scriptSig.size() <= 100);

    pblock->hashMerkleRoot = pblock->BuildMerkleTree();
}

void FormatHashBuffers(CBlock* pblock, char* pmidstate, char* pdata, char* phash1)
{
    //
    // Pre-build hash buffers
    //
    struct
    {
        struct unnamed2
        {
            int nVersion;
            uint256 hashPrevBlock;
            uint256 hashMerkleRoot;
            unsigned int nTime;
            unsigned int nBits;
            unsigned int nNonce;
        }
        block;
        unsigned char pchPadding0[64];
        uint256 hash1;
        unsigned char pchPadding1[64];
    }
    tmp;
    memset(&tmp, 0, sizeof(tmp));

    tmp.block.nVersion       = pblock->nVersion;
    tmp.block.hashPrevBlock  = pblock->hashPrevBlock;
    tmp.block.hashMerkleRoot = pblock->hashMerkleRoot;
    tmp.block.nTime          = pblock->nTime;
    tmp.block.nBits          = pblock->nBits;
    tmp.block.nNonce         = pblock->nNonce;

    FormatHashBlocks(&tmp.block, sizeof(tmp.block));
    FormatHashBlocks(&tmp.hash1, sizeof(tmp.hash1));

    // Byte swap all the input buffer
    for (unsigned int i = 0; i < sizeof(tmp)/4; i++)
        ((unsigned int*)&tmp)[i] = ByteReverse(((unsigned int*)&tmp)[i]);

    // Precalc the first half of the first hash, which stays constant
    SHA256Transform(pmidstate, &tmp.block, pSHA256InitState);

    memcpy(pdata, &tmp.block, 128);
    memcpy(phash1, &tmp.hash1, 64);
}


bool CheckWork(CBlock* pblock, CReserveKey& reservekey)
{
    uint256 hashBlock = pblock->GetHash();
    uint256 hashProof = pblock->GetHash();
    uint256 hashTarget = CBigNum().SetCompact(pblock->nBits).getuint256();

    if(!pblock->IsProofOfWork())
        return error("CheckWork() : %s is not a proof-of-work block", hashBlock.GetHex());

    if (hashProof > hashTarget)
        return error("CheckWork() : proof-of-work not meeting target");

    //// debug print
    LogPrintf("CheckWork() : new proof-of-work block found  \n  proof hash: %s  \ntarget: %s\n", hashProof.GetHex(), hashTarget.GetHex());
    LogPrintf("%s\n", pblock->ToString());
    LogPrintf("generated %s\n", FormatMoney(pblock->vtx[0].vout[0].nValue));

    // Found a solution

    if (pblock->hashPrevBlock != hashBestChain) {
        return error("CheckWork() : generated block is stale");
    }

    // Remove key from key pool
    reservekey.KeepKey();

    // Relay created block, but don't accept it... Let network consensus decide
    if (!NewBlockRelay(pblock)) {
        return error("CheckWork() : NewBlockRelay, block failed being relayed to peers!");
    }

    return true;
}

bool CheckStake(CBlock* pblock)
{
    uint256 proofHash = 0, hashTarget = 0;
    uint256 hashBlock = pblock->GetHash();

    // Set submitted block height
    int nPrevSubmitHeight = nSubmitHeight;
    nSubmitHeight = pindexBest->nHeight;

    // Ensure block is proof-of-stake
    if (!pblock->IsProofOfStake()) {
        return error("CheckStake() : %s is not a proof-of-stake block", hashBlock.GetHex());
    }

    // verify hash target and signature of coinstake tx
    if (!CheckProofOfStake(mapBlockIndex[pblock->hashPrevBlock], pblock->vtx[1], pblock->nBits, proofHash, hashTarget)) {
        return error("CheckStake() : proof-of-stake checking failed");
    }

    //// debug print
    LogPrintf("CheckStake() : new proof-of-stake block found  \n  hash: %s \nproofhash: %s  \ntarget: %s\n", hashBlock.GetHex(), proofHash.GetHex(), hashTarget.GetHex());
    LogPrintf("%s\n", pblock->ToString());
    LogPrintf("out %s\n", FormatMoney(pblock->vtx[1].GetValueOut()));

    // Found a solution
    if (pblock->hashPrevBlock != hashBestChain) {
        return error("CheckStake() : generated block is stale");
    }

    // Relay created block, but don't accept it... Let network consensus decide
    if (!NewBlockRelay(pblock)) {
        // Nothing was submitted: do not make the stake thread wait for a block
        // at this height that will never arrive.
        nSubmitHeight = nPrevSubmitHeight;
        return error("CheckStake() : NewBlockRelay, block failed being relayed to peers!");
    }

    return true;
}

// The tip is old, but is that because we are still syncing or because the whole
// network stopped producing blocks? It is a stall when we are past the initial
// download and no connected peer reported a longer chain than ours when it
// connected.
static bool IsNetworkStalled()
{
    if (IsInitialBlockDownload()) {
        return false;
    }

    int nPeers = 0;
    LOCK(cs_vNodes);
    for(CNode* pnode : vNodes) {
        if (!pnode->fSuccessfullyConnected || pnode->fDisconnect) {
            continue;
        }
        if (pnode->nStartingHeight > nBestHeight) {
            // Somebody is ahead of us: we are behind, not stalled
            return false;
        }
        nPeers++;
    }
    return nPeers > 0;
}

void ThreadStakeMiner(CWallet *pwallet)
{
    SetThreadPriority(THREAD_PRIORITY_LOWEST);

    // Make this thread recognisable as the mining thread
    RenameThread("Espers-miner");

    CReserveKey reservekey(pwallet);

    bool fTryToSync = true;
    // Stall recovery: when the tip is older than the sync window because the
    // whole network stopped (not because we are syncing), staking has to be
    // allowed again or a proof-of-stake chain can never restart by itself.
    bool fStallRecovery = GetBoolArg("-stallrecovery", true);
    int64_t nStallSeenSince = 0;
    int nStallLoggedHeight = -1;
    const int64_t nStallConfirmTime = 10 * 60;

    while (true)
    {
        // Set/Define values
        int64_t elapsedTime = GetTime() - pindexBest->GetBlockTime();
        int64_t syncWindowTime = 8 * 60 * 60;

        while (pwallet->IsLocked())
        {
            nLastCoinStakeSearchInterval = 0;
            MilliSleep(30000);
        }

        while (vNodes.empty())
        {
            nLastCoinStakeSearchInterval = 0;
            fTryToSync = true;
            MilliSleep(60000);
        }

        // Do not mine a block when syncing or if below connection threshold
        if (fTryToSync)
        {
            if (vNodes.size() < 1 || syncWindowTime < elapsedTime)
            {
                // Only carry on when the network has looked stalled for a while
                // (replaces the one-off exception for block 1178164)
                if (!fStallRecovery || !IsNetworkStalled()) {
                    nStallSeenSince = 0;
                    MilliSleep(60000);
                    continue;
                }
                if (nStallSeenSince == 0) {
                    nStallSeenSince = GetTime();
                    LogPrintf("ThreadStakeMiner() : best block is %d seconds old and no peer is ahead, network looks stalled \n", elapsedTime);
                }
                if (GetTime() - nStallSeenSince < nStallConfirmTime) {
                    MilliSleep(60000);
                    continue;
                }
                if (nStallLoggedHeight != pindexBest->nHeight) {
                    nStallLoggedHeight = pindexBest->nHeight;
                    LogPrintf("ThreadStakeMiner() : stall recovery, staking on a stale best block (height %d) \n", pindexBest->nHeight);
                }
            }
            else
            {
                fTryToSync = false;
                nStallSeenSince = 0;
            }
        }

        // Do not needlessly mine a block if out of parameters
        while (elapsedTime < (BLOCK_SPACING_MIN + 5))
        {
            elapsedTime = GetTime() - pindexBest->GetBlockTime();
            MilliSleep(5000);
        }

        // Do not mine a block if we've already submitted one at same height
        while (nSubmitHeight == pindexBest->nHeight) {
            MilliSleep(5000);
        }

        //
        // Create new block
        //
        int64_t nFees;

#ifdef WIN32
    // Windows
    //
    // We assume we are using MINGW with GCC version greater than 6.3.0
    unique_ptr<CBlock> pblock(CreateNewBlock(reservekey, true, &nFees));
#else
    // Linux / Mac_OS
    //
    // We ensure we are using GCC version greater than 6.3.0
    // Otherwise default to legacy compatibility
    #ifdef __GNUC__
        #define GCC_VERSION (__GNUC__ * 10000 \
                            + __GNUC_MINOR__ * 100 \
                            + __GNUC_PATCHLEVEL__)

        /* Test for GCC > 6.3.0 */
        #if GCC_VERSION > 60300
            unique_ptr<CBlock> pblock(CreateNewBlock(reservekey, true, &nFees));
        #else
            auto_ptr<CBlock> pblock(CreateNewBlock(reservekey, true, &nFees));
        #endif
    #endif
#endif

        if (!pblock.get()) {
            return;
        }

        // Try to sign a block
        if (pblock->SignBlock(*pwallet, nFees))
        {
            SetThreadPriority(THREAD_PRIORITY_NORMAL);
            CheckStake(pblock.get());
            SetThreadPriority(THREAD_PRIORITY_LOWEST);
            MilliSleep(5000);
        }
        else
        {
            MilliSleep(nMinerSleep);
        }
    }
}


//////////////////////////////////////////////////////////////////////////////
//
// Built-in proof-of-work miner
//
// Off by default; started with -gen=1 or the setgenerate RPC command. It
// grinds the block header with the wallet's own hash function and hands a
// solved block to CheckWork(), the same path a block found through getwork
// takes. Its purpose is to keep the chain alive without external mining
// software, for example to restart a stalled chain when no wallet has coins
// that are able to stake.
//

static CCriticalSection cs_powminer;
static boost::thread_group* powMinerThreads = NULL;
static int nPoWMinerThreadsRunning = 0;
static int nPoWMinerThreadsWanted = 0;
// Hashes of the last finished search round, all threads, for getmininginfo
static double dPoWMinerHashesPerSec = 0;

bool IsPoWMinerOn()
{
    LOCK(cs_powminer);
    return nPoWMinerThreadsWanted > 0;
}

int GetPoWMinerThreads()
{
    LOCK(cs_powminer);
    return nPoWMinerThreadsWanted;
}

double GetPoWMinerHashesPerSec()
{
    LOCK(cs_powminer);
    return dPoWMinerHashesPerSec;
}

// Difficulty of a compact target, as getinfo shows it
static double PoWMinerDifficulty(unsigned int nBits)
{
    int nShift = (nBits >> 24) & 0xff;
    double dDiff = (double)0x0000ffff / (double)(nBits & 0x00ffffff);
    while (nShift < 29) { dDiff *= 256.0; nShift++; }
    while (nShift > 29) { dDiff /= 256.0; nShift--; }
    return dDiff;
}

static void PoWMinerLoop(CWallet* pwallet)
{
    CReserveKey reservekey(pwallet);
    unsigned int nExtraNonce = 0;

    while (true)
    {
        boost::this_thread::interruption_point();

        // Like getwork: only mine when connected and past the initial download.
        // A best block that is merely old does not count as downloading, so a
        // stalled chain can be mined.
        // Nor while a peer says it has a longer chain: this node is behind.
        bool fNoPeers, fBehind = false;
        {
            LOCK(cs_vNodes);
            fNoPeers = vNodes.empty();
            for (CNode* pnode : vNodes) {
                if (pnode->fSuccessfullyConnected && !pnode->fDisconnect && pnode->nStartingHeight > nBestHeight)
                    fBehind = true;
            }
        }
        if (fNoPeers || fBehind || IsInitialBlockDownload()) {
            MilliSleep(5000);
            continue;
        }

        CBlockIndex* pindexPrev = pindexBest;

        // Wait for the target spacing. The network rejects a block less than
        // BLOCK_SPACING_MIN seconds after the one before it, and every block
        // that comes sooner than the target raises the difficulty (it doubles
        // below 220 seconds). Pacing at the target keeps the difficulty where
        // a CPU can follow it.
        int64_t nWait = pindexPrev->GetBlockTime() + BLOCK_SPACING - GetAdjustedTime();
        if (nWait > 0) {
            MilliSleep(std::min(nWait, (int64_t)5) * 1000);
            continue;
        }

        int64_t nFees = 0;
        std::unique_ptr<CBlock> pblock(CreateNewBlock(reservekey, false, &nFees));
        if (!pblock.get()) {
            MilliSleep(5000);
            continue;
        }
        if (pblock->hashPrevBlock != pindexPrev->GetBlockHash()) {
            // The best block changed while the new one was assembled
            continue;
        }

        pblock->UpdateTime();
        IncrementExtraNonce(pblock.get(), pindexPrev, nExtraNonce);

        uint256 hashTarget = CBigNum().SetCompact(pblock->nBits).getuint256();
        {
            // Once per height: what is being searched for, so the log shows the difficulty up front
            static int nLastLoggedHeight = -1;
            LOCK(cs_powminer);
            if (nLastLoggedHeight != pindexPrev->nHeight + 1) {
                nLastLoggedHeight = pindexPrev->nHeight + 1;
                LogPrintf("PoW miner : searching block at height %d, difficulty %.8f\n",
                          nLastLoggedHeight, PoWMinerDifficulty(pblock->nBits));
            }
        }
        int64_t nRoundStart = GetTimeMillis();
        uint64_t nHashes = 0;
        bool fFound = false;
        pblock->nNonce = 0;

        while (true)
        {
            for (int i = 0; i < 256; i++) {
                if (pblock->GetHash() <= hashTarget) {
                    fFound = true;
                    break;
                }
                pblock->nNonce++;
                nHashes++;
            }
            if (fFound)
                break;

            boost::this_thread::interruption_point();

            // Start over on a new best block, when the nonce space runs out, or
            // every 30 seconds to pick up a fresh timestamp and new transactions
            if (pindexPrev != pindexBest)
                break;
            if (pblock->nNonce >= 0xffff0000)
                break;
            if (GetTimeMillis() - nRoundStart > 30 * 1000)
                break;
        }

        int64_t nElapsed = GetTimeMillis() - nRoundStart;
        if (nElapsed > 0) {
            LOCK(cs_powminer);
            dPoWMinerHashesPerSec = 1000.0 * nHashes / nElapsed * std::max(nPoWMinerThreadsRunning, 1);
        }

        if (!fFound)
            continue;

        LogPrintf("PoW miner : block found at height %d after %u hashes\n", pindexPrev->nHeight + 1, (unsigned int)nHashes);
        if (!CheckWork(pblock.get(), reservekey)) {
            // Stale, or not accepted: CheckWork has logged why
            MilliSleep(2000);
        }
    }
}

static void ThreadPoWMiner(CWallet* pwallet)
{
    SetThreadPriority(THREAD_PRIORITY_LOWEST);
    RenameThread("Espers-pow-miner");
    LogPrintf("PoW miner : thread started\n");
    {
        LOCK(cs_powminer);
        nPoWMinerThreadsRunning++;
    }
    try {
        PoWMinerLoop(pwallet);
    } catch (boost::thread_interrupted&) {
        LogPrintf("PoW miner : thread stopped\n");
    } catch (std::exception& e) {
        LogPrintf("PoW miner : thread ended with an error: %s\n", e.what());
    }
    {
        LOCK(cs_powminer);
        nPoWMinerThreadsRunning--;
    }
}

void GenerateEspers(bool fGenerate, CWallet* pwallet, int nThreads)
{
    boost::thread_group* pOld = NULL;
    {
        LOCK(cs_powminer);
        pOld = powMinerThreads;
        powMinerThreads = NULL;
        nPoWMinerThreadsWanted = 0;
        dPoWMinerHashesPerSec = 0;
    }

    if (pOld != NULL) {
        // Threads leave at their next interruption point. They are not joined:
        // the caller may hold cs_main, which a miner thread may be waiting for.
        pOld->interrupt_all();
        delete pOld;
    }

    if (!fGenerate || pwallet == NULL || nThreads == 0)
        return;
    if (nThreads < 0)
        nThreads = boost::thread::hardware_concurrency();
    if (nThreads < 1)
        nThreads = 1;

    LOCK(cs_powminer);
    powMinerThreads = new boost::thread_group();
    nPoWMinerThreadsWanted = nThreads;
    for (int i = 0; i < nThreads; i++)
        powMinerThreads->create_thread(boost::bind(&ThreadPoWMiner, pwallet));
}

void StopPoWMinerAndWait()
{
    GenerateEspers(false, NULL, 0);
    // Give the threads a moment to leave before the wallet goes away
    for (int i = 0; i < 100; i++) {
        {
            LOCK(cs_powminer);
            if (nPoWMinerThreadsRunning == 0)
                return;
        }
        MilliSleep(100);
    }
}
