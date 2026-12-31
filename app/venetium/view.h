// Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
//
// All of the screen: the page's picture and the interface's over it, which the
// engine draws both (vs_app.h). And the phone's own editor of text, for its
// keyboards: what is seen of the text the engine draws too.
#ifndef VENETIUM_VIEW_H_
#define VENETIUM_VIEW_H_

#include <coecntrl.h>
#include <eikedwob.h>
#include "bridge.h"

class CEikEdwin;
class CVsChip;
class CVsEditor;
class CVsView;

class CVsView : public CCoeControl
    {
public:
    static CVsView* NewL(const TRect& aRect, MObjectProvider* aParent);
    ~CVsView();
    void SetBridge(CVsBridge* aBridge) { iBridge = aBridge; }
    // Fills the window from then on; without it all is drawn by the processor.
    void SetChip(CVsChip* aChip);
    void Frame(TUint aTexture, const TSize& aSize);
    void PictureChanged(const TRect& aRect);
    void PageGone() { iTexture = 0; iPages = EFalse; }
    void Interface(const VsUi& aUi);
    void EditL(const TVsEdit& aEdit);
    void EditMoreL(const TDesC& aText);
    void EditChooseL(TInt aAnchor, TInt aCaret, TBool aKeyboard);
    void EditPasteL();
    // What the browser itself shows, without what other programs lay over it: as
    // CVsChip::Read(). Without a chip: none.
    TBool ReadL(TDes8& aTo);
    CVsChip* Chip() const { return iChip; }
    void SetMessage(const TDesC& aText);
    void TellSize();
    void FingerL(TInt aPhase, const TPoint& aAt);   // as a finger: 0 down, 1 moves, 2 up (remote.h)
    TUint32 DrawTime() { TUint32 t = iDrawTime; iDrawTime = 0; return t; }   // since the last call; 32768 a second
    TInt PicturesShown() const { return iShown; }   // pictures of the page so far
    TInt InterfaceShown() const { return iOvers; }  // and of the interface
    TBool Editing() const { return iEditor != NULL; }

private:
    void Touched();
    static TInt Rested(TAny* aThis);
    CPeriodic* iTouched;
    CVsView() {}
    void ConstructL(const TRect& aRect, MObjectProvider* aParent);
    void SizeChanged();
    void Draw(const TRect& aRect) const;
    void HandlePointerEventL(const TPointerEvent& aEvent);
    void Compose();
    void ComposeBySoftware();
    TBool Seen() const { return iUi.width > 0; }   // the interface has come

    CVsBridge* iBridge;
    CVsChip* iChip;
    CVsEditor* iEditor;
    CFbsBitmap* iAll;        // without a chip: what is on the screen,
    CFbsBitmap* iOver;       // and the interface
    TUint iTexture;          // what the page showed last
    TSize iTextureSize;
    VsUi iUi;
    CFont* iFont;
    TInt iShown, iOvers;
    TUint32 iDrawTime, iBegan;
    TBool iPages;            // something of the page in front has come
    TBuf<160> iMessage;
    };

#endif
