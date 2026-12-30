// Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).

#include "remote.h"
#include "chip.h"
#include "media.h"

#include <aknappui.h>
#include <coemain.h>
#include <fbs.h>
#include <utf.h>
#include <w32std.h>

#include "../../host/kernel/vsk.h"
#include "../../host/symbian/port.h"
#include "view.h"

_LIT(KAsked, "E:\\Venetium\\remote");
_LIT(KLines, "E:\\Venetium\\do.txt");
_LIT(KShot, "E:\\Venetium\\shot.raw");
_LIT(KOwnShot, "E:\\Venetium\\own.raw");
_LIT(KShotPart, "E:\\Venetium\\shot.part");
const TInt kPause = 300000;

CVsRemote* CVsRemote::NewL(CVsBridge& aBridge, CVsView& aView)
    {
    CVsRemote* self = new (ELeave) CVsRemote(aBridge, aView);
    CleanupStack::PushL(self);
    self->ConstructL();
    User::LeaveIfError(self->iFs.Connect());
    TEntry entry;
    if (self->iFs.Entry(KAsked, entry) != KErrNone)
        {
        CleanupStack::PopAndDestroy(self);
        return NULL;
        }
    CActiveScheduler::Add(self);
    self->After(kPause);
    CleanupStack::Pop(self);
    vsk_logf("remote: listening\n");
    return self;
    }

CVsRemote::~CVsRemote()
    {
    Cancel();
    delete iLines;
    iFs.Close();
    }

void CVsRemote::RunL()
    {
    // The light stays on and the phone does not lock while a PC tries things.
    User::ResetInactivityTime();
    if (iSteps)
        {
        // (By the clock: a timer here comes 30 times a second at best.)
        iStep = Min(iSteps, (TInt)(User::NTickCount() - iBegan) / 16 + 1);
        TPoint at(iFrom.iX + (iTo.iX - iFrom.iX) * iStep / iSteps, iFrom.iY + (iTo.iY - iFrom.iY) * iStep / iSteps);
        // (The timer first: a tap may open a dialog, which comes back when it closes.)
        TBool up = iStep == iSteps;
        if (up) iSteps = 0;
        After(up ? 50000 : 16000);
        iView.FingerL(up ? 2 : 1, at);
        if (up)
            {
            if (iTo != iFrom) VsThreadTimes(ETrue);
            if (iTo != iFrom) vsk_logf("remote: drawing took %u ms\n", iView.DrawTime() / 33);
            if (iTo != iFrom) vsk_logf("remote: %d pictures, %d of the interface in %u ms\n", iView.PicturesShown() - iShown, iView.InterfaceShown() - iOvers, User::NTickCount() - iBegan);
            }
        return;
        }
    if (!iLines)
        {
        RFile file;
        TInt size = 0;
        if (file.Open(iFs, KLines, EFileRead | EFileShareExclusive) == KErrNone)
            {
            if (file.Size(size) == KErrNone && size > 0)
                {
                iLines = HBufC8::NewL(size);
                TPtr8 p = iLines->Des();
                file.Read(p);
                iAt = 0;
                }
            file.Close();
            if (iLines) iFs.Delete(KLines);
            }
        }
    TInt pause = kPause;
    if (iLines)
        {
        TPtrC8 rest = iLines->Mid(iAt);
        TInt end = rest.Locate('\n');
        TPtrC8 line = end < 0 ? rest : rest.Left(end);
        iAt += line.Length() + 1;
        if (line.Length() && line[line.Length() - 1] == '\r') line.Set(line.Left(line.Length() - 1));
        TInt64 wait = 0;
        if (line.Left(5) == _L8("wait ") && TLex8(line.Mid(5)).Val(wait) == KErrNone) pause = Max(1000, (TInt)wait * 1000);
        else
            {
            TRAPD(r, DoL(line));
            vsk_logf("remote: %.*s: %d\n", Min(line.Length(), 80), line.Ptr(), r);
            pause = iSteps ? 16000 : 50000;
            }
        if (iAt >= iLines->Length()) { delete iLines; iLines = NULL; }
        }
    After(pause);
    }

void CVsRemote::DoL(const TDesC8& aLine)
    {
    TInt space = aLine.Locate(' ');
    TPtrC8 word = space < 0 ? TPtrC8(aLine) : aLine.Left(space);
    TPtrC8 rest = space < 0 ? TPtrC8(KNullDesC8) : aLine.Mid(space + 1);
    TInt n[5] = {0, 0, 0, 0, 0};
    TLex8 lex(rest);
    for (TInt i = 0; i < 5; i++) { lex.SkipSpace(); if (lex.Val(n[i]) != KErrNone) break; }
    HBufC* text = HBufC::NewLC(rest.Length() + 1);
    TPtr wide = text->Des();
    CnvUtfConverter::ConvertToUnicodeFromUtf8(wide, rest);
    if (word == _L8("load")) iBridge.DoText(VS_DO_LOAD, wide);
    else if (word == _L8("text")) iBridge.DoText(VS_DO_TEXT, wide);
    else if (word == _L8("field")) iBridge.DoText(VS_DO_FIELD, wide);
    else if (word == _L8("chip")) { VsChipMemory("asked"); VsHeapTell("asked"); }
    else if (word == _L8("js")) iBridge.DoText(VS_DO_SCRIPT, wide);
    else if (word == _L8("go")) iBridge.Do(VS_DO_GO, n[0]);
    else if (word == _L8("key")) { iBridge.Do(VS_DO_KEY, n[0], 1); iBridge.Do(VS_DO_KEY, n[0], 0); }
    else if (word == _L8("ui")) iBridge.DoText(VS_DO_UI, wide);
    else if (word == _L8("back")) iBridge.Do(VS_DO_BACK);
    else if (word == _L8("type")) iView.EditMoreL(wide);
    else if (word == _L8("enter")) iBridge.Do(VS_DO_EDIT_ENTER);
    else if (word == _L8("quit")) iBridge.Do(VS_DO_QUIT);
    else if (word == _L8("shot")) { OwnShotL(); ShotL(); }
    else if (word == _L8("state"))
        {
        VsThreadTimes(ETrue);
        VsNetTell();
        VsTellCode();
        static TInt before;
        const TInt shown = iView.PicturesShown() - before;
        before += shown;
        vsk_logf("  %d pictures shown, which took %d ms\n", shown, iView.DrawTime() / 33);
        }
    else if (word == _L8("fall")) User::Panic(_L("asked to"), n[0]);
    else if (word == _L8("where")) VsTellWhere();
    else if (word == _L8("memory")) { vsk_call(VS_SYS_memory_tell, 0, 0, 0, 0, 0, 0); iBridge.Do(VS_DO_MEMORY); }
    else if (word == _L8("turn")) ((CAknAppUi*)CCoeEnv::Static()->AppUi())->SetOrientationL(n[0] ? CAknAppUiBase::EAppUiOrientationLandscape : CAknAppUiBase::EAppUiOrientationPortrait);
    else if (word == _L8("tap") || word == _L8("hold") || word == _L8("swipe"))
        {
        iFrom = TPoint(n[0], n[1]);
        iTo = word == _L8("swipe") ? TPoint(n[2], n[3]) : iFrom;
        iSteps = word == _L8("tap") ? 4 : word == _L8("hold") ? 60 : Max(2, n[4] / 16);
        iStep = 0;
        iShown = iView.PicturesShown();
        iOvers = iView.InterfaceShown();
        iBegan = User::NTickCount();
        VsThreadTimes(EFalse);
        iView.DrawTime();
        iView.FingerL(0, iFrom);
        }
    else if (word.Length()) User::Leave(KErrNotSupported);
    CleanupStack::PopAndDestroy(text);
    }

// "VOWN WIDTH HEIGHT\n" and the pixels, 4 bytes each, red first, the lowest row first.
void CVsRemote::OwnShotL()
    {
    TSize size = iView.Rect().Size();
    HBufC8* pixels = HBufC8::NewLC(size.iWidth * size.iHeight * 4);
    TPtr8 p = pixels->Des();
    if (iView.ReadL(p))
        {
        RFile file;
        User::LeaveIfError(file.Replace(iFs, KOwnShot, EFileWrite));
        TBuf8<40> head;
        head.Format(_L8("VOWN %d %d\n"), size.iWidth, size.iHeight);
        file.Write(head);
        file.Write(p);
        file.Close();
        }
    CleanupStack::PopAndDestroy(pixels);
    }

// "VSHOT WIDTH HEIGHT\n" and the pixels, 4 bytes each, blue first.
void CVsRemote::ShotL()
    {
    CWsScreenDevice* screen = CCoeEnv::Static()->ScreenDevice();
    TSize size = screen->SizeInPixels();
    CFbsBitmap* picture = new (ELeave) CFbsBitmap;
    CleanupStack::PushL(picture);
    User::LeaveIfError(picture->Create(size, EColor16MU));
    User::LeaveIfError(screen->CopyScreenToBitmap(picture));
    RFile file;
    User::LeaveIfError(file.Replace(iFs, KShotPart, EFileWrite));
    CleanupClosePushL(file);
    TBuf8<40> head;
    head.Format(_L8("VSHOT %d %d\n"), size.iWidth, size.iHeight);
    file.Write(head);
    const TInt row = size.iWidth * 4;
    picture->LockHeap();
    const TUint8* data = (const TUint8*)picture->DataAddress();
    const TInt stride = picture->DataStride();
    TInt r = KErrNone;
    for (TInt y = 0; y < size.iHeight && r == KErrNone; y++) r = file.Write(TPtrC8(data + y * stride, row));
    picture->UnlockHeap();
    CleanupStack::PopAndDestroy(2, picture);
    User::LeaveIfError(r);
    iFs.Replace(KShotPart, KShot);
    }
