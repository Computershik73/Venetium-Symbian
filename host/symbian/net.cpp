// Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
//
// Sockets for host/kernel, of ESOCK's. Data goes and comes in the thread that
// asks (the sockets do not block); that one is ready for more, or connected, a
// thread of its own waits for: ESOCK tells by completing a request, and a
// thread waits for its requests together.

#include <e32base.h>
#include <es_sock.h>
#include <extendedconnpref.h>
#include <comms-infras/metadata.h>
#include <cmmanagerdef.h>
#include <in_sock.h>

#include "../kernel/linux_abi.h"
#include "../kernel/vsk.h"
#include "port.h"

#include <string.h>

using namespace ESock;

namespace {

RSocketServ gServer;
RConnection gConnection;
RFastLock gLock;       // the sockets' fields and the list of what is to do
RFastLock gStartLock;  // whoever starts the network
enum { EDown, EUp };
volatile TInt gState = EDown;
TBool gThread;
RThread gNet;
TThreadId gNetId;

class CWaiter;

struct TVsSocket
    {
    RSocket iSocket;
    void* iCookie;
    CWaiter* iWaiter;     // for readiness; the net thread's
    CWaiter* iConnector;
    TInt iWanted;         // EPOLLIN, EPOLLOUT
    TInt iError;          // SO_ERROR
    TBool iStream;
    TBool iConnect;       // to do
    TBool iGone;          // to do: close it
    volatile TBool iCalling;
    TInetAddr iPeer;
    TBool iHasPeer;
    TVsSocket* iNext;     // what has something to do
    TVsSocket* iNextOfAll;
    TInt iSent, iGot, iLast;   // for VsNetTell()
    TUint32 iGotAt, iAskedAt;  // when it last gave something, and was last asked
    TInt iAway;                // how long nobody had asked before that, at most
    TBool iQuiet;              // (CWatch)
    TInt iReads;               // how often it gave something
    TBool iQueued;
    };

TVsSocket* gQueue;
TVsSocket* gAll;

void Tell(TVsSocket* s, TUint aMask)
    {
    gLock.Wait();
    void* cookie = s->iGone ? NULL : s->iCookie;
    if (cookie) s->iCalling = ETrue;
    gLock.Signal();
    if (!cookie) return;
    vsk_socket_ready(cookie, aMask);
    s->iCalling = EFalse;
    }

// Waits for one request of a socket's.
class CWaiter : public CActive
    {
public:
    CWaiter(TVsSocket* s, TBool aConnect) : CActive(EPriorityStandard), iSocket(s), iConnect(aConnect) { CActiveScheduler::Add(this); }
    ~CWaiter() { Cancel(); }
    void Connect()
        {
        iSocket->iSocket.Connect(iSocket->iPeer, iStatus);
        SetActive();
        }
    void Watch()
        {
        gLock.Wait();
        TUint wanted = ((iSocket->iWanted & L_EPOLLIN) ? KSockSelectRead : 0) | ((iSocket->iWanted & L_EPOLLOUT) ? KSockSelectWrite : 0);
        gLock.Signal();
        if (!wanted) return;
        if (IsActive())
            {
            if ((iAsked & wanted) == wanted) return;
            Cancel();   // (a socket waits for one select at a time)
            }
        iAsked = wanted;
        iSelect() = wanted | KSockSelectExcept;
        iSocket->iSocket.Ioctl(KIOctlSelect, iStatus, &iSelect, KSOLSocket);
        SetActive();
        }
private:
    void RunL()
        {
        TInt r = iStatus.Int();
        if (iConnect)
            {
            if (r == KErrNone) r = iSocket->iSocket.SetOpt(KSONonBlockingIO, KSOLSocket);
            iSocket->iError = r == KErrNone ? 0 : -VsErrno(r);
            if (r != KErrNone) vsk_logf("connect: %d\n", r);
            // What was wanted meanwhile was put off (CQueue::RunL): this is the answer
            // to a part of it, the rest is watched for from now on. Left as wanted, it
            // would never be asked for again: a request stood still for ever.
            gLock.Wait();
            iSocket->iWanted &= r == KErrNone ? ~L_EPOLLOUT : 0;
            gLock.Signal();
            Tell(iSocket, r == KErrNone ? L_EPOLLOUT : L_EPOLLOUT | L_EPOLLERR | L_EPOLLHUP);
            if (r == KErrNone && iSocket->iWaiter) iSocket->iWaiter->Watch();
            return;
            }
        TUint got = r == KErrNone ? iSelect() : KSockSelectRead | KSockSelectWrite;
        TUint mask = 0;
        if (got & KSockSelectRead) mask |= L_EPOLLIN;
        if (got & KSockSelectWrite) mask |= L_EPOLLOUT;
        // An error is found by who reads or writes next.
        if (got & KSockSelectExcept) mask |= L_EPOLLIN | L_EPOLLOUT;
        gLock.Wait();
        iSocket->iWanted &= ~mask;
        gLock.Signal();
        iAsked = 0;
        Tell(iSocket, mask);
        Watch();
        }
    void DoCancel() { if (iConnect) iSocket->iSocket.CancelConnect(); else iSocket->iSocket.CancelIoctl(); }

    TVsSocket* iSocket;
    TBool iConnect;
    TUint iAsked;
    TPckgBuf<TUint> iSelect;
    };

// Woken by other threads: something is in gQueue.
class CQueue : public CActive
    {
public:
    CQueue() : CActive(EPriorityHigh) { CActiveScheduler::Add(this); }
    void Wait() { iStatus = KRequestPending; SetActive(); iAsleep = ETrue; }
    static CQueue* iThis;
    volatile TBool iAsleep;   // gLock's
private:
    void RunL()
        {
        for (;;)
            {
            gLock.Wait();
            TVsSocket* s = gQueue;
            if (!s) { Wait(); gLock.Signal(); return; }
            gQueue = s->iNext;
            s->iQueued = EFalse;
            TBool gone = s->iGone, connect = s->iConnect;
            s->iConnect = EFalse;
            gLock.Signal();
            if (gone)
                {
                delete s->iWaiter;
                delete s->iConnector;
                s->iSocket.Close();
                gLock.Wait();
                for (TVsSocket** p = &gAll; *p; p = &(*p)->iNextOfAll) if (*p == s) { *p = s->iNextOfAll; break; }
                gLock.Signal();
                delete s;
                continue;
                }
            if (connect)
                {
                if (!s->iConnector) s->iConnector = new CWaiter(s, ETrue);
                if (s->iConnector && !s->iConnector->IsActive()) s->iConnector->Connect();
                }
            if (!s->iWaiter) s->iWaiter = new CWaiter(s, EFalse);
            if (s->iWaiter && !(s->iConnector && s->iConnector->IsActive())) s->iWaiter->Watch();
            }
        }
    void DoCancel() {}
    };
CQueue* CQueue::iThis;

// A connection that is waited for and gives nothing: has it something after all?
class CWatch : public CTimer
    {
public:
    CWatch() : CTimer(EPriorityLow) { ConstructL(); CActiveScheduler::Add(this); After(2000000); }
private:
    void RunL()
        {
        const TUint32 now = User::NTickCount();
        for (TVsSocket* s = gAll; s; s = s->iNextOfAll)   // (only this thread takes them out)
            {
            if (!s->iStream || s->iGone || s->iQuiet || s->iGot < 100000 || !(s->iWanted & L_EPOLLIN) || now - s->iGotAt < 3000) continue;
            s->iQuiet = ETrue;
            TInt pending = -1, window = -1, most = -1;
            s->iSocket.GetOpt(KSOReadBytesPending, KSOLSocket, pending);
            s->iSocket.GetOpt(KSoTcpRecvWinSize, KSolInetTcp, window);
            s->iSocket.GetOpt(0x316, KSolInetTcp, most);
            vsk_logf("net: %08x gives nothing for %u ms after %d bytes: %d are there; window %d, at most %d; nobody read for %d ms\n", s->iPeer.Address(), now - s->iGotAt, s->iGot, pending, window, most, s->iAway);
            if (pending > 0) { gLock.Wait(); s->iWanted &= ~L_EPOLLIN; gLock.Signal(); Tell(s, L_EPOLLIN); }
            }
        After(2000000);
        }
    };

void Queue(TVsSocket* s)   // with gLock
    {
    if (!s->iQueued)
        {
        s->iQueued = ETrue;
        s->iNext = NULL;
        TVsSocket** p = &gQueue;
        while (*p) p = &(*p)->iNext;
        *p = s;
        }
    CQueue* q = CQueue::iThis;
    if (q && q->iAsleep)
        {
        q->iAsleep = EFalse;
        TRequestStatus* status = &q->iStatus;
        gNet.RequestComplete(status, KErrNone);
        }
    }

TInt NetThread(TAny*)
    {
    CTrapCleanup* cleanup = CTrapCleanup::New();
    CActiveScheduler* scheduler = new CActiveScheduler;
    CActiveScheduler::Install(scheduler);
    CQueue::iThis = new CQueue;
    CQueue::iThis->Wait();
    TRAPD(w, new (ELeave) CWatch);
    if (w != KErrNone) vsk_logf("net: no watch: %d\n", w);
    RThread::Rendezvous(KErrNone);
    CActiveScheduler::Start();
    delete cleanup;
    return KErrNone;
    }

void ToLinux(const TInetAddr& a, void* to, unsigned* size)
    {
    TUint8 b[16];
    memset(b, 0, sizeof b);
    TUint32 ip = a.Address();
    TUint port = a.Port();
    b[0] = 2; b[2] = port >> 8; b[3] = port; b[4] = ip >> 24; b[5] = ip >> 16; b[6] = ip >> 8; b[7] = ip;
    if (to && size) { memcpy(to, b, *size < 16 ? *size : 16); *size = 16; }
    }

TInt FromLinux(const void* from, unsigned size, TInetAddr& a)
    {
    const TUint8* b = (const TUint8*)from;
    if (size < 8 || b[0] != 2) return KErrArgument;
    a.SetAddress(INET_ADDR(b[4], b[5], b[6], b[7]));
    a.SetPort(b[2] << 8 | b[3]);
    return KErrNone;
    }

}  // namespace

TInt VsNetStart()
    {
    gStartLock.Wait();
    TInt r = KErrNone;
    if (gState != EUp)
        {
        if (!gThread)
            {
            r = gServer.Connect(64);
            if (r == KErrNone) r = gServer.ShareAuto();
            if (r == KErrNone) r = gNet.Create(_L("vs-net"), NetThread, 0x4000, &User::Allocator(), NULL);
            if (r == KErrNone)
                {
                TRequestStatus status;
                gNet.Rendezvous(status);
                gNet.SetPriority(EPriorityMore);
                gNet.Resume();
                User::WaitForRequest(status);
                r = status.Int();
                gThread = r == KErrNone;
                }
            }
        if (r == KErrNone) r = gConnection.Open(gServer);
        if (r == KErrNone)
            {
            // The destination "Internet", as the phone's own programs take it.
            TExtendedConnPref preference;
            TConnPrefList list;
            TRAP(r, preference.SetSnapPurpose(CMManager::ESnapPurposeInternet);
                    preference.SetNoteBehaviour(TExtendedConnPref::ENoteBehaviourDefault);
                    list.AppendL(&preference));
            if (r == KErrNone) r = gConnection.Start(list);
            if (r != KErrNone && r != KErrCancel) r = gConnection.Start();
            if (r != KErrNone) gConnection.Close();
            }
        vsk_logf("network: %d\n", r);
        if (r == KErrNone) gState = EUp;
        }
    gStartLock.Signal();
    return r;
    }

static void Lost(TInt aError)
    {
    // The access point went away: the next one who wants it starts it anew.
    if (aError != KErrNotReady && aError != KErrDisconnected && aError != KErrBadHandle) return;
    gStartLock.Wait();
    if (gState == EUp) { gConnection.Close(); gState = EDown; }
    gStartLock.Signal();
    }

// For a page that does not come: what each connection waits for.
void VsNetTell()
    {
    gLock.Wait();
    for (TVsSocket* s = gAll; s; s = s->iNextOfAll)
        vsk_logf("  socket %08x:%d %s sent %d got %d in %d last %d, wants %d, waits %d%s%s%s\n", s->iPeer.Address(), s->iPeer.Port(), s->iStream ? "tcp" : "udp", s->iSent, s->iGot, s->iReads, s->iLast, s->iWanted,
            s->iWaiter && s->iWaiter->IsActive(), s->iConnector && s->iConnector->IsActive() ? ", connects" : "", s->iQueued ? ", queued" : "", s->iGone ? ", gone" : "");
    gLock.Signal();
    }

void VsNetInit()
    {
    gLock.CreateLocal();
    gStartLock.CreateLocal();
    }

int vsk_port_socket(int family, int type, int, void* cookie, intptr_t* handle)
    {
    // (Chromium tries IPv6 first and does without where there is none.)
    if (family != 2) return -L_EAFNOSUPPORT;
    if (type != 1 && type != 2) return -L_EPROTONOSUPPORT;
    TVsSocket* s = new TVsSocket;
    if (!s) return -L_ENOMEM;
    s->iCookie = cookie; s->iWaiter = NULL; s->iConnector = NULL; s->iWanted = 0; s->iError = 0; s->iStream = type == 1;
    s->iConnect = s->iGone = s->iCalling = s->iHasPeer = s->iQueued = EFalse; s->iNext = NULL;
    s->iSent = s->iGot = s->iLast = s->iAway = 0; s->iGotAt = s->iAskedAt = User::NTickCount(); s->iQuiet = EFalse; s->iReads = 0;
    TInt r = KErrNone;
    for (TInt round = 0; round < 2; round++)
        {
        r = VsNetStart();
        if (r != KErrNone) break;
        r = s->iSocket.Open(gServer, KAfInet, type == 1 ? KSockStream : KSockDatagram, type == 1 ? KProtocolInetTcp : KProtocolInetUdp, gConnection);
        if (r == KErrNone) break;
        Lost(r);
        }
    if (r != KErrNone) { delete s; return r == KErrNoMemory ? -L_ENOMEM : -L_ENETDOWN; }
    // (A stream only once it is connected: Connect() of a socket that does not
    // block ends at once with KErrWouldBlock, and never tells how it went.)
    if (type == 2) s->iSocket.SetOpt(KSONonBlockingIO, KSOLSocket);
    gLock.Wait();
    s->iNextOfAll = gAll;
    gAll = s;
    gLock.Signal();
    *handle = (intptr_t)s;
    return 0;
    }

void vsk_port_socket_close(intptr_t h)
    {
    TVsSocket* s = (TVsSocket*)h;
    gLock.Wait();
    s->iGone = ETrue;
    gLock.Signal();
    // (After this nobody may call back with the cookie.)
    while (s->iCalling) User::After(1000);
    gLock.Wait();
    Queue(s);
    gLock.Signal();
    }

int vsk_port_connect(intptr_t h, const void* address, unsigned size)
    {
    TVsSocket* s = (TVsSocket*)h;
    TInetAddr a;
    if (FromLinux(address, size, a) != KErrNone) return -L_EAFNOSUPPORT;
    s->iPeer = a;
    s->iHasPeer = ETrue;
    if (!s->iStream)
        {
        TRequestStatus status;
        s->iSocket.Connect(s->iPeer, status);
        User::WaitForRequest(status);
        return status == KErrNone ? 0 : -L_ENETUNREACH;
        }
    gLock.Wait();
    s->iConnect = ETrue;
    Queue(s);
    gLock.Signal();
    return -L_EINPROGRESS;
    }

int vsk_port_bind(intptr_t h, const void* address, unsigned size)
    {
    TInetAddr a;
    if (FromLinux(address, size, a) != KErrNone) return -L_EAFNOSUPPORT;
    TInt r = ((TVsSocket*)h)->iSocket.Bind(a);
    return r == KErrInUse ? -L_EADDRINUSE : VsErrno(r);
    }

// A phone's browser serves nobody.
int vsk_port_listen(intptr_t, int) { return -L_EOPNOTSUPP; }
int vsk_port_accept(intptr_t, void*, intptr_t*) { return -L_EOPNOTSUPP; }

int vsk_port_recv(intptr_t h, void* to, size_t size, int flags, void* from, unsigned* from_size)
    {
    TVsSocket* s = (TVsSocket*)h;
    TPtr8 part((TUint8*)to, 0, size);
    TRequestStatus status;
    TUint how = (flags & 2) ? KSockReadPeek : 0;
    const TUint32 now = User::NTickCount();
    if (s->iStream && s->iGotAt == s->iAskedAt) s->iAway = Max(s->iAway, (TInt)(now - s->iAskedAt));
    s->iAskedAt = now;
    if (s->iStream)
        {
        TSockXfrLength got;
        s->iSocket.RecvOneOrMore(part, how, status, got);
        User::WaitForRequest(status);
        }
    else
        {
        TInetAddr a;
        s->iSocket.RecvFrom(part, a, how, status);
        User::WaitForRequest(status);
        if (status == KErrNone) ToLinux(a, from, from_size);
        }
    TInt r = status.Int();
    s->iLast = r;
    if (r == KErrNone)
        {
        if (s->iQuiet) vsk_logf("net: %08x goes on after %u ms\n", s->iPeer.Address(), now - s->iGotAt);
        s->iQuiet = EFalse; s->iGotAt = now; s->iGot += part.Length(); s->iReads++;
        return part.Length();
        }
    if (s->iStream && (r == KErrEof || (r == KErrDisconnected && !part.Length()))) return 0;
    return VsErrno(r);
    }

int vsk_port_send(intptr_t h, const void* from, size_t size, int, const void* to, unsigned to_size)
    {
    TVsSocket* s = (TVsSocket*)h;
    TPtrC8 part((const TUint8*)from, size);
    TRequestStatus status;
    TSockXfrLength sent;
    if (s->iStream)
        {
        s->iSocket.Send(part, 0, status, sent);
        }
    else
        {
        TInetAddr a = s->iPeer;
        if (to && FromLinux(to, to_size, a) != KErrNone) return -L_EAFNOSUPPORT;
        if (!to && !s->iHasPeer) return -L_EDESTADDRREQ;
        s->iSocket.SendTo(part, a, 0, status, sent);
        }
    User::WaitForRequest(status);
    TInt r = status.Int();
    s->iLast = r;
    if (sent() > 0) s->iSent += sent();
    // (With non-blocking sockets a part may have gone.)
    if (r == KErrNone || (r == KErrWouldBlock && sent() > 0)) return sent() > 0 ? sent() : (int)size;
    return VsErrno(r);
    }

int vsk_port_shutdown(intptr_t h, int how)
    {
    TRequestStatus status;
    ((TVsSocket*)h)->iSocket.Shutdown(how == 0 ? RSocket::EStopInput : how == 1 ? RSocket::EStopOutput : RSocket::ENormal, status);
    User::WaitForRequest(status);
    return 0;
    }

int vsk_port_sockname(intptr_t h, int peer, void* address, unsigned* size)
    {
    TVsSocket* s = (TVsSocket*)h;
    TInetAddr a;
    if (peer)
        {
        if (!s->iHasPeer) return -L_ENOTCONN;
        a = s->iPeer;
        }
    else
        {
        s->iSocket.LocalName(a);
        }
    ToLinux(a, address, size);
    return 0;
    }

int vsk_port_setsockopt(intptr_t h, int level, int name, const void* value, unsigned size)
    {
    if (level == 6 && name == 1 && size >= 4)
        ((TVsSocket*)h)->iSocket.SetOpt(KSoTcpNoDelay, KSolInetTcp, *(const TInt*)value);
    return 0;   // (what else Chromium sets is only for speed or for servers)
    }

int vsk_port_getsockopt(intptr_t h, int level, int name, void* value, unsigned* size)
    {
    TVsSocket* s = (TVsSocket*)h;
    TInt v = 0;
    if (level == 1 && name == 4) { v = s->iError; s->iError = 0; }
    if (level == 1 && name == 3) v = s->iStream ? 1 : 2;
    if (level == 1 && (name == 7 || name == 8)) v = 65536;
    if (*size < 4) return -L_EINVAL;
    *(TInt*)value = v;
    *size = 4;
    return 0;
    }

void vsk_port_socket_watch(intptr_t h, unsigned mask)
    {
    TVsSocket* s = (TVsSocket*)h;
    gLock.Wait();
    if ((s->iWanted & mask) != mask)
        {
        s->iWanted |= mask;
        Queue(s);
        }
    gLock.Signal();
    }

// Names, by the phone's own resolver (its access point knows the servers).
int vsk_port_resolve(const char* aName, void* aAddresses, int aMost)
    {
    TInt r = VsNetStart();
    if (r != KErrNone) return -L_ENETDOWN;
    TBuf<255> name;
    TPtrC8 narrow((const TUint8*)aName);
    if (narrow.Length() > 253) return -L_EINVAL;
    name.Copy(narrow);
    RHostResolver resolver;
    r = resolver.Open(gServer, KAfInet, KProtocolInetUdp, gConnection);
    if (r != KErrNone) { Lost(r); return -L_ENETDOWN; }
    TNameEntry entry;
    int n = 0;
    r = resolver.GetByName(name, entry);
    while (r == KErrNone && n < aMost)
        {
        TInetAddr a(entry().iAddr);
        if (a.Family() == KAfInet || a.IsV4Mapped())
            {
            unsigned size = 16;
            if (a.IsV4Mapped()) a.ConvertToV4();
            ToLinux(a, (char*)aAddresses + 16 * n, &size);
            n++;
            }
        r = resolver.Next(entry);
        }
    resolver.Close();
    if (!n && r == KErrDisconnected) Lost(r);
    return n ? n : r == KErrNotFound || r == -5120 ? 0 : -L_EIO;
    }
