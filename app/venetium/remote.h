// Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
//
// For trying the browser on a phone from a PC (tools/phone): where there is a
// file E:\Venetium\remote at the start, the lines of E:\Venetium\do.txt are
// done as they come, and the file goes:
//
//   load ADDRESS | tap X Y | hold X Y | swipe X1 Y1 X2 Y2 MS | text WORDS | field WORDS
//   ui NAME (of the interface: Browser::Do) | back | type WORDS | enter (its field)
//   key CODE | go N | js SCRIPT | shot (to E:\Venetium\shot.raw; and what the browser
//   itself has there, without other programs' things over it, to own.raw)
//   state (threads and connections, to the log)
//   where (what each of the engine's threads waits for: tools/where.py names it)
//   fall N (the program panics: what does its user see of it?)
//   chip (the graphics chip's memory and the program's own)
//   (the phone's light stays on for as long)
//   turn 1|0 (on its side or upright) | wait MS | quit
#ifndef VENETIUM_REMOTE_H_
#define VENETIUM_REMOTE_H_

#include <e32base.h>
#include <f32file.h>
#include "bridge.h"

class CVsView;

class CVsRemote : public CTimer
    {
public:
    // NULL where nobody asked for it.
    static CVsRemote* NewL(CVsBridge& aBridge, CVsView& aView);
    ~CVsRemote();
private:
    CVsRemote(CVsBridge& aBridge, CVsView& aView) : CTimer(EPriorityStandard), iBridge(aBridge), iView(aView) {}
    void RunL();
    void DoL(const TDesC8& aLine);
    void ShotL();
    void OwnShotL();
    CVsBridge& iBridge;
    CVsView& iView;
    RFs iFs;
    HBufC8* iLines;
    TInt iAt;
    TPoint iFrom, iTo;   // a finger on its way
    TInt iStep, iSteps, iShown, iOvers;
    TUint32 iBegan;
    };

#endif
