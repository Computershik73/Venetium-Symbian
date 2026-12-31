// Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
//
// The phone's graphics chip (OpenGL ES 2). The engine draws a page's frame into a
// texture, from its own thread (shell/vs_screen.h), and the interface into memory;
// this lays one over the other in the program's window, from the window's thread,
// which is the only one that may.
#ifndef VENETIUM_CHIP_H_
#define VENETIUM_CHIP_H_

#include <e32base.h>
#include <w32std.h>
#include <EGL/egl.h>
#include <GLES2/gl2.h>

#include "../../engine/venetium_symbian/shell/vs_app.h"

class CVsChip : public CBase
    {
public:
    static CVsChip* New();   // NULL where there is none: then all is drawn by the processor
    ~CVsChip();
    // The interface's thread.
    void SetWindow(RWindow* aWindow);   // of its size now; NULL: none
    // What is new in the interface's picture.
    void TakeInterface(const VsUi& aUi);
    // The page's frame (0: none yet) where it is, the interface over it.
    TBool Show(TUint aTexture, const TSize& aSize, const VsUi& aUi);
    // The same into memory: 4 bytes a pixel, red first, the lowest row first.
    TBool Read(TUint aTexture, const TSize& aSize, const VsUi& aUi, TUint8* aTo);
    // The engine's: its functions, and a context of its own for that thread.
    TInt ForEngine(VsGl* aGl, TInt aWhich);
private:
    CVsChip() {}
    TBool Start();
    EGLDisplay iDisplay;
    EGLConfig iConfig;
    EGLContext iContext, iEngineContext, iFillContext;
    EGLSurface iSurface, iHidden, iFillHidden;
    void Draw(TUint aTexture, const TSize& aSize, const VsUi& aUi);
    void Quad(TInt aX, TInt aY, TInt aWidth, TInt aHeight, GLfloat aLeft, GLfloat aTop, GLfloat aRight, GLfloat aBottom);
    TSize iSize;
    TUint iPage, iOver;      // programs
    TUint iInterface;        // the interface's texture
    TSize iInterfaceSize;
    TUint8* iRows;           // where a part of the picture is not as wide as it
    TInt iRowsSize;
    };

void VsChipMemory(const char* aWhen);
void VsHeapTell(const char* aWhen);   // the program's own

#endif
