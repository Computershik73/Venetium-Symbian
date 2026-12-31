// Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
//
// Venetium for Symbian: an Avkon program around the engine
// (venetium_engine.dll). Starts it, shows what it draws (view.cpp), and lends it
// what only the phone has: its editor of text, its clipboard, its language.

#include <akndoc.h>
#include <aknapp.h>
#include <aknappui.h>
#include <aknquerydialog.h>
#include <avkon.hrh>
#include <avkon.rsg>
#include <eikstart.h>
#include <f32file.h>
#include <venetium.rsg>
#include <venetium_version.h>
#include <e32keys.h>
#include <baclipb.h>
#include <txtetext.h>

#include <remconcoreapitarget.h>
#include <remconcoreapitargetobserver.h>
#include <remconinterfaceselector.h>

#include "bridge.h"
#include "chip.h"
#include "media.h"
#include "../../host/symbian/port.h"
#include "remote.h"
#include "view.h"
#include "../../host/kernel/vsk.h"

const TUid KUidVenetium = {(TInt32)0xE7A80020};

class CVsAppUi : public CAknAppUi, public MVsBridgeObserver, public MRemConCoreApiTargetObserver
    {
public:
    void ConstructL();
    ~CVsAppUi();
private:
    void HandleCommandL(TInt aCommand);
    TKeyResponse HandleKeyEventL(const TKeyEvent& aEvent, TEventCode aType);
    void HandleResourceChangeL(TInt aType);
    void HandleForegroundEventL(TBool aForeground);
    // MVsBridgeObserver
    void VsPictureChanged(const TRect& aRect) { if (iView) iView->PictureChanged(aRect); }
    void VsFrame(TUint aTexture, const TSize& aSize) { if (iView) iView->Frame(aTexture, aSize); }
    void VsNews(const TVsNews& aNews);
    void VsInterface(const VsUi& aUi) { if (iView) iView->Interface(aUi); }
    void VsEdit(const TVsEdit& aEdit);
    void VsEditMore(const TDesC& aText) { TRAP_IGNORE(iView->EditMoreL(aText)); }
    void VsEditChoose(TInt aAnchor, TInt aCaret, TBool aKeyboard) { TRAP_IGNORE(iView->EditChooseL(aAnchor, aCaret, aKeyboard)); }
    void VsEditPaste() { TRAPD(r, iView->EditPasteL()); if (r != KErrNone) vsk_logf("editor: nothing to paste: %d\n", r); }
    void VsCopy(const TDesC& aText);
    void VsPageGone() { if (iView) iView->PageGone(); }
    void VsExit() { iEngineDone = ETrue; Exit(); }

    // The keys at the phone's side: how loud it is.
    void MrccatoCommand(TRemConCoreApiOperationId aWhat, TRemConCoreApiButtonAction aHow);
    void ListenL();
    void Louder(TInt aBy);
    static TInt StillHeld(TAny* aThis);
    CRemConInterfaceSelector* iKeys;
    CPeriodic* iHeld;       // a key at the side is
    TInt iHeldBy, iHeldFor;

    TBool AskL(TDes& aText, TInt aResource);
    void FieldL(const TVsNews& aNews);
    static TInt Later(TAny* aThis);
    void Key(TInt aCode, TInt aFlags = 0);

    CVsBridge* iBridge;
    CVsView* iView;
    CVsRemote* iRemote;
    CVsChip* iChip;
    CIdle* iLater;          // dialogs: not from within the bridge's RunL
    TVsNews iWaiting;       // the one a dialog is for
    HBufC* iWaitingText;
    TBool iTyping;          // a field of the page has the focus
    TBool iInDialog;
    TBool iEngineDone;
    TInt iKeyboard;         // how much of the screen's foot it has
    CPeriodic* iLeaving;    // the engine writes down what is to be kept
    static TInt Leave(TAny* aThis);
    void TellKeyboard(TBool aOpen);
    void CopyL(const TDesC& aText);
    };

// The language the phone speaks, as the web names it.
static const char* PhonesLanguage()
    {
    switch (User::Language() & 0x3FF)
        {
        case ELangRussian: return "ru";
        case ELangUkrainian: return "uk";
        case ELangBelarussian: return "be";
        case ELangKazakh: return "kk";
        case ELangGerman: case ELangSwissGerman: case ELangAustrian: return "de";
        case ELangFrench: case ELangBelgianFrench: case ELangSwissFrench: case ELangCanadianFrench: case ELangInternationalFrench: return "fr";
        case ELangSpanish: case ELangInternationalSpanish: case ELangLatinAmericanSpanish: return "es";
        case ELangItalian: case ELangSwissItalian: return "it";
        case ELangPortuguese: case ELangBrazilianPortuguese: return "pt";
        case ELangPolish: return "pl";
        case ELangCzech: return "cs";
        case ELangRomanian: case ELangMoldavian: return "ro";
        case ELangHungarian: return "hu";
        case ELangBulgarian: return "bg";
        case ELangGreek: case ELangCyprusGreek: return "el";
        case ELangTurkish: case ELangCyprusTurkish: return "tr";
        case ELangDutch: case ELangBelgianFlemish: return "nl";
        case ELangVietnamese: return "vi";
        case ELangIndonesian: return "id";
        case ELangThai: return "th";
        case ELangHindi: return "hi";
        case ELangPrcChinese: return "zh-Hans";
        case ELangTaiwanChinese: case ELangHongKongChinese: return "zh-Hant";
        case ELangJapanese: return "ja";
        case ELangKorean: return "ko";
        case ELangArabic: return "ar";
        case ELangFarsi: return "fa";
        case ELangHebrew: return "he";
        default: return "en";
        }
    }

// More switches for the engine, one a line, from a file "flags" that a user or a
// test puts beside the log.
static TInt Switches(const char** aTo, TInt aCount, TInt aMost)
    {
    static TBuf8<2000> text;
    RFs fs;
    RFile file;
    if (fs.Connect() != KErrNone) return aCount;
    if (file.Open(fs, _L("E:\\Venetium\\flags"), EFileRead | EFileShareReadersOnly) == KErrNone)
        {
        file.Read(text, text.MaxLength() - 1);
        file.Close();
        text.Append(0);
        char* p = (char*)text.Ptr();
        while (*p && aCount < aMost)
            {
            while (*p == '\n' || *p == '\r' || *p == ' ') *p++ = 0;
            if (*p == '-') aTo[aCount++] = p;
            while (*p && *p != '\n' && *p != '\r') p++;
            }
        }
    fs.Close();
    return aCount;
    }

void CVsAppUi::ConstructL()
    {
    BaseConstructL(EAknEnableSkin | EAknTouchCompatible | EAknSingleClickCompatible);
    StatusPane()->MakeVisible(EFalse);
    iLater = CIdle::NewL(CActive::EPriorityStandard - 1);
    iView = CVsView::NewL(ApplicationRect(), this);
    AddToStackL(iView);
    iBridge = CVsBridge::NewL(*this);
    iView->SetBridge(iBridge);
    // (Off by the settings' "Hardware graphics": vs_store.cc's file.)
    TEntry entry;
    if (iCoeEnv->FsSession().Entry(_L("C:\\Data\\Venetium\\profile\\nogpu"), entry) != KErrNone) iChip = CVsChip::New();
    if (iChip) iView->SetChip(iChip);
    iBridge->SetChip(iChip);
    iView->SetMessage(_L("Venetium"));
    // (On C:, which is the phone's own memory: E: may be away, on a PC's cable.)
    _LIT(KHome, "C:\\Data\\Venetium\\");
    TSize page = iView->Rect().Size();
    static char size[64], language[32];
    TPtr8 to((TUint8*)size, sizeof size);
    to.Format(_L8("--content-shell-host-window-size=%dx%d"), page.iWidth, page.iHeight);
    to.ZeroTerminate();
    TPtr8 speaks((TUint8*)language, sizeof language);
    speaks.Copy(_L8("--vs-language="));
    speaks.Append(TPtrC8((const TUint8*)PhonesLanguage()));
    speaks.ZeroTerminate();
    static const char* arguments[30] = {size, language, "--vs-version=" VS_VERSION_TEXT};
    // (Another folder, for a test that is to leave the user's own pages and logins
    // alone: its path is in the file E:\Venetium\home.)
    TFileName folder(KHome);
    RFile other;
    if (other.Open(iCoeEnv->FsSession(), _L("E:\\Venetium\\home"), EFileRead | EFileShareReadersOnly) == KErrNone)
        {
        TBuf8<200> path;
        other.Read(path);
        other.Close();
        path.TrimAll();
        if (path.Length()) { folder.Copy(path); iCoeEnv->FsSession().MkDirAll(folder); }
        }
    TInt r = iBridge->Start(folder, arguments, Switches(arguments, 3, 30));
    if (r != KErrNone)
        {
        TBuf<100> text;
        text.Format(_L("The engine did not start (%d)"), r);
        iView->SetMessage(text);
        }
    else iRemote = CVsRemote::NewL(*iBridge, *iView);
    iView->TellSize();   // (kept until the engine takes it)
    TRAPD(keys, ListenL());
    if (keys != KErrNone) vsk_logf("the volume's keys: %d\n", keys);
    }

CVsAppUi::~CVsAppUi()
    {
    if (iBridge) VsMediaLeave();
    delete iKeys;
    delete iHeld;
    delete iLater;
    delete iLeaving;
    delete iRemote;
    if (iView) { RemoveFromStack(iView); delete iView; }
    delete iBridge;
    delete iChip;
    delete iWaitingText;
    }

void CVsAppUi::ListenL()
    {
    iHeld = CPeriodic::NewL(CActive::EPriorityStandard);
    iKeys = CRemConInterfaceSelector::NewL();
    CRemConCoreApiTarget::NewL(*iKeys, *this);   // (which is the selector's)
    iKeys->OpenTargetL();
    }

void CVsAppUi::MrccatoCommand(TRemConCoreApiOperationId aWhat, TRemConCoreApiButtonAction aHow)
    {
    if (aWhat != ERemConCoreApiVolumeUp && aWhat != ERemConCoreApiVolumeDown) return;
    if (iHeld) iHeld->Cancel();
    if (aHow == ERemConCoreApiButtonRelease) return;
    iHeldBy = aWhat == ERemConCoreApiVolumeUp ? 1 : -1;
    iHeldFor = 0;
    Louder(iHeldBy);
    // (A click has no end that is told; and one that is not told must not go on for ever.)
    if (aHow == ERemConCoreApiButtonPress && iHeld) iHeld->Start(500000, 120000, TCallBack(StillHeld, this));
    }

TInt CVsAppUi::StillHeld(TAny* aThis)
    {
    CVsAppUi* self = (CVsAppUi*)aThis;
    self->Louder(self->iHeldBy);
    if (++self->iHeldFor < KVsLoudest && VsVolume() > 0 && VsVolume() < KVsLoudest) return ETrue;
    self->iHeld->Cancel();
    return EFalse;
    }

void CVsAppUi::Louder(TInt aBy)
    {
    VsSetVolume(VsVolume() + aBy);
    vsk_logf("volume: %d\n", VsVolume());
    TBuf<20> text;
    text.Format(_L("volume:%d"), VsVolume());
    if (iBridge && iBridge->Ready()) iBridge->DoText(VS_DO_UI, text);
    }

void CVsAppUi::HandleCommandL(TInt aCommand)
    {
    if (aCommand != EEikCmdExit && aCommand != EAknSoftkeyExit) return;
    // The engine writes down what is to be kept, and says when it is done (VsExit).
    if (iEngineDone || iLeaving || !iBridge || !iBridge->Ready()) { Exit(); return; }
    iBridge->Do(VS_DO_QUIT);
    iLeaving = CPeriodic::NewL(CActive::EPriorityStandard);
    iLeaving->Start(3000000, 3000000, TCallBack(Leave, this));
    }

TInt CVsAppUi::Leave(TAny* aThis)
    {
    ((CVsAppUi*)aThis)->Exit();
    return EFalse;
    }

void CVsAppUi::HandleResourceChangeL(TInt aType)
    {
    CAknAppUi::HandleResourceChangeL(aType);
    if (aType == KEikDynamicLayoutVariantSwitch && iView) iView->SetRect(ApplicationRect());
    // The keyboard on a part of the screen, there and gone (Avkon's, without a name in
    // the SDK; Qt has them as KSplitViewOpenEvent and KSplitViewCloseEvent).
    if (aType == 0x2001E2C0) TellKeyboard(ETrue);
    else if (aType == 0x2001E2C1) TellKeyboard(EFalse);
    }

void CVsAppUi::TellKeyboard(TBool aOpen)
    {
    TRect all = ApplicationRect(), left = ClientRect();
    TInt height = aOpen ? Max(0, all.iBr.iY - left.iBr.iY) : 0;
    vsk_logf("keyboard: %s, %d of %d (what is left: %d,%d %d,%d)\n", aOpen ? "there" : "gone", height, all.Height(), left.iTl.iX, left.iTl.iY, left.iBr.iX, left.iBr.iY);
    if (height == iKeyboard) return;
    iKeyboard = height;
    if (iBridge) iBridge->Do(VS_DO_KEYBOARD, height);
    }

void CVsAppUi::VsEdit(const TVsEdit& aEdit)
    {
    if (!iView) return;
    TRAPD(r, iView->EditL(aEdit));
    if (r != KErrNone) { vsk_logf("editor: %d\n", r); iBridge->Do(VS_DO_EDIT_END); }
    if (!iView->Editing() && iKeyboard) TellKeyboard(EFalse);
    }

void CVsAppUi::CopyL(const TDesC& aText)
    {
    CClipboard* board = CClipboard::NewForWritingLC(iCoeEnv->FsSession());
    CPlainText* text = CPlainText::NewL();
    CleanupStack::PushL(text);
    text->InsertL(0, aText);
    text->CopyToStoreL(board->Store(), board->StreamDictionary(), 0, text->DocumentLength());
    board->CommitL();
    CleanupStack::PopAndDestroy(2, board);
    }

void CVsAppUi::VsCopy(const TDesC& aText)
    {
    TRAPD(r, CopyL(aText));
    if (r != KErrNone) vsk_logf("clipboard: %d\n", r);
    }

void CVsAppUi::HandleForegroundEventL(TBool aForeground)
    {
    CAknAppUi::HandleForegroundEventL(aForeground);
    if (iBridge && iBridge->Ready()) iBridge->Do(VS_DO_VISIBLE, aForeground);
    }

// ---- text -----------------------------------------------------------------------------------------------------

TBool CVsAppUi::AskL(TDes& aText, TInt aResource)
    {
    iInDialog = ETrue;
    CAknTextQueryDialog* dialog = CAknTextQueryDialog::NewL(aText, CAknQueryDialog::ENoTone);
    dialog->SetPredictiveTextInputPermitted(ETrue);
    TInt answer = 0;
    TRAPD(r, answer = dialog->ExecuteLD(aResource));
    iInDialog = EFalse;
    User::LeaveIfError(r);
    return answer == EAknSoftkeyOk || answer == EEikBidOk;
    }

// A field of the page for letters that are not to be seen: the phone's own dialog
// takes them. (All others are typed into the interface's: vs_browser.cc's InputBar.)
void CVsAppUi::FieldL(const TVsNews& aNews)
    {
    HBufC* text = HBufC::NewLC(1000);
    TPtr p = text->Des();
    if (iWaitingText) p = iWaitingText->Left(1000);
    if (AskL(p, R_VENETIUM_PASSWORD_QUERY)) iBridge->DoText(VS_DO_FIELD, p);
    CleanupStack::PopAndDestroy(text);
    }

TInt CVsAppUi::Later(TAny* aThis)
    {
    CVsAppUi* self = (CVsAppUi*)aThis;
    TVsNews news = self->iWaiting;
    TRAP_IGNORE(self->FieldL(news));
    return EFalse;
    }

void CVsAppUi::VsNews(const TVsNews& aNews)
    {
    if (aNews.iWhat == VS_TELL_KEYBOARD) iTyping = aNews.iA != 0;
    if (aNews.iWhat == VS_TELL_KEYBOARD && aNews.iA)
        {
        if (iInDialog || iLater->IsActive()) return;
        iWaiting = aNews;
        delete iWaitingText;
        iWaitingText = aNews.iText ? aNews.iText->Alloc() : NULL;
        iLater->Start(TCallBack(Later, this));
        }
    }

// ---- keys (E7 has them all, N8 only the one for the menu) -----------------------------------------------------------

void CVsAppUi::Key(TInt aCode, TInt aFlags)
    {
    iBridge->Do(VS_DO_KEY, aCode, 1, aFlags);
    iBridge->Do(VS_DO_KEY, aCode, 0, aFlags);
    }

TKeyResponse CVsAppUi::HandleKeyEventL(const TKeyEvent& aEvent, TEventCode aType)
    {
    if (aType != EEventKey || !iBridge || !iBridge->Ready()) return EKeyWasNotConsumed;
    TInt shift = (aEvent.iModifiers & EModifierShift) ? 2 : 0;   // ui::EF_SHIFT_DOWN
    switch (aEvent.iCode)
        {
        case EKeyUpArrow: Key(0x26, shift); return EKeyWasConsumed;
        case EKeyDownArrow: Key(0x28, shift); return EKeyWasConsumed;
        case EKeyLeftArrow: Key(0x25, shift); return EKeyWasConsumed;
        case EKeyRightArrow: Key(0x27, shift); return EKeyWasConsumed;
        case EKeyBackspace: Key(0x08); return EKeyWasConsumed;
        case EKeyDelete: Key(0x2E); return EKeyWasConsumed;
        case EKeyEnter: case EKeyDevice3: Key(0x0D); return EKeyWasConsumed;
        case EKeyTab: Key(0x09, shift); return EKeyWasConsumed;
        case EKeyEscape: iBridge->Do(VS_DO_BACK); return EKeyWasConsumed;
        }
    if (aEvent.iCode >= 32 && aEvent.iCode < ENonCharacterKeyBase)
        {
        TBuf<1> text;
        text.Append(aEvent.iCode);
        if (iTyping) iBridge->DoText(VS_DO_TEXT, text);
        else if (aEvent.iCode == ' ') Key(0x20, shift);
        return EKeyWasConsumed;
        }
    return EKeyWasNotConsumed;
    }

class CVsDocument : public CAknDocument
    {
public:
    CVsDocument(CEikApplication& aApp) : CAknDocument(aApp) {}
private:
    CEikAppUi* CreateAppUiL() { return new (ELeave) CVsAppUi; }
    };

class CVsApplication : public CAknApplication
    {
    TUid AppDllUid() const { return KUidVenetium; }
    CApaDocument* CreateDocumentL() { return new (ELeave) CVsDocument(*this); }
    };

LOCAL_C CApaApplication* NewApplication() { return new CVsApplication; }
GLDEF_C TInt E32Main()
    {
    gVsBeforeEnd = VsMediaLeave;
    TInt r = EikStart::RunApplication(NewApplication);
    // (host/symbian/port.cpp took that from this thread: the engine's others end with it.)
    User::SetCritical(User::EProcessPermanent);
    return r;
    }
