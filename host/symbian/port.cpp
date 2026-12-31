// Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
//
// What host/kernel needs of a system, of Symbian^3's EUSER and EFSRV.

#include <e32atomics.h>
#include <e32base.h>
#include <e32math.h>
#include <e32std.h>
#include <e32svr.h>
#include <es_sock.h>
#include <f32file.h>
#include <hal.h>
#include <platform/e32svr.h>
#include <platform/u32hal.h>
#include <random.h>
#include <utf.h>

#include "../kernel/linux_abi.h"
#include "../kernel/vsk.h"
#include "port.h"

#include <stdlib.h>
#include <string.h>

RFs gVsFs;
static RChunk gData, gCode;
static RFastLock gLogLock;
static RFile gLog;
static TBool gLogOpen;
static TInt gLogSize;
TBool gVsKeep;
volatile TInt gVsEnded;
static TBuf8<16384> gTail;   // for a screen
static TBuf<128> gHome;   // where "/" is: "E:\Data\Venetium\" or the like

TInt VsErrno(TInt aError)
    {
    switch (aError)
        {
        case KErrNone: return 0;
        case KErrNotFound: case KErrPathNotFound: case KErrBadName: return -L_ENOENT;
        case KErrNoMemory: return -L_ENOMEM;
        case KErrAlreadyExists: return -L_EEXIST;
        case KErrAccessDenied: case KErrPermissionDenied: return -L_EACCES;
        case KErrInUse: case KErrLocked: return -L_EBUSY;
        case KErrDiskFull: case KErrDirFull: return -L_ENOSPC;
        case KErrArgument: return -L_EINVAL;
        case KErrNotSupported: return -L_EOPNOTSUPP;
        case KErrWouldBlock: return -L_EAGAIN;
        case KErrTimedOut: return -L_ETIMEDOUT;
        case KErrCouldNotConnect: return -L_ECONNREFUSED;
        case KErrDisconnected: case KErrEof: case KErrAbort: case KErrServerTerminated: return -L_ECONNRESET;
        case KErrNotReady: return -L_EIO;
        // in_sock.h's and es_sock.h's
        case -190: case -191: return -L_ENETUNREACH;   // KErrNetUnreach
        case -192: return -L_EHOSTUNREACH;             // KErrHostUnreach
        case -193: case -194: return -L_ENOPROTOOPT;
        case -195: return -L_ENETUNREACH;              // KErrUrgentData
        default: return -L_EIO;
        }
    }

// ---- memory ---------------------------------------------------------------------------

int vsk_port_memory(VskRange* data, VskRange* code)
    {
    // The kernel leaves a process some 900 MB of addresses for its own memory;
    // every thread's stack and every heap takes at least 1 of them.
    TInt r = KErrNoMemory;
    for (TInt mb = 640; mb >= 192 && r != KErrNone; mb -= 64)
        {
        TChunkCreateInfo info;
        info.SetDisconnected(0, 0, mb << 20);
        info.SetClearByte(0);
        r = gData.Create(info);
        data->size = mb << 20;
        }
    if (r != KErrNone) return VsErrno(r);
    data->base = (uintptr_t)gData.Base();
    // What V8 writes its code to; the phone has no use for more.
    TChunkCreateInfo info;
    info.SetCode(0, 16 << 20);
    info.SetClearByte(0);
    if (gCode.Create(info) == KErrNone)
        {
        code->base = (uintptr_t)gCode.Base();
        code->size = 16 << 20;
        }
    else
        {
        code->base = 0;
        code->size = 0;
        }
    return 0;
    }

int vsk_port_commit(uintptr_t at, size_t size)
    {
    TInt r = gData.Commit(at - (uintptr_t)gData.Base(), size);
    if (r != KErrNone) vsk_logf("memory: no %u KB at %x: %d\n", size >> 10, at, r);
    return VsErrno(r);
    }

int vsk_port_decommit(uintptr_t at, size_t size) { return VsErrno(gData.Decommit(at - (uintptr_t)gData.Base(), size)); }
int vsk_port_code_grow(size_t size) { return VsErrno(gCode.Adjust(size)); }
void vsk_port_cacheflush(uintptr_t at, size_t size) { User::IMB_Range((TAny*)at, (TAny*)(at + size)); }

// Memory of a paged chunk lies in the kernel's page cache, all of which counts
// as free RAM: on an E7 "free" says 133 MB whatever a program takes, while from
// about that much on the flash is written and read all the time, and from 208 MB
// on nothing is given (app/test/vsram.cpp). So what is taken here is counted off,
// and there is never more than the swap has. The code's pages and the other
// programs' have the 32 MB that the cache always keeps.
void vsk_port_memory_info(VsMemory* m)
    {
    TInt value = 0;
    HAL::Get(HALData::EMemoryRAM, value);
    m->total = value;
    value = 0;
    HAL::Get(HALData::EMemoryRAMFree, value);
    m->free = value;
    if (!gData.IsPaged()) return;
    VsMemory mine;
    vsk_memory_count(&mine);
    m->free = value > (TInt)mine.mapped ? value - mine.mapped : 0;
    TUint64 swap[4] = { 0, 0, 0, 0 };  // (SVMSwapInfo: its size, what is free)
    if (UserSvr::HalFunction(EHalGroupVM, EVMHalGetSwapInfo, swap, 0) == KErrNone && swap[1] && swap[1] < m->free) m->free = (unsigned)swap[1];
    }

int vsk_port_page_state(uintptr_t at) { return UserSvr::HalFunction(EHalGroupVM, EVMPageState, (TAny*)at, 0); }

// ---- locks -------------------------------------------------------------------------------

void vsk_port_lock_init(VskLock* l) { RFastLock* f = new (l) RFastLock; f->CreateLocal(); }
void vsk_port_lock(VskLock* l) { ((RFastLock*)l)->Wait(); }
void vsk_port_unlock(VskLock* l) { ((RFastLock*)l)->Signal(); }
int vsk_port_sem_init(VskSem* s) { RSemaphore* f = new (s) RSemaphore; return VsErrno(f->CreateLocal(0)); }
void vsk_port_sem_free(VskSem* s) { ((RSemaphore*)s)->Close(); }
int vsk_port_sem_wait(VskSem* s, vsk_i64 us)
    {
    RSemaphore* f = (RSemaphore*)s;
    if (us < 0) { f->Wait(); return 1; }
    const TInt KMost = 1000000000;
    while (us > KMost)
        {
        if (f->Wait(KMost) == KErrNone) return 1;
        us -= KMost;
        }
    return f->Wait(us > 0 ? (TInt)us : 1) == KErrNone;   // (0 would be: for ever)
    }
void vsk_port_sem_post(VskSem* s) { ((RSemaphore*)s)->Signal(); }

// ---- time ---------------------------------------------------------------------------------

vsk_i64 vsk_port_monotonic_ns()
    {
    // The count of the nanokernel's ticks (1 ms) is over after 49 days.
    static volatile TUint32 last, wraps;
    static TInt64 period;
    if (!period)
        {
        TInt us = 0;
        if (HAL::Get(HALData::ENanoTickPeriod, us) != KErrNone || us <= 0) us = 1000;
        period = us * 1000;
        }
    TUint32 now = User::NTickCount(), before = last;
    if (now < before && before - now > 0x80000000u) wraps = wraps + 1;
    last = now;
    return (vsk_i64)((((TUint64)wraps << 32) | now) * period);
    }

vsk_i64 vsk_port_realtime_ns()
    {
    TTime now;
    now.UniversalTime();
    return (now.Int64() - I64LIT(62168256000000000)) * 1000;
    }

vsk_i64 vsk_port_thread_cpu_ns()
    {
    TTimeIntervalMicroSeconds us;
    if (RThread().GetCpuTime(us) != KErrNone) return vsk_port_monotonic_ns();
    return us.Int64() * 1000;
    }

static RFastLock gRandomLock;
static TUint8 gRandom[1024];
static TInt gRandomLeft;

static void MakeRandom(TUint8* p, TInt size)
    {
    while (size)
        {
        TInt n = Min(size, 256);
        TPtr8 part(p, n, n);
        // The system's generator for keys; the kernel's where it refuses.
        TRAPD(r, TRandom::SecureRandomL(part));
        if (r != KErrNone) Math::Random(part);
        p += n;
        size -= n;
        }
    }

// Mostly a few bytes at a time, more than once a frame, and the generator is
// slow to start: it makes a kilobyte ahead. What was given is wiped here.
void vsk_port_random(void* to, size_t size)
    {
    if (size > 256) { MakeRandom((TUint8*)to, size); return; }
    gRandomLock.Wait();
    if (gRandomLeft < (TInt)size)
        {
        MakeRandom(gRandom, sizeof gRandom);
        gRandomLeft = sizeof gRandom;
        }
    gRandomLeft -= size;
    Mem::Copy(to, gRandom + gRandomLeft, size);
    Mem::FillZ(gRandom + gRandomLeft, size);
    gRandomLock.Signal();
    }

// ---- the log ---------------------------------------------------------------------------------

void vsk_port_log(const char* text, size_t size)
    {
    if (!gLogOpen && !gVsKeep) return;
    gLogLock.Wait();
    if (gVsKeep) gTail.Append(TPtrC8((const TUint8*)text, Min((TInt)size, gTail.MaxLength() - gTail.Length())));
    // (A page that complains for ever does not fill the phone.)
    if (gLogOpen && gLogSize < 2 * 1024 * 1024)
        {
        gLog.Write(TPtrC8((const TUint8*)text, size));
        gLog.Flush();
        gLogSize += size;
        }
    gLogLock.Signal();
    }

TBool VsLogTake(TDes8& aText)
    {
    gLogLock.Wait();
    TInt n = Min(gTail.Length(), aText.MaxLength());
    aText = gTail.Left(n);
    gTail.Delete(0, n);
    gLogLock.Signal();
    return n > 0;
    }

// ---- threads -----------------------------------------------------------------------------------

struct TVsThread { TInt iTid; TUint iId; char iName[16]; TInt64 iUsed; };
static TVsThread gThreads[256];
static TInt gPageThread;
static TBool gWatched;
static TUint gFirstThread;   // the program's own
void (*gVsBeforeEnd)();
static TBool gScrolling;   // (vsk_port_scrolling)

static void ThreadFault(TExcType aType)
    {
    // (Others go on meanwhile, and may stumble over the same.)
    static TInt already;
    if (__e32_atomic_add_ord32(&already, 1)) for (;;) User::After(1000000);
    // The kernel has put the registers below; what is on the stack above tells
    // who called whom (addresses within the engine).
    extern void VsReportFault(TInt aType, TUint32* aStack);
    TUint32 here;
    VsReportFault(aType, &here);
    if (gVsKeep) { gVsEnded = 1000 + aType; for (;;) User::After(1000000); }
    // Not by a panic: the engine's threads fall together, the system says
    // "Application closed" of each, and thirty times its user had to press OK.
    // (A panic of one thread by itself is not told at all.) The log has it.
    if (gVsBeforeEnd) gVsBeforeEnd();
    RProcess().Kill(1000 + aType);
    }

// The system says "Application closed" of each thread that ends in a panic, and where a
// thread's panic is its process's, that is each of the forty: its user had to press OK as
// often. So no thread is critical, and this one hears of the first that panics, writes down
// what it was, and ends the others: of those that are killed nothing is said.
static void EndAfter(RThread& aThread)
    {
    const TUint id = aThread.Id();
    const TExitType how = aThread.ExitType();
    const TInt reason = aThread.ExitReason();
    if (how == EExitPanic)
        {
        TBuf8<32> what;
        what.Copy(aThread.ExitCategory().Left(32));
        const char* name = id == gFirstThread ? "the program's own" : "?";
        for (TInt i = 0; i < 256; i++) if (gThreads[i].iTid && gThreads[i].iId == id) name = gThreads[i].iName;
        vsk_logf("\nPANIC %.*s %d in %u, %s\n", what.Length(), what.Ptr(), reason, id, name);
        if (gVsBeforeEnd) gVsBeforeEnd();
        }
    RProcess().Kill(how == EExitPanic ? 2000 + Abs(reason) % 1000 : reason);
    }

static TInt Watch(TAny*)
    {
    const TProcessId own = RProcess().Id();
    RUndertaker undertaker;
    RThread first;
    TRequestStatus ended, status;
    if (first.Open(TThreadId(gFirstThread)) != KErrNone || undertaker.Create() != KErrNone) return KErrGeneral;
    first.Logon(ended);
    for (;;)
        {
        TInt handle = 0;
        undertaker.Logon(status, handle);
        User::WaitForRequest(ended, status);
        if (ended != KRequestPending) EndAfter(first);
        if (status == KRequestPending || !handle) continue;
        // (Of the whole phone's threads, any that ends.)
        RThread thread;
        thread.SetHandle(handle);
        RProcess process;
        TBool ours = thread.Process(process) == KErrNone;
        if (ours) { ours = process.Id() == own; process.Close(); }
        if (ours && thread.ExitType() == EExitPanic) EndAfter(thread);
        thread.Close();
        }
    }

static void StartWatching()
    {
    RThread thread;
    if (gWatched || thread.Create(_L("vs-watch"), Watch, 0x2000, &User::Allocator(), NULL) != KErrNone) return;
    gFirstThread = RThread().Id();
    thread.SetPriority(EPriorityMore);
    thread.Resume();
    thread.Close();
    gWatched = ETrue;
    User::SetCritical(User::ENotCritical);
    }

void VsThreadBegins(TInt tid)
    {
    // The engine without one of its threads is of no use, and says so nowhere. (The one
    // that watches ends it then, below.)
    if (!gWatched) User::SetCritical(User::EProcessCritical);
    User::SetExceptionHandler(ThreadFault, KExceptionAbort | KExceptionFault | KExceptionUserInterrupt | KExceptionFpe | KExceptionKill);
    TVsThread& entry = gThreads[tid & 255];
    entry.iTid = tid;
    entry.iId = RThread().Id();
    entry.iUsed = 0;
    if (tid == 1) strcpy(entry.iName, "main"); else entry.iName[0] = 0;
    }

// (NULL: there is none in this place.)
const char* VsThreadName(TInt aPlace) { return gThreads[aPlace].iTid ? gThreads[aPlace].iName : NULL; }

static TInt ThreadMain(TAny* argument)
    {
    TInt tid = ((VskThread*)argument)->tid;
    // Much of Symbian (a folder's list, the generator of keys, a connection's
    // preferences) puts things on the thread's cleanup stack and ends the
    // program where there is none: E32USER-CBase 69.
    CTrapCleanup* cleanup = CTrapCleanup::New();
    if (!cleanup) vsk_logf("thread %d: no cleanup stack\n", tid);
    VsThreadBegins(tid);
    vsk_thread_main(argument);
    gThreads[tid & 255].iTid = 0;
    delete cleanup;
    User::SetCritical(User::ENotCritical);
    return KErrNone;
    }

int vsk_port_thread_start(void* argument)
    {
    VskThread* t = (VskThread*)argument;
    TBuf<24> name;
    name.Format(_L("vs-%d"), t->tid);
    RThread thread;
    // (Its own stack is only for the way in and out: vsk_thread_main.)
    TInt r = thread.Create(name, ThreadMain, 0x4000, &User::Allocator(), argument);
    if (r != KErrNone) { vsk_logf("thread: %d\n", r); return -L_EAGAIN; }
    thread.SetPriority(EPriorityMuchLess);   // (vsk_port_thread_priority)
    thread.Resume();
    thread.Close();
    return 0;
    }

void vsk_port_thread_name(int tid, const char* name)
    {
    TVsThread& entry = gThreads[tid & 255];
    if (entry.iTid != tid) return;
    strncpy(entry.iName, name, sizeof entry.iName - 1);
    entry.iName[sizeof entry.iName - 1] = 0;
    if (strncmp(entry.iName, "Chrome_InProcRe", 15) == 0) { gPageThread = tid; vsk_port_thread_priority(tid, 0); }
    }

// Pages of 4 KB fetched since the last call, by the whole phone: all faults, and
// those that read the flash.
static void PagesFetched(TUint& aFaults, TUint& aReads)
    {
    static SVMEventInfo before;
    SVMEventInfo now;
    TPckg<SVMEventInfo> there(now);
    aFaults = aReads = 0;
    if (UserSvr::HalFunction(EHalGroupVM, EVMHalGetEventInfo, &there, 0) != KErrNone) return;
    aFaults = (TUint)(now.iPageFaultCount - before.iPageFaultCount);
    aReads = (TUint)(now.iPageInReadCount - before.iPageInReadCount);
    before = now;
    }

// Tells how long each thread ran since the last call, the caller's too.
void VsThreadTimes(TBool aTell)
    {
    TUint faults, reads;
    PagesFetched(faults, reads);
    static TInt64 own;
    static TUint32 before;
    TTimeIntervalMicroSeconds used;
    TUint32 now = User::NTickCount();
    TInt64 sum = 0;
    for (TInt i = -1; i < 256; i++)
        {
        TInt64* last = &own;
        RThread thread;
        if (i >= 0)
            {
            if (!gThreads[i].iTid || thread.Open(TThreadId(gThreads[i].iId)) != KErrNone) continue;
            last = &gThreads[i].iUsed;
            }
        if (thread.GetCpuTime(used) == KErrNone)
            {
            TInt64 took = used.Int64() - *last;
            *last = used.Int64();
            sum += took;
            if (aTell && took > 20000) vsk_logf("  %5d ms %s (%d), priority %d\n", (TInt)(took / 1000), i < 0 ? "interface" : gThreads[i].iName, i < 0 ? 0 : gThreads[i].iTid, thread.Priority());
            }
        if (i >= 0) thread.Close();
        }
    if (aTell) vsk_logf("  %5d ms in all, of %u ms; %u pages missing, %u of them read from the flash\n", (TInt)(sum / 1000), now - before, faults, reads);
    before = now;
    }

// Frames take most of the processor while a page moves under the finger, and its
// scripts had the rest with those who draw what comes into sight: nine of ten
// pictures had parts missing (found by Venetium-iOS). So for that time scripts
// come after everything else.
void vsk_port_scrolling(int on)
    {
    gScrolling = on;
    TVsThread& entry = gThreads[gPageThread & 255];
    RThread thread;
    if (!gPageThread || entry.iTid != gPageThread || thread.Open(TThreadId(entry.iId)) != KErrNone) return;
    thread.SetPriority(on ? EPriorityAbsoluteBackground : EPriorityMuchLess);
    thread.Close();
    }

// The time the kernel's own idle thread has run.
long vsk_port_idle_ms()
    {
    static RThread idle;
    static TInt found = 1;
    if (found == 1)
        {
        found = KErrNotFound;
        TFindThread find(_L("ekern.exe*::NULL"));
        TFullName name;
        if (find.Next(name) == KErrNone) found = idle.Open(find);
        TTimeIntervalMicroSeconds used;
        if (found == KErrNone) found = idle.GetCpuTime(used);
        vsk_logf("idle time: %d\n", found);
        }
    TTimeIntervalMicroSeconds used;
    if (found != KErrNone || idle.GetCpuTime(used) != KErrNone) return -L_ENOSYS;
    return (long)(used.Int64() / 1000) & 0x7fffffff;
    }

// Just touched: for a while the page comes first, before a film as well. Under one that
// played, taps waited 5 to 8 s for the page's thread, and "whole screen" is refused after 5.
static TBool gPageFirst;
static TBool Pages(const char* aName)
    {
    return strncmp(aName, "Chrome_InProcRe", 15) == 0 || strncmp(aName, "DedicatedWorker", 15) == 0 || strncmp(aName, "ThreadPoolForeg", 15) == 0 || strncmp(aName, "NetworkService", 14) == 0;
    }
void VsPageFirst(TBool aFirst)
    {
    if (gPageFirst == aFirst) return;
    gPageFirst = aFirst;
    for (TInt i = 0; i < 256; i++) if (gThreads[i].iTid && Pages(gThreads[i].iName)) vsk_port_thread_priority(gThreads[i].iTid, 0);
    }

void vsk_port_thread_priority(int tid, int nice)
    {
    TVsThread& entry = gThreads[tid & 255];
    if (entry.iTid != tid) return;
    RThread thread;
    if (thread.Open(TThreadId(entry.iId)) != KErrNone) return;
    // One processor for them all. The interface is at EPriorityNormal, below it
    // what makes a frame (Chromium's kPresentation), below that everything else:
    // also the page's own thread, which Chromium holds for as urgent as a frame.
    // (Those of a film's pictures stand above the page for the same reason: beside it they
    // waited 20 ms for each thread that had something to do, at every call to the graphics
    // chip, and a picture took 160 ms at vk.ru. But none may be higher than this, not even
    // while a film plays: Symbian's own sound server comes after it, took 43 s for 18 s of
    // sound, and a film goes by that clock. Nor may the page be above the pool's threads,
    // which send its requests and draw it: they got nothing for half a minute.)
    TBool page = strncmp(entry.iName, "Chrome_InProcRe", 15) == 0;
    if (page && gScrolling) { thread.Close(); return; }
    if (gPageFirst && nice > -8 && Pages(entry.iName)) { thread.SetPriority(page ? EPriorityNormal : EPriorityLess); thread.Close(); return; }
    thread.SetPriority(nice <= -10 ? EPriorityNormal : nice <= -8 && !page ? EPriorityLess : EPriorityMuchLess);
    thread.Close();
    }

void vsk_port_exit(int status)
    {
    vsk_logf("the end: %d\n", status);
    if (gVsKeep) { gVsEnded = 1 + status; for (;;) User::After(1000000); }
    if (gVsBeforeEnd) gVsBeforeEnd();
    if (gLogOpen) gLog.Close();
    RProcess().Kill(status);
    for (;;) User::After(1000000);
    }

// ---- files --------------------------------------------------------------------------------------

// "/x/..." is drive X:, all else is below gHome.
static TInt Name(const char* path, TFileName& to)
    {
    to.Zero();
    TPtrC8 p((const TUint8*)path);
    if (p.Length() >= 2 && p[0] == '/' && ((p[1] | 32) >= 'a' && (p[1] | 32) <= 'z') && (p.Length() == 2 || p[2] == '/'))
        {
        to.Append(p[1]);
        to.Append(_L(":\\"));
        p.Set(p.Mid(Min(3, p.Length())));
        }
    else
        {
        to.Copy(gHome);
        if (p.Length() && p[0] == '/') p.Set(p.Mid(1));
        }
    TBuf<KMaxFileName> rest;
    if (p.Length() > KMaxFileName * 3 || CnvUtfConverter::ConvertToUnicodeFromUtf8(rest, p) != 0) return KErrBadName;
    if (to.Length() + rest.Length() > to.MaxLength()) return KErrBadName;
    to.Append(rest);
    for (TInt i = 0; i < to.Length(); i++)
        {
        if (to[i] == '/') to[i] = '\\';
        // (What Chromium puts into names and FAT takes in none.)
        else if (i > 1 && (to[i] == ':' || to[i] == '*' || to[i] == '?' || to[i] == '"' || to[i] == '<' || to[i] == '>' || to[i] == '|')) to[i] = '_';
        }
    return KErrNone;
    }

struct TVsFile
    {
    RFile iFile;
    TBool iDirectory;
    TFileName iPath;           // a directory's
    CDir* iList;
    };

static TBool IsRoot(const TFileName& aName) { return aName.Length() <= 3 || aName.CompareF(gHome) == 0; }

static TInt Look(const TFileName& aName, TEntry& aEntry)
    {
    TPtrC name(aName);
    if (name.Length() > 3 && name[name.Length() - 1] == '\\') name.Set(name.Left(name.Length() - 1));
    return gVsFs.Entry(name, aEntry);
    }

int vsk_port_open(const char* path, int flags, intptr_t* handle, int* directory)
    {
    TFileName* name = new TFileName;
    TVsFile* f = new TVsFile;
    if (!name || !f) { delete name; delete f; return -L_ENOMEM; }
    f->iDirectory = EFalse;
    f->iList = NULL;
    TInt r = Name(path, *name);
    TEntry entry;
    if (r == KErrNone)
        {
        TInt look = Look(*name, entry);
        if (IsRoot(*name) || (look == KErrNone && entry.IsDir()))
            {
            f->iDirectory = ETrue;
            f->iPath = *name;
            if (f->iPath[f->iPath.Length() - 1] != '\\') f->iPath.Append('\\');
            r = (flags & L_O_ACCMODE) == L_O_RDONLY ? KErrNone : KErrAccessDenied;
            }
        else if (flags & L_O_DIRECTORY)
            {
            r = look == KErrNone ? KErrAccessDenied : KErrNotFound;
            }
        else
            {
            TUint mode = EFileStream | EFileShareReadersOrWriters | ((flags & L_O_ACCMODE) == L_O_RDONLY ? EFileRead : EFileWrite);
            if (look == KErrNone && (flags & L_O_CREAT) && (flags & L_O_EXCL)) r = KErrAlreadyExists;
            else if (look == KErrNone) r = f->iFile.Open(gVsFs, *name, mode);
            else if (flags & L_O_CREAT) r = f->iFile.Create(gVsFs, *name, mode | EFileWrite);
            else r = look;
            if (r == KErrNone && look == KErrNone && (flags & L_O_TRUNC)) f->iFile.SetSize(0);
            }
        }
    delete name;
    if (r != KErrNone) { delete f; return VsErrno(r); }
    *directory = f->iDirectory;
    *handle = (intptr_t)f;
    return 0;
    }

void vsk_port_close(intptr_t h)
    {
    TVsFile* f = (TVsFile*)h;
    if (!f->iDirectory) f->iFile.Close();
    delete f->iList;
    delete f;
    }

int vsk_port_pread(intptr_t h, void* to, size_t size, vsk_i64 at)
    {
    if (at > KMaxTInt) return 0;
    TPtr8 part((TUint8*)to, size);
    TInt r = ((TVsFile*)h)->iFile.Read((TInt)at, part, size);
    return r == KErrNone || r == KErrEof ? part.Length() : VsErrno(r);
    }

// Symbian leaves in a file that grows whatever the disk held there; Linux'
// programs count on zeros. One thread at a time makes files longer: another that saw
// the length from before wrote its zeros over what was just written (Blink's
// pictures, put away into one file by several threads: gray stripes, 2026-12-30).
static RFastLock gGrowLock;   // (VsPortStart)
static TInt Grow(RFile& aFile, TInt aTo)   // with gGrowLock
    {
    static const TUint8 KZeros[4096] = {0};
    TInt from = 0;
    TInt r = aFile.Size(from);
    while (from < aTo && r == KErrNone)
        {
        TInt n = Min(aTo - from, (TInt)sizeof KZeros - from % (TInt)sizeof KZeros);
        r = aFile.Write(from, TPtrC8(KZeros, n), n);
        from += n;
        }
    return r;
    }

int vsk_port_pwrite(intptr_t h, const void* from, size_t size, vsk_i64 at)
    {
    if (at + (vsk_i64)size > KMaxTInt) return -L_EFBIG;
    RFile& file = ((TVsFile*)h)->iFile;
    TPtrC8 data((const TUint8*)from, size);
    TInt end = 0;
    TInt r = file.Size(end);
    if (r == KErrNone && at + (TInt)size <= end) r = file.Write((TInt)at, data, size);
    else if (r == KErrNone)
        {
        gGrowLock.Wait();
        r = Grow(file, (TInt)at);
        if (r == KErrNone) r = file.Write((TInt)at, data, size);
        gGrowLock.Signal();
        }
    return r == KErrNone ? (int)size : VsErrno(r);
    }

static vsk_i64 Ns(const TTime& aTime) { return (aTime.Int64() - I64LIT(62168256000000000)) * 1000; }

int vsk_port_fstat(intptr_t h, VskStat* st)
    {
    RFile& file = ((TVsFile*)h)->iFile;
    TInt size = 0;
    TInt r = file.Size(size);
    TTime time;
    if (r == KErrNone) r = file.Modified(time);
    if (r != KErrNone) return VsErrno(r);
    st->size = size; st->mtime_ns = Ns(time); st->directory = 0; st->read_only = 0;
    return 0;
    }

int vsk_port_stat(const char* path, VskStat* st)
    {
    TFileName* name = new TFileName;
    if (!name) return -L_ENOMEM;
    TEntry entry;
    TInt r = Name(path, *name);
    TBool root = r == KErrNone && IsRoot(*name);
    if (r == KErrNone && !root) r = Look(*name, entry);
    delete name;
    if (r != KErrNone) return VsErrno(r);
    st->size = root ? 0 : entry.iSize; st->mtime_ns = root ? 0 : Ns(entry.iModified);
    st->directory = root || entry.IsDir(); st->read_only = !root && entry.IsReadOnly();
    return 0;
    }

int vsk_port_truncate(intptr_t h, vsk_i64 size)
    {
    if (size > KMaxTInt) return -L_EINVAL;
    RFile& file = ((TVsFile*)h)->iFile;
    TInt now = 0;
    gGrowLock.Wait();
    TInt r = file.Size(now);
    if (r == KErrNone) r = size > now ? Grow(file, (TInt)size) : file.SetSize((TInt)size);
    gGrowLock.Signal();
    return VsErrno(r);
    }

int vsk_port_fsync(intptr_t h) { return VsErrno(((TVsFile*)h)->iFile.Flush()); }

int vsk_port_unlink(const char* path, int directory)
    {
    TFileName name;
    TInt r = Name(path, name);
    if (r == KErrNone && directory && name[name.Length() - 1] != '\\') name.Append('\\');
    if (r == KErrNone) r = directory ? gVsFs.RmDir(name) : gVsFs.Delete(name);
    return directory && r == KErrInUse ? -L_ENOTEMPTY : VsErrno(r);
    }

int vsk_port_rename(const char* from, const char* to)
    {
    TFileName* names = new TFileName[2];
    if (!names) return -L_ENOMEM;
    TInt r = Name(from, names[0]);
    if (r == KErrNone) r = Name(to, names[1]);
    // (From disk to disk: whoever wants that copies.)
    if (r == KErrNone && User::Fold(names[0][0]) != User::Fold(names[1][0])) { delete[] names; return -L_EXDEV; }
    if (r == KErrNone)
        {
        TEntry entry;
        r = Look(names[0], entry);
        if (r == KErrNone) r = entry.IsDir() ? gVsFs.Rename(names[0], names[1]) : gVsFs.Replace(names[0], names[1]);
        }
    delete[] names;
    return VsErrno(r);
    }

int vsk_port_mkdir(const char* path)
    {
    TFileName name;
    TInt r = Name(path, name);
    if (r != KErrNone) return VsErrno(r);
    if (name[name.Length() - 1] != '\\') name.Append('\\');
    return VsErrno(gVsFs.MkDir(name));
    }

int vsk_port_readdir(intptr_t h, int index, char* name, size_t room, int* directory)
    {
    TVsFile* f = (TVsFile*)h;
    if (index == 0 || !f->iList)
        {
        delete f->iList;
        f->iList = NULL;
        TInt r = gVsFs.GetDir(f->iPath, KEntryAttNormal | KEntryAttDir | KEntryAttHidden | KEntryAttSystem, ESortNone, f->iList);
        if (r != KErrNone) return VsErrno(r);
        }
    if (index >= f->iList->Count()) return 0;
    const TEntry& entry = (*f->iList)[index];
    TPtr8 to((TUint8*)name, room - 1);
    if (CnvUtfConverter::ConvertFromUnicodeToUtf8(to, entry.iName) != 0) return -L_ENAMETOOLONG;
    to.ZeroTerminate();
    *directory = entry.IsDir();
    return 1;
    }

int vsk_port_volume(const char* path, vsk_i64* size, vsk_i64* free)
    {
    TFileName name;
    TInt drive = EDriveC;
    if (Name(path, name) == KErrNone && name.Length()) RFs::CharToDrive(name[0], drive);
    TVolumeInfo info;
    TInt r = gVsFs.Volume(info, drive);
    if (r != KErrNone) return VsErrno(r);
    *size = info.iSize;
    *free = info.iFree;
    return 0;
    }

// ---- the start -------------------------------------------------------------------------------------

TInt VsPortStart(const TDesC& aHome)
    {
    gHome = aHome;
    TInt r = gVsFs.Connect(32);
    if (r != KErrNone) return r;
    r = gGrowLock.CreateLocal();
    if (r != KErrNone) return r;
    gVsFs.ShareAuto();
    gVsFs.MkDirAll(gHome);
    // What the engine takes for granted.
    TFileName folder(gHome);
    folder.Append(_L("tmp\\"));
    gVsFs.MkDir(folder);
    // Chromium deletes its temporary files while they are open, for a system
    // where they last until they are closed. Here they stay, if the program ends
    // before it closes them: 16 MB of a phone's own memory after one day.
    CDir* left = NULL;
    if (gVsFs.GetDir(folder, KEntryAttNormal | KEntryAttHidden, ESortNone, left) == KErrNone)
        for (TInt i = 0; i < left->Count(); i++)
            {
            TFileName file(folder);
            if (file.Length() + (*left)[i].iName.Length() > file.MaxLength()) continue;
            file.Append((*left)[i].iName);
            gVsFs.Delete(file);
            }
    delete left;
    gLogLock.CreateLocal();
    StartWatching();
    gRandomLock.CreateLocal();
    // This run's log and the two before it, by the program's name.
    // (By its file: a process is renamed after its window's title.)
    TFileName path(RProcess().FileName());
    TParsePtrC parse(path);
    TPtrC program(parse.Name());
    // On E: where the home is on C:, which a PC does not see by the cable:
    // C:/Data/Venetium/ logs to E:/Venetium/.
    TFileName logs(gHome);
    TVolumeInfo volume;
    if (gHome.Length() > 3 && gHome[0] == 'C' && gVsFs.Volume(volume, EDriveE) == KErrNone && volume.iFree > 20 * 1024 * 1024)
        {
        TPtrC name(gHome.Left(gHome.Length() - 1));
        name.Set(name.Mid(name.LocateReverse('\\') + 1));
        logs = _L("E:\\");
        logs.Append(name);
        logs.Append('\\');
        TInt made = gVsFs.MkDirAll(logs);
        if (made != KErrNone && made != KErrAlreadyExists) logs = gHome;
        }
    TFileName a(logs), b(logs), c(logs);
    a.Append(program); a.Append(_L(".log"));
    b.Append(program); b.Append(_L("-previous.log"));
    c.Append(program); c.Append(_L("-previous-2.log"));
    gVsFs.Replace(b, c);
    gVsFs.Replace(a, b);
    gLogOpen = gLog.Replace(gVsFs, a, EFileWrite | EFileShareReadersOrWriters) == KErrNone;
    return KErrNone;
    }
