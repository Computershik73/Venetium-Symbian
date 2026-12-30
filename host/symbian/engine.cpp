// Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).

#include "engine.h"

#include <e32base.h>
#include <e32svr.h>

#include "../kernel/linux_abi.h"
#include "../kernel/vsk.h"
#include "port.h"

#include <string.h>

TVsAppCall gVsAppCall;
void VsThreadBegins(TInt aTid);  // port.cpp
const char* VsThreadName(TInt aPlace);

namespace {

// tools/image/e32.cpp puts it behind the engine's code.
struct TImageInfo { TUint32 iMagic; VsEntry iEntry; const TAny* iTlsImage; TUint32 iTlsFileSize, iTlsSize, iTlsAlign, iFromStart; };

RLibrary gLibrary;
TUint32 gCodeAt, gCodeEnd;
VsStart gStart;
TUint32 gStack;

VskThread* gCallers[256];

long Call(long n, long a, long b, long c, long d, long e, long f)
    {
    VskThread* self = vsk_self();
    self->call_sp = (uintptr_t)__builtin_frame_address(0);
    self->call = n;
    gCallers[self->tid & 255] = self;
    long r = n < VS_SYS_APP ? vsk_call(n, a, b, c, d, e, f) : gVsAppCall ? gVsAppCall(n, a, b, c, d, e, f) : -L_ENOSYS;
    self->call = -1;
    return r;
    }

extern "C" void vs_enter(const VsStart* start, VsEntry entry, TUint32 sp);
asm(".text\n.arm\n.p2align 2\n.global vs_enter\n.type vs_enter,%function\nvs_enter:\n"
    "  mov sp, r2\n  mov r11, #0\n  mov lr, #0\n  bx r1\n");

TInt MainThread(TAny* aEntry)
    {
    CTrapCleanup::New();   // (as every thread's: port.cpp. It lives as long as the program.)
    VsThreadBegins(1);
    vs_enter(&gStart, (VsEntry)aEntry, gStack);
    return KErrNone;
    }

}  // namespace

// How much of the engine's code (and its tables) is in the memory now: what is not is read
// from the flash when it is needed.
void VsTellCode()
    {
    TInt here = 0, all = 0, part = 0;
    TBuf8<200> parts;
    const TInt eighth = (gCodeEnd - gCodeAt) / 16;
    for (TUint32 at = gCodeAt; at < gCodeEnd; at += 4096)
        {
        all++;
        const TInt state = vsk_port_page_state(at);
        if (state > 0 && state & 0xff) { here++; part++; }
        if ((TInt)(at + 4096 - gCodeAt) / eighth != (TInt)(at - gCodeAt) / eighth) { if (parts.Length() < 180) parts.AppendFormat(_L8(" %d"), part * 4); part = 0; }
        }
    vsk_logf("  %d KB of the engine's %d KB of code are here:%.*s\n", here * 4, all * 4, parts.Length(), parts.Ptr());
    }

// What each thread waits for, and the way there, for tools/where.py: when the engine
// does not answer. (Of one that runs only that it does.)
void VsTellWhere()
    {
    vsk_logf("\n");
    for (TInt i = 0; i < 256; i++)
        {
        const char* name = VsThreadName(i);
        VskThread* t = gCallers[i];
        if (!name || !t) continue;
        const long call = t->call;
        const TUint32 sp = t->call_sp;
        vsk_logf("thread %d, %s, %s %ld\n", i, name, call < 0 ? "runs" : "is in call", call);
        if (call < 0) continue;
        const TUint32 slot = sp & ~(VS_STACK_SLOT - 1), end = slot + ((TUint32*)slot)[1];
        TInt told = 0;
        vsk_logf("WAY");
        for (TUint32* p = (TUint32*)sp; (TUint32)p < end && told < 70; p++)
            if (*p >= gCodeAt && *p < gCodeEnd) { vsk_logf(" %lx", *p - gCodeAt); told++; }
        vsk_logf("\n");
        }
    }

// The kernel has put the registers on the stack, a little above: the exception's
// number, the address that was wanted, ..., and from the fifth word on r0 to r15.
// (Number 12 with address 0 and status 2 is a bkpt: a check of the engine's own
// that failed, not a wrong address.) The addresses on the stack that lie within
// the engine's code tell the way there (tools/where.py names them).
void VsReportFault(TInt aType, TUint32* aStack)
    {
    vsk_logf("\nFAULT %d in %u, code at %08lx\n", aType, (TUint)RThread().Id(), gCodeAt);
    TUint32 end = ((TUint32)aStack & ~(VS_STACK_SLOT - 1)) + 0x100000;
    TInt told = 0;
    // Euser came from the kernel with the registers on this stack, a little above:
    // as they are, for whoever reads the log.
    for (TInt i = 0; i < 64; i++) vsk_logf(i % 8 ? " %08lx" : "\nstack %08lx", aStack[i]);
    for (TInt i = 4; i < 40; i++)
        if (aStack[i] == (TUint32)aType && (aStack[i + 4] & 0x1f) == 0x10)
            {
            const TUint32* r = aStack + i + 5;
            vsk_logf("\nPC %lx LR %lx (from the code's begin), address %lx, status %lx, SP %lx", r[15] - gCodeAt, r[14] - gCodeAt, aStack[i + 1], aStack[i + 3], r[13]);
            break;
            }
    vsk_logf("\nWAY");
    // (Only as far as this stack is backed: its second word says so.)
    TUint32 slot = (TUint32)aStack & ~(VS_STACK_SLOT - 1);
    end = slot + ((TUint32*)slot)[1];
    for (TUint32* p = aStack; (TUint32)p < end && told < 120; p++)
        if (*p >= gCodeAt && *p < gCodeEnd) { vsk_logf(" %lx", *p - gCodeAt); told++; }
    vsk_logf("\n");
    }

TInt VsEngineStart(const TDesC& aDll, const TDesC& aHome, const char* const* aArguments, TInt aCount)
    {
    TInt r = VsPortStart(aHome);
    if (r != KErrNone) return r;
    VsNetInit();
    TUint32 before = User::NTickCount();
    r = gLibrary.Load(aDll);
    // (The process's, not this thread's: else the engine's code goes when this thread does,
    // while forty others are in it.)
    if (r == KErrNone) r = gLibrary.Duplicate(RThread(), EOwnerProcess);
    vsk_logf("engine: loaded in %lu ms: %d\n", User::NTickCount() - before, r);
    if (r != KErrNone) return r;
    const TImageInfo* info = (const TImageInfo*)gLibrary.Lookup(1);
    if (!info || info->iMagic != 0x56534531) return KErrCorrupt;
    gCodeEnd = (TUint32)info;
    // Where the image's first byte is: the information holds its distance.
    gCodeAt = gCodeEnd - info->iFromStart;
    r = vsk_init();
    VsMemory memory;
    vsk_memory_count(&memory);
    vsk_logf("memory: %u MB of addresses\n", memory.address_space >> 20);
    vsk_logf("kernel: %d\n", r);
    if (r < 0) return KErrNoMemory;
    long slot = vsk_stack_alloc(512 << 10);
    if (slot < 0 && slot > -4096) return KErrNoMemory;
    vsk_adopt(slot);
    gStack = slot + (512 << 10) - 64;

    long* words = (long*)User::AllocZ((aCount + 40) * sizeof(long));
    if (!words) return KErrNoMemory;
    long* p = words;
    static TUint32 random[4];
    vsk_port_random(random, sizeof random);
    static const char* const environment[] = {"HOME=/", "TMPDIR=/tmp", "LANG=C.UTF-8", "TZ=UTC"};
    *p++ = aCount + 1;
    *p++ = (long)"venetium";
    for (TInt i = 0; i < aCount; i++) *p++ = (long)aArguments[i];
    *p++ = 0;
    for (TUint i = 0; i < sizeof environment / sizeof *environment; i++) *p++ = (long)environment[i];
    *p++ = 0;
    const long aux[] = {6, 4096, 16, 0x8056 /* half thumb fastmult vfp java tls */, 17, 100, 25, (long)random, 11, 0, 12, 0, 13, 0, 14, 0, 23, 0, 0, 0};
    memcpy(p, aux, sizeof aux);

    gStart.version = VS_HOST_VERSION;
    gStart.syscall = Call;
    gStart.tls_image = info->iTlsImage;
    gStart.tls_file_size = info->iTlsFileSize;
    gStart.tls_size = info->iTlsSize;
    gStart.tls_align = info->iTlsAlign;
    gStart.arguments = words;
    RThread thread;
    r = thread.Create(_L("vs-main"), MainThread, 0x4000, &User::Allocator(), (TAny*)info->iEntry);
    if (r != KErrNone) return r;
    thread.SetPriority(EPriorityLess);
    thread.Resume();
    thread.Close();
    return KErrNone;
    }
