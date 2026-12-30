// Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
// How large may a DLL's code be on this phone? Loads DLLs of 48 to 160 MB whose
// every page says which one it is and points at 32 others (addresses the loader
// has to set right), and reads them: C:\Data\VenetiumTest\big.log.
#include <e32base.h>
#include <e32cons.h>
#include <e32svr.h>
#include <f32file.h>
#include <hal.h>

static RFs gFs;
static RFile gLog;
static CConsoleBase* gConsole;

static void Say(TRefByValue<const TDesC8> aFormat, ...)
    {
    TBuf8<256> text;
    VA_LIST list;
    VA_START(list, aFormat);
    text.AppendFormatList(aFormat, list);
    VA_END(list);
    text.Append(_L8("\r\n"));
    gLog.Write(text);
    gLog.Flush();
    TBuf<256> wide;
    wide.Copy(text);
    gConsole->Write(wide);
    }

static TInt FreeKB() { TInt v = 0; HAL::Get(HALData::EMemoryRAMFree, v); return v / 1024; }

static TInt Wrong(const TUint32* aBase, TUint aPages, TUint i)
    {
    const TUint32* p = aBase + i * 1024;
    TInt bad = p[32] != i || p[700] != i || p[1023] != i;
    for (TUint k = 0; k < 32; k += 5) if (p[k] != (TUint32)(aBase + ((i * 7 + k * 977) % aPages) * 1024)) bad = 1;
    return bad;
    }

static void Try(TInt aMB)
    {
    TBuf<32> name;
    name.Format(_L("vsbig%d.dll"), aMB);
    TInt before = FreeKB();
    TUint32 t = User::NTickCount();
    RLibrary library;
    TInt r = library.Load(name);
    Say(_L8("%d MB: load %d in %u ms, RAM -%d KB"), aMB, r, User::NTickCount() - t, before - FreeKB());
    if (r != KErrNone) return;
    const TUint32* info = (const TUint32*)library.Lookup(1);
    if (!info || info[0] != 0x56534531) { Say(_L8("  no information in it")); library.Close(); return; }
    const TUint32* base = (const TUint32*)((TUint32)info - info[6]);
    TUint pages = aMB * 256;
    Say(_L8("  code at %08x"), (TUint)base);
    TInt bad = 0;
    TUint x = 12345;
    t = User::NTickCount();
    for (TInt i = 0; i < 1000; i++) { x = x * 1103515245 + 12345; bad += Wrong(base, pages, (x >> 8) % pages); }
    Say(_L8("  1000 pages here and there: %u ms, %d wrong"), User::NTickCount() - t, bad);
    t = User::NTickCount();
    bad = 0;
    for (TUint i = 0; i < pages; i++) bad += Wrong(base, pages, i);
    Say(_L8("  all %u pages: %u ms, %d wrong"), pages, User::NTickCount() - t, bad);
    t = User::NTickCount();
    for (TInt round = 0; round < 20; round++) for (TUint i = 0; i < 2000; i++) bad += Wrong(base, pages, i);
    Say(_L8("  20 times the same 8 MB: %u ms"), User::NTickCount() - t);
    library.Close();
    }

GLDEF_C TInt E32Main()
    {
    CTrapCleanup* cleanup = CTrapCleanup::New();
    TRAPD(r, gConsole = Console::NewL(_L("Venetium big DLLs"), TSize(KConsFullScreen, KConsFullScreen)));
    if (r != KErrNone) return r;
    gFs.Connect();
    gFs.MkDirAll(_L("C:\\Data\\VenetiumTest\\"));
    gLog.Replace(gFs, _L("C:\\Data\\VenetiumTest\\big.log"), EFileWrite | EFileShareAny);
    Say(_L8("free RAM %d KB"), FreeKB());
    const TInt sizes[] = {48, 96, 128, 160};
    for (TInt i = 0; i < 4; i++) Try(sizes[i]);
    Say(_L8("== done =="));
    gLog.Close();
    gConsole->Printf(_L("Press a key\n"));
    gConsole->Getch();
    delete gConsole;
    delete cleanup;
    return KErrNone;
    }
