// Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
//
// The program's side of engine/venetium_symbian/shell/vs_app.h: the page's
// picture, what the engine tells, what it is told to do.
#ifndef VENETIUM_BRIDGE_H_
#define VENETIUM_BRIDGE_H_

#include <e32base.h>
#include <fbs.h>
#include "../../engine/venetium_symbian/shell/vs_app.h"

struct TVsEdit;

struct TVsNews   // one VS_APP_tell
    {
    TInt iWhat;
    TInt iTab;
    TInt iA, iB;
    HBufC* iText;   // whoever takes the news deletes it
    TVsEdit* iEdit;
    TVsNews* iNext;
    };

struct TVsEdit   // VS_APP_edit, and its text
    {
    TBool iOpen;
    TRect iRect;
    TInt iFont, iFlags;
    TUint iColor, iGround;
    HBufC* iText;
    };

class MVsBridgeObserver
    {
public:
    virtual void VsInterface(const VsUi& aUi) = 0;   // its pixels are the engine's: only until this returns
    virtual void VsEdit(const TVsEdit& aEdit) = 0;
    virtual void VsEditMore(const TDesC& aText) = 0;
    virtual void VsEditChoose(TInt aAnchor, TInt aCaret, TBool aKeyboard) = 0;
    virtual void VsEditPaste() = 0;
    virtual void VsCopy(const TDesC& aText) = 0;
    virtual void VsExit() = 0;
    virtual void VsPageGone() = 0;
    virtual void VsPictureChanged(const TRect& aRect) = 0;
    virtual void VsFrame(TUint aTexture, const TSize& aSize) = 0;   // drawn by the graphics chip
    virtual void VsNews(const TVsNews& aNews) = 0;
    };

// Lives in the interface's thread; the engine's threads come in through
// Call().
class CVsChip;

class CVsBridge : public CActive
    {
public:
    static CVsBridge* NewL(MVsBridgeObserver& aObserver);
    ~CVsBridge();
    TInt Start(const TDesC& aHome, const char* const* aArguments, TInt aCount);

    void Do(TInt aKind, TInt a = 0, TInt b = 0, TInt c = 0, TInt d = 0);
    void DoText(TInt aKind, const TDesC& aText, TInt a = 0, TInt b = 0);
    // The page's picture, to be drawn between these two.
    CFbsBitmap* LockPicture();
    void UnlockPicture();
    TBool Ready() const { return iEventFd >= 0; }
    void SetChip(CVsChip* aChip) { iChip = aChip; }   // before Start()

private:
    CVsBridge(MVsBridgeObserver& aObserver);
    void ConstructL();
    void RunL();
    void DoCancel() {}
    static long Call(long n, long a, long b, long c, long d, long e, long f);
    static long Drives(VsDrive* aTo, TInt aMost);
    static long OpenFile(const char* aPath, TInt aLength);
    long Canvas(VsCanvas* aCanvas);
    void Present(const TRect& aRect, TUint aTexture, TUint aSize);
    long Shown(TInt aMs);
    void Tell(TInt aWhat, TInt aTab, const char* aText, TInt aLength, TInt a, TInt b, TVsEdit* aEdit = NULL);
    long Next(VsCommand* aCommand);
    long Interface(const VsUi* aUi);
    void Edit(const ::VsEdit* aEdit);
    static HBufC* Wide(const char* aText, TInt aLength);
    void Put(VsCommand* aCommand);
    void Wake();   // with iLock

    static CVsBridge* iThis;
    MVsBridgeObserver& iObserver;
    RThread iThread;        // this one, for others to wake it
    RFastLock iLock;
    RFastLock iPictureLock;
    CFbsBitmap* iPicture;
    CFbsBitmap* iOldPicture; // the engine may still draw into it for a moment
    TRect iDamage;
    CVsChip* iChip;
    TUint iTexture;          // to be shown; the engine waits for that
    TSize iTextureSize;
    TBool iWaits;
    RSemaphore iShownNow;
    TBool iAwake;
    VsUi iUi;                // to be shown; the engine leaves its pixels alone until then
    TBool iUiNew;
    TBool iPageGone;
    // What the engine asks for is done in the order it asks: as news of these kinds.
    enum { ENewsEdit = 1000, ENewsEditMore, ENewsEditChoose, ENewsEditPaste, ENewsCopy, ENewsExit };
    TVsNews* iFirstNews;
    TVsNews** iLastNews;
    volatile TInt iEventFd;
    // Commands: a ring. Moves of a finger replace the one before.
    enum { KRing = 64 };
    VsCommand* iRing[KRing];
    TInt iHead, iTail;
    };

#endif
