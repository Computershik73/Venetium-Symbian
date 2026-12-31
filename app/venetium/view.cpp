// Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).

#include "view.h"
#include "media.h"
#include "chip.h"

#include <aknedsts.h>
#include <aknedstsobs.h>
#include <aknenv.h>
#include <aknutils.h>
#include <baclipb.h>
#include <avkon.hrh>
#include <txtglobl.h>
#include <coemain.h>
#include <eikedwin.h>
#include <eikenv.h>
#include <fepbase.h>
#include <gdi.h>
#include <gulbordr.h>
#include <gulfont.h>
#include <txtfrmat.h>
#include <w32std.h>

#include "../../host/kernel/vsk.h"
#include "../../host/symbian/port.h"

namespace {

TRgb Rgb(TUint aColor) { return TRgb((aColor >> 16) & 255, (aColor >> 8) & 255, aColor & 255); }

}  // namespace

// ---- the phone's editor -----------------------------------------------------------------------------------

// For the phone's keyboards: it has the text, and what of it is chosen. All that is seen
// and touched is the engine's (vs_field.cc), so its window is one pixel of the field.
// Both tell each other of each change.
class CVsEditor : public CCoeControl, public MEikEdwinObserver
    {
public:
    CVsEditor(CVsBridge& aBridge) : iBridge(aBridge) {}
    ~CVsEditor();
    void ConstructL(const TVsEdit& aEdit, CCoeControl& aParent);
    void PlaceL(const TVsEdit& aEdit);
    void SetTextL(const TDesC& aText, TBool aAll);
    void MoreL(const TDesC& aText);
    void ChooseL(TInt aAnchor, TInt aCaret, TBool aKeyboard);
    void PasteL();
    void OpenKeyboard();
    TKeyResponse OfferKeyEventL(const TKeyEvent& aEvent, TEventCode aType);
private:
    TInt CountComponentControls() const { return iEdwin ? 1 : 0; }
    CCoeControl* ComponentControl(TInt) const { return iEdwin; }
    void Draw(const TRect& aRect) const;
    void FocusChanged(TDrawNow aDrawNow);
    TCoeInputCapabilities InputCapabilities() const { return iEdwin->InputCapabilities(); }
    void HandlePointerEventL(const TPointerEvent&) {}
    void HandleEdwinEventL(CEikEdwin* aEdwin, TEdwinEvent aEvent);
    void Tell();
    void TellChosen();
    CAknEdwinState* State();
    static TInt Look(TAny* aThis) { ((CVsEditor*)aThis)->TellChosen(); return ETrue; }
    CVsBridge& iBridge;
    CEikEdwin* iEdwin;
    TRgb iGround;
    TInt iFlags;
    TBool iSetting;
    CFont* iFont;
    CPeriodic* iLater;
    CPeriodic* iLook;
    TCursorSelection iTold;
    TInt iTries;
    static TInt Open(TAny* aThis);
    };

CVsEditor::~CVsEditor()
    {
    delete iLater;
    delete iLook;
    delete iEdwin;
    if (iFont) iCoeEnv->ScreenDevice()->ReleaseFont(iFont);
    }

void CVsEditor::ConstructL(const TVsEdit& aEdit, CCoeControl& aParent)
    {
    CreateWindowL(&aParent);
    SetMopParent(&aParent);
    Window().SetRequiredDisplayMode(EColor16MU);
    iFlags = aEdit.iFlags;
    const TBool lines = iFlags & VS_EDIT_LINES;
    iEdwin = new (ELeave) CEikEdwin;
    iEdwin->SetContainerWindowL(*this);
    iEdwin->SetMopParent(this);
    iEdwin->ConstructL(lines ? 0 : EEikEdwinNoLineOrParaBreaks, 0, 2000, lines ? 0 : 1);
    iEdwin->SetBorder(TGulBorder::ENone);
    iEdwin->SetAllowUndo(EFalse);
    // (Belle's own buttons to copy and cut would come up beside the engine's.)
    iEdwin->EnableCcpuSupportL(EFalse);
    TInt flags = EAknEditorFlagEnablePartialScreen;
    if (iFlags & VS_EDIT_ADDRESS)
        {
        flags |= EAknEditorFlagNoT9;
        iEdwin->SetAknEditorCase(EAknEditorLowerCase);
        iEdwin->SetAknEditorPermittedCaseModes(EAknEditorAllCaseModes);
        }
    iEdwin->SetAknEditorFlags(flags);
    PlaceL(aEdit);
    iEdwin->AddEdwinObserverL(this);
    ActivateL();
    // (Not all that moves its caret tells of it.)
    iLook = CPeriodic::NewL(CActive::EPriorityLow);
    iLook->Start(250000, 250000, TCallBack(Look, this));
    }

void CVsEditor::PlaceL(const TVsEdit& aEdit)
    {
    iGround = Rgb(aEdit.iGround);
    Window().SetBackgroundColor(iGround);
    // The font as Avkon sets it for its own editors, which makes it smooth; and the
    // colour into what it has made.
    CWsScreenDevice* screen = iCoeEnv->ScreenDevice();
    TFontSpec spec = CEikonEnv::Static()->NormalFont()->FontSpecInTwips();
    // (The engine's font of so many pixels has letters as high as Symbian's of a
    // tenth more.)
    spec.iHeight = aEdit.iFont * 11 / 10;
    spec.iFontStyle.SetBitmapType(EAntiAliasedGlyphBitmap);
    if (iFont) screen->ReleaseFont(iFont);
    iFont = NULL;
    User::LeaveIfError(screen->GetNearestFontToDesignHeightInPixels(iFont, spec));
    const TInt wide = aEdit.iRect.Width(), high = aEdit.iRect.Height();
    const TBool lines = iFlags & VS_EDIT_LINES;
    const TInt step = iFont->HeightInPixels() + 3;
    const TInt base = lines ? iFont->AscentInPixels() + 1 : (high + iFont->AscentInPixels() - iFont->DescentInPixels()) / 2;
    AknLayoutUtils::LayoutEdwin(iEdwin, TRect(TSize(wide, high)), ELatinPlain12, 215, 0, 0, base, wide, ELayoutAlignLeft, lines ? Max(1, high / step) : 1, lines ? base + step : 0, iFont);
    CGlobalText* text = static_cast<CGlobalText*>(iEdwin->Text());
    CCharFormatLayer* layer = CONST_CAST(CCharFormatLayer*, text->GlobalCharFormatLayer());
    if (layer)
        {
        TCharFormat format;
        TCharFormatMask mask;
        layer->Sense(format, mask);
        // (Its style says "smooth", which no mask of a format's can say. The size is
        // that of the least font Avkon has, whatever font it was given.)
        format.iFontSpec.iHeight = iFont->FontSpecInTwips().iHeight;
        mask.SetAttrib(EAttFontHeight);
        format.iFontPresentation.iTextColor = TLogicalRgb(Rgb(aEdit.iColor));
        mask.SetAttrib(EAttColor);
        layer->SetL(format, mask);
        }
    CParaFormatLayer* para = CONST_CAST(CParaFormatLayer*, text->GlobalParaFormatLayer());
    if (para)
        {
        // (And its lines are as high as that font's: tails of letters were cut off.)
        CParaFormat* format = CParaFormat::NewLC();
        TParaFormatMask mask;
        para->SenseL(format, mask);
        format->iLineSpacingControl = CParaFormat::ELineSpacingAtLeastInTwips;
        format->iLineSpacingInTwips = screen->VerticalPixelsToTwips(iFont->HeightInPixels() + 2);
        mask.SetAttrib(EAttLineSpacing);
        mask.SetAttrib(EAttLineSpacingControl);
        para->SetL(format, mask);
        CleanupStack::PopAndDestroy(format);
        }
    iEdwin->SetBackgroundColorL(iGround);
    iEdwin->SetSkinBackgroundControlContextL(NULL);
    const TInt line = iFont->HeightInPixels() + 4;
    iEdwin->SetExtent(TPoint(0, lines ? 0 : (high - line) / 2), TSize(wide, lines ? high : line));
    vsk_logf("editor: a line of %d in %d, font %d high (%d twips)\n", line, high, iFont->HeightInPixels(), iFont->FontSpecInTwips().iHeight);
    SetRect(TRect(aEdit.iRect.iTl, TSize(1, 1)));
    if (IsActivated()) DrawDeferred();
    }

void CVsEditor::SetTextL(const TDesC& aText, TBool aAll)
    {
    iSetting = ETrue;
    TRAPD(r, iEdwin->SetTextL(&aText); iEdwin->HandleTextChangedL(); if (aAll) iEdwin->SelectAllL(); else iEdwin->SetCursorPosL(aText.Length(), EFalse));
    iSetting = EFalse;
    iTold = iEdwin->Selection();
    User::LeaveIfError(r);
    }

void CVsEditor::ChooseL(TInt aAnchor, TInt aCaret, TBool aKeyboard)
    {
    const TInt most = iEdwin->TextLength();
    iSetting = ETrue;
    TRAPD(r, iEdwin->SetSelectionL(Max(0, Min(aCaret, most)), Max(0, Min(aAnchor, most))));
    iSetting = EFalse;
    iTold = iEdwin->Selection();
    User::LeaveIfError(r);
    CAknEdwinState* state = State();
    if (state) TRAP_IGNORE(state->ReportAknEdStateEventL(MAknEdStateObserver::EAknCursorPositionChanged));
    if (aKeyboard) Open(this);
    }

void CVsEditor::PasteL()
    {
    CClipboard* board = CClipboard::NewForReadingLC(iCoeEnv->FsSession());
    CPlainText* text = CPlainText::NewL();
    CleanupStack::PushL(text);
    text->PasteFromStoreL(board->Store(), board->StreamDictionary(), 0);
    const TInt length = Min(text->DocumentLength(), 2000);
    HBufC* more = HBufC::NewLC(length);
    TPtr to = more->Des();
    text->Extract(to, 0, length);
    if (!(iFlags & VS_EDIT_LINES))
        {
        for (TInt i = 0; i < to.Length(); i++) if (to[i] == CEditableText::EParagraphDelimiter || to[i] == CEditableText::ELineBreak || to[i] < 32) to[i] = ' ';
        to.Trim();
        }
    if (to.Length()) MoreL(to);
    CleanupStack::PopAndDestroy(3, board);
    }

void CVsEditor::MoreL(const TDesC& aText)
    {
    TCursorSelection chosen = iEdwin->Selection();
    iEdwin->InsertDeleteCharsL(chosen.LowerPos(), aText, chosen);
    iEdwin->SetCursorPosL(chosen.LowerPos() + aText.Length(), EFalse);
    iEdwin->HandleTextChangedL();
    Tell();
    }

// (An editor opens the keyboard when it is touched; this one, when it is there: once
// the phone's input has heard that it has the focus.)
void CVsEditor::OpenKeyboard()
    {
    iTries = 0;
    delete iLater;
    iLater = CPeriodic::New(CActive::EPriorityLow);
    if (iLater) iLater->Start(150000, 500000, TCallBack(Open, this));
    }

CAknEdwinState* CVsEditor::State()
    {
    MCoeFepAwareTextEditor* editor = iEdwin->InputCapabilities().FepAwareTextEditor();
    MCoeFepAwareTextEditor_Extension1* more = editor ? editor->Extension1() : NULL;
    return more ? static_cast<CAknEdwinState*>(more->State(KNullUid)) : NULL;
    }

TInt CVsEditor::Open(TAny* aThis)
    {
    CVsEditor* self = (CVsEditor*)aThis;
    CAknEdwinState* state = self->State();
    TInt r = KErrNotFound;
    if (state) TRAP(r, state->ReportAknEdStateEventL(MAknEdStateObserver::EAknActivatePenInputRequest));
    vsk_logf("editor: the keyboard is asked for: %d\n", r);
    if (self->iLater) self->iLater->Cancel();
    return EFalse;
    }

void CVsEditor::Draw(const TRect& aRect) const
    {
    CWindowGc& gc = SystemGc();
    gc.SetPenStyle(CGraphicsContext::ENullPen);
    gc.SetBrushStyle(CGraphicsContext::ESolidBrush);
    gc.SetBrushColor(iGround);
    gc.DrawRect(aRect);
    }

void CVsEditor::FocusChanged(TDrawNow aDrawNow) { iEdwin->SetFocus(IsFocused(), aDrawNow); }

void CVsEditor::HandleEdwinEventL(CEikEdwin*, TEdwinEvent aEvent)
    {
    if (iSetting) return;
    if (aEvent == EEventTextUpdate) Tell();
    else if (aEvent == EEventNavigation) TellChosen();
    }

void CVsEditor::TellChosen()
    {
    const TCursorSelection now = iEdwin->Selection();
    if (now.iCursorPos == iTold.iCursorPos && now.iAnchorPos == iTold.iAnchorPos) return;
    iTold = now;
    iBridge.Do(VS_DO_EDIT_CHOSEN, now.iAnchorPos, now.iCursorPos);
    }

void CVsEditor::Tell()
    {
    HBufC* text = iEdwin->GetTextInHBufL();
    if (!text) { iBridge.DoText(VS_DO_EDITED, KNullDesC); return; }
    // (Its ends of lines are the paragraphs' and the lines' own.)
    TPtr p = text->Des();
    for (TInt i = 0; i < p.Length(); i++) if (p[i] == CEditableText::EParagraphDelimiter || p[i] == CEditableText::ELineBreak) p[i] = '\n';
    iTold = iEdwin->Selection();
    iBridge.DoText(VS_DO_EDITED, *text, iTold.iAnchorPos, iTold.iCursorPos);
    delete text;
    }

TKeyResponse CVsEditor::OfferKeyEventL(const TKeyEvent& aEvent, TEventCode aType)
    {
    if (aType == EEventKey && (aEvent.iCode == EKeyEnter || aEvent.iCode == EKeyDevice3) && !(iFlags & VS_EDIT_LINES))
        {
        Tell();
        iBridge.Do(VS_DO_EDIT_ENTER);
        return EKeyWasConsumed;
        }
    if (aType == EEventKey && aEvent.iCode == EKeyEscape)
        {
        iBridge.Do(VS_DO_EDIT_END);
        return EKeyWasConsumed;
        }
    const TKeyResponse taken = iEdwin->OfferKeyEventL(aEvent, aType);
    TellChosen();
    return taken;
    }

// ---- the view -----------------------------------------------------------------------------------------------------

CVsView* CVsView::NewL(const TRect& aRect, MObjectProvider* aParent)
    {
    CVsView* self = new (ELeave) CVsView;
    CleanupStack::PushL(self);
    self->ConstructL(aRect, aParent);
    CleanupStack::Pop(self);
    return self;
    }

void CVsView::ConstructL(const TRect& aRect, MObjectProvider* aParent)
    {
    iBegan = User::NTickCount();
    CreateWindowL();
    SetMopParent(aParent);
    EnableDragEvents();
    Window().SetRequiredDisplayMode(EColor16MU);
    Window().SetPointerGrab(ETrue);
    Window().EnableAdvancedPointers();
    TFontSpec spec = iEikonEnv->NormalFont()->FontSpecInTwips();
    TFontSpec s(spec);
    s.iHeight = 21;
    s.iFontStyle.SetBitmapType(EAntiAliasedGlyphBitmap);
    User::LeaveIfError(iCoeEnv->ScreenDevice()->GetNearestFontToDesignHeightInPixels(iFont, s));
    SetRect(aRect);
    ActivateL();
    }

CVsView::~CVsView()
    {
    delete iTouched;
    if (iChip) iChip->SetWindow(NULL);
    if (iEditor) { iEikonEnv->EikAppUi()->RemoveFromStack(iEditor); delete iEditor; }
    delete iAll;
    delete iOver;
    if (iFont) iCoeEnv->ScreenDevice()->ReleaseFont(iFont);
    }

void CVsView::SetChip(CVsChip* aChip)
    {
    iChip = aChip;
    iChip->SetWindow(&Window());
    }

// How many hundredths of a pixel a point of the interface has: as large as on an
// iPhone, but so that 300 of them are beside each other on the shorter side.
void CVsView::TellSize()
    {
    if (!iBridge) return;
    TSize size = Rect().Size();
    gVsUpright = size.iHeight > size.iWidth;
    TSize twips = iCoeEnv->ScreenDevice()->SizeInTwips();
    TInt wide = Max(1, Min(twips.iWidth, twips.iHeight));
    TInt side = Min(size.iWidth, size.iHeight);
    TInt dense = side * 1440 / wide;   // pixels an inch
    TInt scale = Max(100, Min(300, Min(dense * 100 / 153, side * 100 / 300)));
    vsk_logf("screen: %d x %d, %d an inch, scale %d\n", size.iWidth, size.iHeight, dense, scale);
    iBridge->Do(VS_DO_RESIZE, size.iWidth, size.iHeight, scale);
    }

void CVsView::SizeChanged()
    {
    if (iChip)
        {
        // (A surface has the size its window had.)
        iChip->SetWindow(NULL);
        iChip->SetWindow(&Window());
        }
    delete iAll; iAll = NULL;
    TellSize();
    Compose();
    }

void CVsView::Frame(TUint aTexture, const TSize& aSize)
    {
    iShown++;
    iTexture = aTexture;
    iTextureSize = aSize;
    if (iUi.page_width > 0) Compose();
    }

void CVsView::PictureChanged(const TRect&)
    {
    iShown++;
    iPages = ETrue;
    if (iUi.page_width > 0) Compose();
    }

// The interface, and where the page is, are others now.
void CVsView::Interface(const VsUi& aUi)
    {
    if (!Seen()) vsk_logf("the interface is there after %d ms\n", (TInt)(User::NTickCount() - iBegan));
    iUi = aUi;
    iOvers++;
    if (iMessage.Length()) { iMessage.Zero(); Window().Invalidate(); }
    if (iChip) iChip->TakeInterface(aUi);
    else if (aUi.new_width > 0 && aUi.new_height > 0)
        {
        TSize size(aUi.width, aUi.height);
        if (!iOver || iOver->SizeInPixels() != size)
            {
            delete iOver;
            iOver = new CFbsBitmap;
            if (!iOver || iOver->Create(size, EColor16MAP) != KErrNone) { delete iOver; iOver = NULL; return; }
            }
        TUint8* to = (TUint8*)iOver->DataAddress();
        TInt stride = iOver->DataStride();
        for (TInt y = aUi.y; y < aUi.y + aUi.new_height; y++)
            Mem::Copy(to + y * stride + aUi.x * 4, (const TUint8*)aUi.pixels + y * aUi.stride + aUi.x * 4, aUi.new_width * 4);
        }
    Compose();
    }

void CVsView::Compose()
    {
    if (!Seen()) return;
    TUint32 began = User::FastCounter();
    if (iChip) iChip->Show(iTexture, iTextureSize, iUi);
    else ComposeBySoftware();
    iDrawTime += User::FastCounter() - began;
    }

TBool CVsView::ReadL(TDes8& aTo)
    {
    TSize size = Rect().Size();
    TInt all = size.iWidth * size.iHeight * 4;
    if (!iChip || !Seen() || aTo.MaxLength() < all) return EFalse;
    aTo.SetLength(all);
    return iChip->Read(iTexture, iTextureSize, iUi, (TUint8*)aTo.Ptr());
    }

void CVsView::ComposeBySoftware()
    {
    TSize size = Rect().Size();
    if (!iAll || iAll->SizeInPixels() != size)
        {
        delete iAll;
        iAll = new CFbsBitmap;
        if (!iAll || iAll->Create(size, EColor16MU) != KErrNone) { delete iAll; iAll = NULL; return; }
        }
    TUint32* all = (TUint32*)iAll->DataAddress();
    const TInt stride = iAll->DataStride() / 4;
    for (TInt y = 0; y < size.iHeight; y++) for (TInt x = 0; x < size.iWidth; x++) all[y * stride + x] = 0xFF000000 | iUi.ground;
    CFbsBitmap* page = iBridge && iUi.page_width > 0 && iPages ? iBridge->LockPicture() : NULL;
    if (page)
        {
        TSize its = page->SizeInPixels();
        const TUint8* from = (const TUint8*)page->DataAddress();
        for (TInt y = 0; y < its.iHeight; y++)
            {
            TInt to = y + iUi.page_y;
            if (to >= 0 && to < size.iHeight) Mem::Copy(all + to * stride, from + y * page->DataStride(), Min(its.iWidth, size.iWidth) * 4);
            }
        }
    if (iBridge && iUi.page_width > 0 && iPages) iBridge->UnlockPicture();
    if (iOver)
        {
        const TUint32* over = (const TUint32*)iOver->DataAddress();
        const TInt wide = iOver->DataStride() / 4;
        for (TInt i = 0; i < iUi.count; i++)
            {
            const VsUiPart& p = iUi.parts[i];
            for (TInt y = p.y; y < p.y + p.height && y < iUi.height; y++)
                {
                TInt to = y + p.slide;
                if (to < 0 || to >= size.iHeight) continue;
                TInt right = Min(p.x + p.width, size.iWidth);
                if (!p.blend) { Mem::Copy(all + to * stride + p.x, over + y * wide + p.x, (right - p.x) * 4); continue; }
                for (TInt x = p.x; x < right; x++)
                    {
                    TUint32 c = over[y * wide + x], a = 255 - (c >> 24);
                    TUint32& d = all[to * stride + x];
                    if (a == 0) d = c;
                    else if (a == 255) continue;
                    else d = 0xFF000000 | ((c & 0xFFFFFF) + ((((d & 0xFF00FF) * a >> 8) & 0xFF00FF) | (((d & 0xFF00) * a >> 8) & 0xFF00)));
                    }
                }
            }
        }
    DrawNow();
    }

void CVsView::Draw(const TRect& aRect) const
    {
    CWindowGc& gc = SystemGc();
    if (Seen())
        {
        // (What the chip gives lies behind the window's own picture, of which there is none.)
        if (!iChip && iAll) gc.BitBlt(aRect.iTl, iAll, aRect);
        return;
        }
    // Until the engine has drawn its interface: a bar where it will be, and a word.
    TRect all(Rect());
    const TInt bar = Min(all.Width(), all.Height()) * 44 / 300;
    gc.SetPenStyle(CGraphicsContext::ENullPen);
    gc.SetBrushStyle(CGraphicsContext::ESolidBrush);
    for (TInt y = 0; y < bar; y++)
        {
        TInt c = 0xE4 - (0xE4 - 0xCF) * y / bar;
        gc.SetBrushColor(y == bar - 1 ? TRgb(0x8A, 0x8A, 0x8A) : TRgb(c, c, c));
        gc.DrawRect(TRect(0, y, all.Width(), y + 1));
        }
    gc.SetBrushColor(KRgbWhite);
    gc.DrawRect(TRect(0, bar, all.Width(), all.Height()));
    gc.UseFont(iFont);
    gc.SetBrushStyle(CGraphicsContext::ENullBrush);
    gc.SetPenStyle(CGraphicsContext::ESolidPen);
    gc.SetPenColor(TRgb(0x77, 0x77, 0x77));
    gc.DrawText(iMessage, all, all.Height() / 2, CGraphicsContext::ECenter, 0);
    gc.DiscardFont();
    }

void CVsView::SetMessage(const TDesC& aText) { iMessage = aText.Left(iMessage.MaxLength()); DrawDeferred(); }

// ---- text ------------------------------------------------------------------------------------------------------------

void CVsView::EditL(const TVsEdit& aEdit)
    {
    CCoeAppUi* ui = iCoeEnv->AppUi();
    TPtrC text(KNullDesC);
    if (aEdit.iText) text.Set(*aEdit.iText);
    if (!aEdit.iOpen)
        {
        if (iEditor)
            {
            ui->RemoveFromStack(iEditor);
            delete iEditor;
            iEditor = NULL;
            }
        return;
        }
    if (!iEditor)
        {
        if (!(aEdit.iFlags & VS_EDIT_BEGIN)) return;
        CVsEditor* editor = new (ELeave) CVsEditor(*iBridge);
        CleanupStack::PushL(editor);
        editor->ConstructL(aEdit, *this);
        editor->SetTextL(text, aEdit.iFlags & VS_EDIT_ALL);
        ui->AddToStackL(editor, ECoeStackPriorityDefault + 1);
        CleanupStack::Pop(editor);
        iEditor = editor;
        iEditor->SetFocus(ETrue);
        iEditor->OpenKeyboard();
        return;
        }
    iEditor->PlaceL(aEdit);
    if (aEdit.iFlags & VS_EDIT_BEGIN) iEditor->SetTextL(text, aEdit.iFlags & VS_EDIT_ALL);
    }

void CVsView::EditMoreL(const TDesC& aText) { if (iEditor) iEditor->MoreL(aText); }
void CVsView::EditChooseL(TInt aAnchor, TInt aCaret, TBool aKeyboard) { if (iEditor) iEditor->ChooseL(aAnchor, aCaret, aKeyboard); }
void CVsView::EditPasteL() { if (iEditor) iEditor->PasteL(); }

// ---- fingers ------------------------------------------------------------------------------------------------------------

// The page comes before a film for 3 s: it is to answer now.
void CVsView::Touched()
    {
    if (!iTouched) iTouched = CPeriodic::New(CActive::EPriorityStandard);
    if (!iTouched) return;
    iTouched->Cancel();
    iTouched->Start(3000000, 3000000, TCallBack(Rested, this));
    VsPageFirst(ETrue);
    }

TInt CVsView::Rested(TAny* aThis)
    {
    ((CVsView*)aThis)->iTouched->Cancel();
    VsPageFirst(EFalse);
    return 0;
    }

void CVsView::FingerL(TInt aPhase, const TPoint& aAt)
    {
    if (aPhase != 1) Touched();
    if (iBridge) iBridge->Do(VS_DO_TOUCH, aPhase, aAt.iX, aAt.iY, 0);
    }

void CVsView::HandlePointerEventL(const TPointerEvent& aEvent)
    {
    TInt finger = aEvent.IsAdvancedPointerEvent() ? aEvent.AdvancedPointerEvent()->PointerNumber() : 0;
    TInt phase = aEvent.iType == TPointerEvent::EButton1Down ? 0 : aEvent.iType == TPointerEvent::EDrag ? 1 : aEvent.iType == TPointerEvent::EButton1Up ? 2 : -1;
    if (phase == 0 || phase == 2) Touched();
    if (phase >= 0 && iBridge) iBridge->Do(VS_DO_TOUCH, phase, aEvent.iPosition.iX, aEvent.iPosition.iY, finger);
    }
