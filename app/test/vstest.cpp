// Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
// Runs an engine image on a phone and shows what it says, until a key or a tap:
// for trying host/symbian without the browser. The log is also a file, on E:
// where there is one (a PC sees that by cable).
#include <e32base.h>
#include <e32cons.h>
#include <f32file.h>
#include "../../host/symbian/engine.h"
#include "../../host/symbian/port.h"

static void Show(CConsoleBase& aConsole)
    {
    TBuf8<200> part;
    TBuf<200> wide;
    while (VsLogTake(part)) { wide.Copy(part); aConsole.Write(wide); }
    }

GLDEF_C TInt E32Main()
    {
    CTrapCleanup* cleanup = CTrapCleanup::New();
    CConsoleBase* console = NULL;
    TRAPD(r, console = Console::NewL(_L("Venetium test"), TSize(KConsFullScreen, KConsFullScreen)));
    if (r != KErrNone) return r;
    TBuf<40> home(_L("C:\\Data\\VenetiumTest\\"));
    RFs fs;
    TVolumeInfo volume;
    if (fs.Connect() == KErrNone)
        {
        if (fs.Volume(volume, EDriveE) == KErrNone && volume.iFree > 20 * 1024 * 1024) home = _L("E:\\VenetiumTest\\");
        fs.Close();
        }
    console->Printf(_L("Logs: %S\n"), &home);
    gVsKeep = ETrue;
#ifdef VS_TEST_JS
    // V8's own shell, with tests/phone.js. (Its files are on C:: the SIS file's.)
    static const char* const arguments[] = {"--icu-data-file=/c/Data/VenetiumTest/icudtl.dat", "--snapshot_blob=/c/Data/VenetiumTest/snapshot_blob.bin", "--single-threaded", "--stack-size=400", "/c/Data/VenetiumTest/phone.js"};
    r = VsEngineStart(_L("vs_js.dll"), home, arguments, 5);
#else
    static const char* const arguments[] = {"-", "example.com"};
    r = VsEngineStart(_L("vs_test.dll"), home, arguments, 2);
#endif
    console->Printf(_L("start: %d\n"), r);
    for (TInt i = 0; i < 3000 && r == KErrNone && !gVsEnded; i++) { Show(*console); User::After(200000); }
    User::After(300000);
    Show(*console);
    if (gVsEnded == 1) console->Printf(_L("\n*** FINISHED, all right ***\n"));
    else console->Printf(_L("\n*** ENDED: %d ***\n"), gVsEnded);
    console->Printf(_L("Take a photo or the log. Tap or press a key to close.\n"));
    console->Getch();
    RProcess().Kill(KErrNone);
    return KErrNone;
    }
