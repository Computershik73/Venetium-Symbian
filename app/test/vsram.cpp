// Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
// How much memory a phone gives a program, and of which kind: what stays in
// its RAM, and what the kernel may move to the swap on its flash (data paging
// of Symbian^3). Writes E:\VenetiumTest\vsram.txt. It stops while 45 MB of RAM
// are free: below some limit the system ends other programs.
#include <e32std.h>
#include <e32base.h>
#include <e32math.h>
#include <f32file.h>
#include <hal.h>
#include <platform/e32svr.h>
#include <platform/u32hal.h>

static RFile gFile;

static void Say(TRefByValue<const TDesC8> aFormat, ...)
    {
    TBuf8<256> t;
    VA_LIST list;
    VA_START(list, aFormat);
    t.AppendFormatList(aFormat, list);
    VA_END(list);
    t.Append(_L8("\r\n"));
    gFile.Write(t);
    gFile.Flush();
    }

static TInt Free()
    {
    TInt v = 0;
    HAL::Get(HALData::EMemoryRAMFree, v);
    return v >> 10;
    }

static void State(const TDesC8& aWhen)
    {
    TUint64 swap[4];  // (SVMSwapInfo)
    TUint cache[8];
    Mem::FillZ(swap, sizeof swap);
    Mem::FillZ(cache, sizeof cache);
    TInt a = UserSvr::HalFunction(EHalGroupVM, EVMHalGetSwapInfo, swap, 0);
    TInt b = UserSvr::HalFunction(EHalGroupVM, EVMHalGetCacheSize, cache, 0);
    TInt c = UserSvr::HalFunction(EHalGroupVM, EVMHalGetThrashLevel, 0, 0);
    Say(_L8("%S: RAM free %d KB; swap (%d) %u KB, free %u KB; page cache (%d) least %u, most %u, now %u, can free %u KB; thrashing %d"),
        &aWhen, Free(), a, (TUint)(swap[0] >> 10), (TUint)(swap[1] >> 10), b, cache[0] >> 10, cache[1] >> 10, cache[2] >> 10, cache[3] >> 10, c);
    }

static TInt Ms(TUint aFrom) { return (TInt)(User::NTickCount() - aFrom); }

// Commits 4 MB at a time and writes to every page; then reads all of it twice.
static void Try(const TDesC8& aName, TInt aPaging, TInt aMost)
    {
    RChunk chunk;
    TChunkCreateInfo info;
    info.SetDisconnected(0, 0, aMost << 20);
    if (aPaging >= 0) info.SetPaging((TChunkCreateInfo::TChunkPagingAtt)aPaging);
    TInt r = chunk.Create(info);
    if (r != KErrNone) { Say(_L8("%S: no chunk: %d"), &aName, r); return; }
    Say(_L8("%S: the chunk is %d MB, paged: %d"), &aName, aMost, chunk.IsPaged());
    TInt mb = 0, slowest = 0, all = 0;
    TUint begin = User::NTickCount();
    for (; mb < aMost; mb += 4)
        {
        if (Free() < 45 * 1024) { Say(_L8("%S: stops at %d MB, RAM is short"), &aName, mb); break; }
        TUint t = User::NTickCount();
        r = chunk.Commit(mb << 20, 4 << 20);
        if (r != KErrNone) { Say(_L8("%S: refused at %d MB: %d"), &aName, mb, r); break; }
        for (TInt i = 0; i < 4 << 20; i += 4096) *(volatile TUint*)(chunk.Base() + (mb << 20) + i) = i;
        t = Ms(t);
        all += t;
        slowest = Max(slowest, (TInt)t);
        if (mb % 32 == 28) { TBuf8<40> w; w.Format(_L8("%S, %d MB"), &aName, mb + 4); State(w); }
        if (Ms(begin) > 25000) { mb += 4; Say(_L8("%S: enough after 25 s"), &aName); break; }
        }
    Say(_L8("%S: %d MB written in %d ms, the slowest 4 MB in %d ms"), &aName, mb, all, slowest);
    for (TInt k = 0; k < 2 && mb; k++)
        {
        TUint t = User::NTickCount(), sum = 0;
        TInt i = 0;
        for (; i < mb << 20 && Ms(t) < 12000; i += 4096) sum += *(volatile TUint*)(chunk.Base() + i);
        Say(_L8("%S: read %d MB again in %d ms (%u)"), &aName, i >> 20, Ms(t), sum & 1);
        }
    State(aName);
    chunk.Close();
    }

GLDEF_C TInt E32Main()
    {
    CTrapCleanup* cleanup = CTrapCleanup::New();
    RFs fs;
    fs.Connect();
    fs.MkDirAll(_L("E:\\VenetiumTest\\"));
    if (gFile.Replace(fs, _L("E:\\VenetiumTest\\vsram.txt"), EFileWrite | EFileShareAny) == KErrNone)
        {
        TInt ram = 0;
        HAL::Get(HALData::EMemoryRAM, ram);
        Say(_L8("RAM %d KB; this process is paged by default: %d"), ram >> 10, RProcess().DefaultDataPaged());
        State(_L8("at first"));
        Try(_L8("default"), -1, 16);
        Try(_L8("unpaged"), TChunkCreateInfo::EUnpaged, 240);
        Try(_L8("paged"), TChunkCreateInfo::EPaged, 400);
        State(_L8("at last"));
        Say(_L8("done"));
        gFile.Close();
        }
    fs.Close();
    delete cleanup;
    return KErrNone;
    }
