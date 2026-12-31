// Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
//
// Sound and films for the engine (VS_APP_sound_..., VS_APP_film_...): the phone's
// stream of samples and its decoder in hardware. Both want one thread that waits for
// their news: it is the engine's own that calls, for as long as it waits here.
#ifndef VENETIUM_MEDIA_H_
#define VENETIUM_MEDIA_H_

#include <e32std.h>

long VsMedia(long n, long a, long b, long c, long d, long e);
// How loud all of it is: the phone's keys at its side. (As many steps as iOS had.)
const TInt KVsLoudest = 16;
TInt VsVolume();
void VsSetVolume(TInt aVolume);
// Before the program ends, while the engine's calls still get here.
void VsMediaLeave();

extern volatile TBool gVsUpright;   // how the screen is held: films are made to fit (vs_app.h)
#endif
