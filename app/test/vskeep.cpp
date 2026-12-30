// Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
// While a PC tries things on the phone (tools/phone/run.py starts this): its
// light stays on and its keys are not locked. Ends when E:\Venetium\remote is
// gone, or after four hours. A file E:\Venetium\press with "X Y" is a tap there on
// whatever is in front, such as the system's "Application closed", which takes the
// screen from the browser until somebody says OK (tools/phone/press.py). With "-CODE MS"
// it is a key held for so long, by its scan code: 162 and 163 are louder and quieter.
#include <e32std.h>
#include <e32base.h>
#include <f32file.h>
#include <w32std.h>
#include <aknkeylock.h>

static void Press(RFs& aFs, RWsSession& aWs)
    {
    _LIT(KPress, "E:\\Venetium\\press");
    RFile f;
    if (f.Open(aFs, KPress, EFileRead | EFileShareAny) != KErrNone) return;
    TBuf8<32> line;
    TInt x = 0, y = 0, r = f.Read(line);
    f.Close();
    aFs.Delete(KPress);
    TLex8 lex(line);
    if (r != KErrNone || lex.Val(x) != KErrNone) return;
    lex.SkipSpace();
    if (lex.Val(y) != KErrNone) return;
    TRawEvent e;
    if (x < 0)
        {
        e.Set(TRawEvent::EKeyDown, -x);
        aWs.SimulateRawEvent(e);
        aWs.Flush();
        User::After(Max(50, y) * 1000);
        e.Set(TRawEvent::EKeyUp, -x);
        aWs.SimulateRawEvent(e);
        aWs.Flush();
        return;
        }
    e.Set(TRawEvent::EButton1Down, x, y);
    aWs.SimulateRawEvent(e);
    aWs.Flush();
    User::After(120000);
    e.Set(TRawEvent::EButton1Up, x, y);
    aWs.SimulateRawEvent(e);
    aWs.Flush();
    }

GLDEF_C TInt E32Main()
    {
    RMutex one;
    if (one.CreateGlobal(_L("vskeep")) != KErrNone) return KErrAlreadyExists;
    CTrapCleanup* cleanup = CTrapCleanup::New();
    RFs fs;
    RAknKeyLock keys;
    TInt r = fs.Connect();
    TBool connected = keys.Connect() == KErrNone;
    RWsSession ws;
    TBool windows = ws.Connect() == KErrNone;
    TEntry entry;
    for (TInt i = 0; r == KErrNone && i < 4 * 1200; i++)
        {
        if (fs.Entry(_L("E:\\Venetium\\remote"), entry) != KErrNone) break;
        User::ResetInactivityTime();
        if (connected && keys.IsKeyLockEnabled()) keys.DisableWithoutNote();
        if (windows) Press(fs, ws);
        User::After(3000000);
        }
    if (windows) ws.Close();
    if (connected) keys.Close();
    fs.Close();
    delete cleanup;
    one.Close();
    return KErrNone;
    }
