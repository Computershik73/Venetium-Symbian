// Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
#ifndef VS_PORT_H_
#define VS_PORT_H_

#include <e32std.h>
#include <f32file.h>

// aHome: the folder that is "/" to the engine, with its last backslash.
TInt VsPortStart(const TDesC& aHome);
TInt VsErrno(TInt aError);
extern RFs gVsFs;

// For the tests: what the log gets is also kept for a screen (VsLogTake gives
// what is new and returns EFalse where there is nothing), and the engine's end
// or fault leaves the program there, to be read. gVsEnded: 0, or 1 + the status.
extern TBool gVsKeep;
extern volatile TInt gVsEnded;
// Called before the program ends of a fault: what must not be left open is closed there.
extern void (*gVsBeforeEnd)();
TBool VsLogTake(TDes8& aText);
void VsFilmPlays(TBool aPlays);   // whose threads are urgent then
void VsTellCode();    // engine.cpp: how much of the engine's code is in the memory
void VsTellWhere();   // engine.cpp: into the log, what each thread waits for
void VsThreadTimes(TBool aTell);
void VsNetTell();

// The network: started by whoever asks for a socket first.
void VsNetInit();
TInt VsNetStart();

#endif
