// Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).

#include "bridge.h"
#include "chip.h"
#include "media.h"

#include <apgcli.h>
#include <f32file.h>
#include <utf.h>
#include <string.h>

#include "../../host/kernel/linux_abi.h"
#include "../../host/kernel/vsk.h"
#include "../../host/symbian/engine.h"
#include "../../host/symbian/port.h"

CVsBridge* CVsBridge::iThis;

CVsBridge* CVsBridge::NewL(MVsBridgeObserver& aObserver)
    {
    CVsBridge* self = new (ELeave) CVsBridge(aObserver);
    CleanupStack::PushL(self);
    self->ConstructL();
    CleanupStack::Pop(self);
    return self;
    }

CVsBridge::CVsBridge(MVsBridgeObserver& aObserver)
    : CActive(EPriorityStandard), iObserver(aObserver), iEventFd(-1)
    {
    iLastNews = &iFirstNews;
    CActiveScheduler::Add(this);
    }

void CVsBridge::ConstructL()
    {
    User::LeaveIfError(iShownNow.CreateLocal(0));
    User::LeaveIfError(iThread.Open(RThread().Id()));
    User::LeaveIfError(iLock.CreateLocal());
    User::LeaveIfError(iPictureLock.CreateLocal());
    iStatus = KRequestPending;
    SetActive();
    iThis = this;
    }

CVsBridge::~CVsBridge()
    {
    // (Only at the process's end: the engine's threads go on until then.)
    iThis = NULL;
    if (IsActive() && !iAwake)
        {
        TRequestStatus* status = &iStatus;
        User::RequestComplete(status, KErrCancel);
        }
    Cancel();
    iThread.Close();
    }

TInt CVsBridge::Start(const TDesC& aHome, const char* const* aArguments, TInt aCount)
    {
    gVsAppCall = Call;
    return VsEngineStart(_L("venetium_engine.dll"), aHome, aArguments, aCount);
    }

// The disks one can write to: the phone's own memory, its large one, a card.
// (From the engine's threads: with a session of their own.)
long CVsBridge::Drives(VsDrive* aTo, TInt aMost)
    {
    RFs fs;
    if (fs.Connect() != KErrNone) return 0;
    TDriveList list;
    TInt count = 0;
    if (fs.DriveList(list) == KErrNone)
        for (TInt i = 0; i < KMaxDrives && count < aMost; i++)
            {
            TVolumeInfo volume;
            if (!list[i] || fs.Volume(volume, i) != KErrNone) continue;   // (no card in it)
            const TDriveInfo& drive = volume.iDrive;
            if (drive.iType == EMediaNotPresent || drive.iType == EMediaRom || drive.iType == EMediaRam || drive.iType == EMediaRemote) continue;
            if (drive.iDriveAtt & (KDriveAttRom | KDriveAttRemote | KDriveAttSubsted) || drive.iMediaAtt & (KMediaAttWriteProtected | KMediaAttLocked)) continue;
            if (!(drive.iDriveAtt & KDriveAttLocal)) continue;
            VsDrive& to = aTo[count++];
            to.letter = 'A' + i;
            // (Of C: the phone's file manager shows C:\Data only.)
            strcpy(to.folder, i == EDriveC ? "/x/Data/Venetium" : "/x/Venetium");
            strcpy(to.downloads, i == EDriveC ? "/x/Data/Downloads" : "/x/Downloads");
            to.folder[1] = to.downloads[1] = 'a' + i;
            to.size = volume.iSize;
            to.free = volume.iFree;
            vsk_logf("drive %c: %d MB of %d free, type %d, attributes %x %x\n", to.letter, (TInt)(volume.iFree >> 20), (TInt)(volume.iSize >> 20), drive.iType, drive.iDriveAtt, drive.iMediaAtt);
            }
    fs.Close();
    return count;
    }

// "/e/Downloads/x.jpg": whatever opens such files on this phone does, as if one had
// tapped it in the file manager. (The installer asks the user, and closes this
// program if it is still there when it comes to its files.)
long CVsBridge::OpenFile(const char* aPath, TInt aLength)
    {
    TFileName name;
    if (aLength < 4 || aPath[0] != '/' || aPath[2] != '/') return VsErrno(KErrBadName);
    HBufC* wide = Wide(aPath + 3, aLength - 3);
    if (!wide || wide->Length() + 3 > name.MaxLength()) { delete wide; return VsErrno(KErrBadName); }
    name.Append(aPath[1] & ~32);
    name.Append(_L(":\\"));
    name.Append(*wide);
    delete wide;
    for (TInt i = 0; i < name.Length(); i++) if (name[i] == '/') name[i] = '\\';
    RApaLsSession apps;
    TInt r = apps.Connect();
    TThreadId thread;
    if (r == KErrNone) { r = apps.StartDocument(name, thread); apps.Close(); }
    vsk_logf("opened by the phone: %d\n", r);
    return VsErrno(r);
    }

long CVsBridge::Call(long n, long a, long b, long c, long d, long e, long f)
    {
    CVsBridge* self = iThis;
    if (!self) return -L_ENOSYS;
    switch (n)
        {
        case VS_APP_ready:
            {
            self->iEventFd = a;
            self->iLock.Wait();
            TBool waiting = self->iHead != self->iTail;
            self->Wake();
            self->iLock.Signal();
            // (What was put there before nobody has told it of: the screen's size.)
            unsigned long long one = 1;
            if (waiting) vsk_call(N_write, a, (long)&one, 8, 0, 0, 0);
            return 0;
            }
        case VS_APP_next: return self->Next((VsCommand*)a);
        case VS_APP_canvas: return self->Canvas((VsCanvas*)a);
        case VS_APP_present: self->Present(TRect(TPoint(a, b), TSize(c, d)), e, f); return 0;
        case VS_APP_gl: return self->iChip && self->iChip->ForEngine((VsGl*)a, b) == KErrNone ? 0 : -L_ENOSYS;
        case VS_APP_shown: return self->Shown(a);
        case VS_APP_ui: return self->Interface((const VsUi*)a);
        case VS_APP_edit: self->Edit((const ::VsEdit*)a); return 0;
        case VS_APP_edit_more: self->Tell(ENewsEditMore, 0, (const char*)a, b, 0, 0); return 0;
        case VS_APP_edit_choose: self->Tell(ENewsEditChoose, c, "", 0, a, b); return 0;
        case VS_APP_edit_paste: self->Tell(ENewsEditPaste, 0, "", 0, 0, 0); return 0;
        case VS_APP_copy: self->Tell(ENewsCopy, 0, (const char*)a, Min((TInt)b, 200000), 0, 0); return 0;
        case VS_APP_page_gone: self->iLock.Wait(); self->iPageGone = ETrue; self->Wake(); self->iLock.Signal(); return 0;
        case VS_APP_drives: return Drives((VsDrive*)a, b);
        case VS_APP_open: return OpenFile((const char*)a, b);
        case VS_APP_exit: self->Tell(ENewsExit, 0, "", 0, 0, 0); return 0;
        case VS_APP_tell:
            if (a == VS_TELL_LOADING || a == VS_TELL_ERROR)
                {
                VsMemory m;
                vsk_call(VS_SYS_memory, (long)&m, 0, 0, 0, 0, 0);
                vsk_logf("%u ms: %s %ld; the engine has %u KB, free %u KB\n", User::NTickCount(), a == VS_TELL_ERROR ? "error" : "loading", e, m.mapped / 1024, m.free / 1024);
                }
            self->Tell(a, b, (const char*)c, d, e, f); return 0;
        }
    if (n >= VS_APP_sound_open && n <= VS_APP_film_close) return VsMedia(n, a, b, c, d, e);
    return -L_ENOSYS;
    }

void CVsBridge::Wake()
    {
    if (iAwake) return;
    iAwake = ETrue;
    TRequestStatus* status = &iStatus;
    iThread.RequestComplete(status, KErrNone);
    }

// ---- the picture: the engine draws right into the bitmap ----------------------------------------

long CVsBridge::Canvas(VsCanvas* aCanvas)
    {
    // (The engine's thread: CFbsBitmap wants a session with the font and bitmap
    // server in each thread that makes one.)
    if (!RFbsSession::GetSession() && RFbsSession::Connect() != KErrNone) return -L_ENOMEM;
    CFbsBitmap* fresh = new CFbsBitmap;
    if (!fresh) return -L_ENOMEM;
    TInt r = fresh->Create(TSize(aCanvas->width, aCanvas->height), EColor16MU);
    if (r != KErrNone) { delete fresh; vsk_logf("canvas: %d\n", r); return -L_ENOMEM; }
    aCanvas->pixels = fresh->DataAddress();
    aCanvas->stride = fresh->DataStride();
    memset(aCanvas->pixels, 0xff, aCanvas->stride * aCanvas->height);
    iPictureLock.Wait();
    delete iOldPicture;
    iOldPicture = iPicture;
    iPicture = fresh;
    iPictureLock.Signal();
    return 0;
    }

CFbsBitmap* CVsBridge::LockPicture() { iPictureLock.Wait(); return iPicture; }
void CVsBridge::UnlockPicture() { iPictureLock.Signal(); }

long CVsBridge::Shown(TInt aMs)
    {
    iLock.Wait();
    TBool wait = iTexture != 0;
    iWaits = wait;
    iLock.Signal();
    if (!wait) return 1;
    if (iShownNow.Wait(aMs * 1000) == KErrNone) return 1;
    iLock.Wait();
    // (It may have been shown just now: then its signal is there already.)
    TBool still = iWaits;
    iWaits = EFalse;
    iLock.Signal();
    if (!still) iShownNow.Wait();
    return !still;
    }

void CVsBridge::Present(const TRect& aRect, TUint aTexture, TUint aSize)
    {
    iLock.Wait();
    iTexture = aTexture;
    iTextureSize = TSize(aSize >> 16, aSize & 0xffff);
    if (iDamage.IsEmpty()) iDamage = aRect; else iDamage.BoundingRect(aRect);
    Wake();
    iLock.Signal();
    }

// ---- the interface ------------------------------------------------------------------------------------

long CVsBridge::Interface(const VsUi* aUi)
    {
    iLock.Wait();
    TBool taken = !iUiNew;
    if (aUi && taken)
        {
        iUi = *aUi;
        iUiNew = ETrue;
        Wake();
        }
    iLock.Signal();
    return taken;
    }

void CVsBridge::Edit(const ::VsEdit* aEdit)
    {
    TVsEdit* edit = new TVsEdit;
    if (!edit) return;
    Mem::FillZ(edit, sizeof *edit);
    if (aEdit)
        {
        edit->iOpen = ETrue;
        edit->iRect = TRect(TPoint(aEdit->x, aEdit->y), TSize(aEdit->width, aEdit->height));
        edit->iFont = aEdit->font;
        edit->iFlags = aEdit->flags;
        edit->iColor = aEdit->color;
        edit->iGround = aEdit->ground;
        edit->iText = Wide(aEdit->text, aEdit->length);
        }
    Tell(ENewsEdit, 0, "", 0, 0, 0, edit);
    }

HBufC* CVsBridge::Wide(const char* aText, TInt aLength)
    {
    if (aLength <= 0) return NULL;
    HBufC* wide = HBufC::New(aLength);
    if (wide)
        {
        TPtr to = wide->Des();
        CnvUtfConverter::ConvertToUnicodeFromUtf8(to, TPtrC8((const TUint8*)aText, aLength));
        }
    return wide;
    }

// ---- news ---------------------------------------------------------------------------------------------

void CVsBridge::Tell(TInt aWhat, TInt aTab, const char* aText, TInt aLength, TInt a, TInt b, TVsEdit* aEdit)
    {
    TVsNews* news = new TVsNews;
    if (!news) { if (aEdit) { delete aEdit->iText; delete aEdit; } return; }
    news->iWhat = aWhat; news->iTab = aTab; news->iA = a; news->iB = b; news->iText = NULL; news->iEdit = aEdit; news->iNext = NULL;
    news->iText = Wide(aText, aWhat == ENewsCopy ? aLength : Min(aLength, 4096));
    iLock.Wait();
    *iLastNews = news;
    iLastNews = &news->iNext;
    Wake();
    iLock.Signal();
    }

void CVsBridge::RunL()
    {
    iLock.Wait();
    TRect damage = iDamage;
    iDamage = TRect();
    TUint texture = iTexture;
    TSize size = iTextureSize;
    TVsNews* news = iFirstNews;
    TBool gone = iPageGone;
    iPageGone = EFalse;
    iFirstNews = NULL;
    iLastNews = &iFirstNews;
    iStatus = KRequestPending;
    SetActive();
    iAwake = EFalse;
    iLock.Signal();
    while (news)
        {
        TVsNews* next = news->iNext;
        switch (news->iWhat)
            {
            case ENewsEdit: iObserver.VsEdit(*news->iEdit); break;
            case ENewsEditMore: iObserver.VsEditMore(news->iText ? (const TDesC&)*news->iText : KNullDesC()); break;
            case ENewsEditChoose: iObserver.VsEditChoose(news->iA, news->iB, news->iTab); break;
            case ENewsEditPaste: iObserver.VsEditPaste(); break;
            case ENewsCopy: if (news->iText) iObserver.VsCopy(*news->iText); break;
            case ENewsExit: iObserver.VsExit(); break;
            default: iObserver.VsNews(*news); break;
            }
        if (news->iEdit) { delete news->iEdit->iText; delete news->iEdit; }
        delete news->iText;
        delete news;
        news = next;
        }
    if (gone) iObserver.VsPageGone();
    if (iUiNew)   // (Set by the engine's thread, taken back by this one alone.)
        {
        iObserver.VsInterface(iUi);
        iLock.Wait();
        iUiNew = EFalse;
        iLock.Signal();
        }
    if (texture)
        {
        iObserver.VsFrame(texture, size);
        iLock.Wait();
        iTexture = 0;
        TBool waits = iWaits;
        iWaits = EFalse;
        iLock.Signal();
        if (waits) iShownNow.Signal();
        }
    else if (!damage.IsEmpty()) iObserver.VsPictureChanged(damage);
    }

// ---- commands -------------------------------------------------------------------------------------------

void CVsBridge::Put(VsCommand* aCommand)
    {
    iLock.Wait();
    TInt before = (iTail + KRing - 1) % KRing;
    if (aCommand->kind == VS_DO_TOUCH && aCommand->a == 1 && iHead != iTail && iRing[before]->kind == VS_DO_TOUCH
        && iRing[before]->a == 1 && iRing[before]->d == aCommand->d)
        {
        delete iRing[before];
        iRing[before] = aCommand;
        }
    else if ((iTail + 1) % KRing == iHead)
        {
        delete aCommand;   // the engine has not taken any for long
        }
    else
        {
        iRing[iTail] = aCommand;
        iTail = (iTail + 1) % KRing;
        }
    iLock.Signal();
    if (iEventFd >= 0)
        {
        unsigned long long one = 1;
        vsk_call(N_write, iEventFd, (long)&one, 8, 0, 0, 0);
        }
    }

long CVsBridge::Next(VsCommand* aCommand)
    {
    iLock.Wait();
    VsCommand* first = NULL;
    if (iHead != iTail)
        {
        first = iRing[iHead];
        iHead = (iHead + 1) % KRing;
        }
    iLock.Signal();
    if (!first) return 0;
    memcpy(aCommand, first, sizeof *aCommand);
    delete first;
    return 1;
    }

void CVsBridge::Do(TInt aKind, TInt a, TInt b, TInt c, TInt d)
    {
    VsCommand* command = new VsCommand;
    if (!command) return;
    command->kind = aKind; command->a = a; command->b = b; command->c = c; command->d = d;
    command->time_ms = User::NTickCount();
    command->length = 0;
    Put(command);
    }

void CVsBridge::DoText(TInt aKind, const TDesC& aText, TInt a, TInt b)
    {
    VsCommand* command = new VsCommand;
    if (!command) return;
    command->kind = aKind; command->a = a; command->b = b; command->c = command->d = 0;
    command->time_ms = User::NTickCount();
    TPtr8 to((TUint8*)command->text, VS_COMMAND_TEXT);
    CnvUtfConverter::ConvertFromUnicodeToUtf8(to, aText);
    command->length = to.Length();
    Put(command);
    }
