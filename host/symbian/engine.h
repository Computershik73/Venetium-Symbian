// Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
#ifndef VS_ENGINE_H_
#define VS_ENGINE_H_

#include <e32std.h>

// Loads the engine's DLL and runs its main() in a thread of its own, once in a
// process. aHome is the folder that is "/" to it. aArguments: argv[1] and on.
TInt VsEngineStart(const TDesC& aDll, const TDesC& aHome, const char* const* aArguments, TInt aCount);

// For what the engine asks of the program around it: calls from
// VS_SYS_APP on go there (engine's threads).
typedef long (*TVsAppCall)(long n, long a, long b, long c, long d, long e, long f);
extern TVsAppCall gVsAppCall;

#endif
