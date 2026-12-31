// Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).

#include "chip.h"

#include <string.h>

#include "../../host/kernel/vsk.h"

CVsChip* CVsChip::New()
    {
    CVsChip* self = new CVsChip;
    if (self && !self->Start())
        {
        vsk_logf("chip: none (%x)\n", eglGetError());
        delete self;
        self = NULL;
        }
    return self;
    }

TBool CVsChip::Start()
    {
    iDisplay = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    if (!eglInitialize(iDisplay, NULL, NULL)) return EFalse;
    static const EGLint wanted[] = {EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT, EGL_SURFACE_TYPE, EGL_WINDOW_BIT | EGL_PBUFFER_BIT, EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_NONE};
    EGLConfig configs[40];
    EGLint count = 0;
    eglChooseConfig(iDisplay, wanted, configs, 40, &count);
    if (count <= 0) return EFalse;
    iConfig = configs[0];
    // The least of them: no depth, no stencil, one sample.
    TInt least = KMaxTInt;
    for (TInt i = 0; i < count; i++)
        {
        EGLint depth = 0, stencil = 0, samples = 0, alpha = 0;
        eglGetConfigAttrib(iDisplay, configs[i], EGL_DEPTH_SIZE, &depth);
        eglGetConfigAttrib(iDisplay, configs[i], EGL_STENCIL_SIZE, &stencil);
        eglGetConfigAttrib(iDisplay, configs[i], EGL_SAMPLES, &samples);
        eglGetConfigAttrib(iDisplay, configs[i], EGL_ALPHA_SIZE, &alpha);
        TInt all = depth + stencil + samples * 100 + alpha;
        if (all < least) { least = all; iConfig = configs[i]; }
        }
    static const EGLint two[] = {EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE};
    iContext = eglCreateContext(iDisplay, iConfig, EGL_NO_CONTEXT, two);
    if (iContext == EGL_NO_CONTEXT) return EFalse;
    iEngineContext = eglCreateContext(iDisplay, iConfig, iContext, two);
    iFillContext = eglCreateContext(iDisplay, iConfig, iContext, two);
    static const EGLint little[] = {EGL_WIDTH, 1, EGL_HEIGHT, 1, EGL_NONE};
    iHidden = eglCreatePbufferSurface(iDisplay, iConfig, little);
    iFillHidden = eglCreatePbufferSurface(iDisplay, iConfig, little);
    return iEngineContext != EGL_NO_CONTEXT && iHidden != EGL_NO_SURFACE;
    }

CVsChip::~CVsChip()
    {
    if (iDisplay)
        {
        SetWindow(NULL);
        delete[] iRows;
        if (iHidden) eglDestroySurface(iDisplay, iHidden);
        if (iFillHidden) eglDestroySurface(iDisplay, iFillHidden);
        if (iFillContext) eglDestroyContext(iDisplay, iFillContext);
        if (iEngineContext) eglDestroyContext(iDisplay, iEngineContext);
        if (iContext) eglDestroyContext(iDisplay, iContext);
        eglTerminate(iDisplay);
        eglReleaseThread();
        }
    }

void CVsChip::SetWindow(RWindow* aWindow)
    {
    if (iSurface)
        {
        eglMakeCurrent(iDisplay, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        eglDestroySurface(iDisplay, iSurface);
        iSurface = EGL_NO_SURFACE;
        }
    if (!aWindow) return;
    iSize = aWindow->Size();
    iSurface = eglCreateWindowSurface(iDisplay, iConfig, aWindow, NULL);
    if (!iSurface || !eglMakeCurrent(iDisplay, iSurface, iSurface, iContext))
        {
        vsk_logf("chip: no surface of %d x %d (%x)\n", iSize.iWidth, iSize.iHeight, eglGetError());
        return;
        }
    if (!iPage)
        {
        // (The interface's pixels are blue first, the chip has them red first.)
        static const char* const vertex = "attribute vec4 p; varying mediump vec2 v; void main() { gl_Position = vec4(p.xy, 0.0, 1.0); v = p.zw; }";
        static const char* const fragments[] = {
            "precision mediump float; uniform sampler2D s; varying mediump vec2 v; void main() { gl_FragColor = vec4(texture2D(s, v).rgb, 1.0); }",
            "precision mediump float; uniform sampler2D s; varying mediump vec2 v; void main() { gl_FragColor = texture2D(s, v).bgra; }"};
        for (TInt n = 0; n < 2; n++)
            {
            TUint program = glCreateProgram();
            for (TInt i = 0; i < 2; i++)
                {
                GLuint shader = glCreateShader(i ? GL_FRAGMENT_SHADER : GL_VERTEX_SHADER);
                glShaderSource(shader, 1, (const char**)(i ? &fragments[n] : &vertex), NULL);
                glCompileShader(shader);
                glAttachShader(program, shader);
                }
            glBindAttribLocation(program, 0, "p");
            glLinkProgram(program);
            if (n) iOver = program; else iPage = program;
            }
        glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
        }
    glEnableVertexAttribArray(0);
    glViewport(0, 0, iSize.iWidth, iSize.iHeight);
    }

void CVsChip::TakeInterface(const VsUi& aUi)
    {
    if (!iSurface) return;
    // Only as many rows as are seen: mostly the bar alone, and the chip has little memory.
    // (|seen| of them and no more are there: what is below has no memory, and the driver
    // ends a program that points it there.)
    TInt seen = 0;
    for (TInt i = 0; i < aUi.count; i++) seen = Max(seen, aUi.parts[i].y + aUi.parts[i].height);
    seen = Min(seen, aUi.height);
    const TInt rows = Min((seen + 31) & ~31, aUi.height);
    if (!rows) return;
    if (!iInterface || iInterfaceSize.iWidth != aUi.width || iInterfaceSize.iHeight < rows || iInterfaceSize.iHeight > rows * 2)
        {
        // (Made anew: with all that is in the picture.)
        if (!iInterface) glGenTextures(1, &iInterface);
        glBindTexture(GL_TEXTURE_2D, iInterface);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, aUi.width, rows, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
        iInterfaceSize = TSize(aUi.width, rows);
        if (aUi.stride == aUi.width * 4)
            {
            glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, aUi.width, seen, GL_RGBA, GL_UNSIGNED_BYTE, aUi.pixels);
            return;
            }
        }
    if (aUi.new_width <= 0 || aUi.new_height <= 0) return;
    glBindTexture(GL_TEXTURE_2D, iInterface);
    const TUint8* from = (const TUint8*)aUi.pixels + aUi.y * aUi.stride;
    if (aUi.new_width * 4 == aUi.stride)
        {
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, aUi.y, aUi.width, aUi.new_height, GL_RGBA, GL_UNSIGNED_BYTE, from);
        return;
        }
    const TInt row = aUi.new_width * 4, all = row * aUi.new_height;
    if (all > iRowsSize)
        {
        delete[] iRows;
        iRowsSize = 0;
        iRows = new TUint8[all];
        if (!iRows) return;
        iRowsSize = all;
        }
    for (TInt y = 0; y < aUi.new_height; y++) memcpy(iRows + y * row, from + y * aUi.stride + aUi.x * 4, row);
    glTexSubImage2D(GL_TEXTURE_2D, 0, aUi.x, aUi.y, aUi.new_width, aUi.new_height, GL_RGBA, GL_UNSIGNED_BYTE, iRows);
    }

// A part of the bound texture at a place on the screen.
void CVsChip::Quad(TInt aX, TInt aY, TInt aWidth, TInt aHeight, GLfloat aLeft, GLfloat aTop, GLfloat aRight, GLfloat aBottom)
    {
    const GLfloat l = 2.0f * aX / iSize.iWidth - 1, r = 2.0f * (aX + aWidth) / iSize.iWidth - 1;
    const GLfloat t = 1 - 2.0f * aY / iSize.iHeight, b = 1 - 2.0f * (aY + aHeight) / iSize.iHeight;
    const GLfloat corners[] = {l, t, aLeft, aTop,  r, t, aRight, aTop,  l, b, aLeft, aBottom,  r, b, aRight, aBottom};
    glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, 0, corners);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    }

TBool CVsChip::Show(TUint aTexture, const TSize& aSize, const VsUi& aUi)
    {
    if (!iSurface) return EFalse;
    Draw(aTexture, aSize, aUi);
    return eglSwapBuffers(iDisplay, iSurface);
    }

TBool CVsChip::Read(TUint aTexture, const TSize& aSize, const VsUi& aUi, TUint8* aTo)
    {
    if (!iSurface) return EFalse;
    Draw(aTexture, aSize, aUi);
    glReadPixels(0, 0, iSize.iWidth, iSize.iHeight, GL_RGBA, GL_UNSIGNED_BYTE, aTo);
    return glGetError() == GL_NO_ERROR;
    }

void CVsChip::Draw(TUint aTexture, const TSize& aSize, const VsUi& aUi)
    {
    glDisable(GL_BLEND);
    // (Until a page is there, or while the phone was turned and it is not drawn anew
    // yet: what was seen stays as it was, on the page's ground.)
    glClearColor(((aUi.ground >> 16) & 255) / 255.0f, ((aUi.ground >> 8) & 255) / 255.0f, (aUi.ground & 255) / 255.0f, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    if (aTexture && aUi.page_width > 0)
        {
        // (The engine's first row is the upper one.)
        glUseProgram(iPage);
        glBindTexture(GL_TEXTURE_2D, aTexture);
        Quad(aUi.page_x, aUi.page_y, aSize.iWidth, aSize.iHeight, 0, 0, 1, 1);
        }
    if (iInterface)
        {
        glUseProgram(iOver);
        glBindTexture(GL_TEXTURE_2D, iInterface);
        const GLfloat w = iInterfaceSize.iWidth, h = iInterfaceSize.iHeight;
        for (TInt i = 0; i < aUi.count; i++)
            {
            const VsUiPart& p = aUi.parts[i];
            if (p.blend) glEnable(GL_BLEND); else glDisable(GL_BLEND);
            Quad(p.x, p.y + p.slide, p.width, p.height, p.x / w, p.y / h, (p.x + p.width) / w, (p.y + p.height) / h);
            }
        }
    }

TInt CVsChip::ForEngine(VsGl* aGl, TInt aWhich)
    {
    if (aWhich && !iFillContext) return KErrNotSupported;
    EGLSurface hidden = aWhich ? iFillHidden : iHidden;
    if (!eglMakeCurrent(iDisplay, hidden, hidden, aWhich ? iFillContext : iEngineContext))
        {
        vsk_logf("chip: not for the engine (%x)\n", eglGetError());
        return KErrGeneral;
        }
#define F(name) *(void**)&aGl->name = (void*)gl##name;
    F(AttachShader) F(BindAttribLocation) F(BindFramebuffer) F(BindTexture) F(BlendFunc) F(CheckFramebufferStatus) F(Clear) F(ClearColor) F(CompileShader)
    F(CreateProgram) F(CreateShader) F(DeleteTextures) F(Disable) F(DrawArrays) F(Enable) F(EnableVertexAttribArray) F(Finish) F(Flush) F(FramebufferTexture2D)
    F(GenFramebuffers) F(GenTextures) F(GetError) F(GetProgramiv) F(GetUniformLocation) F(LinkProgram) F(ReadPixels) F(Scissor) F(ShaderSource) F(TexImage2D)
    F(TexParameteri) F(TexSubImage2D) F(Uniform1f) F(Uniform1i) F(Uniform2f) F(Uniform4f) F(UseProgram) F(VertexAttribPointer) F(Viewport) F(ActiveTexture)
#undef F
    vsk_logf("chip: %s\n", (const char*)glGetString(GL_RENDERER));
    return KErrNone;
    }

void VsHeapTell(const char* aWhen)
    {
    RHeap& heap = (RHeap&)User::Heap();
    TInt largest = 0, free = heap.Available(largest), used = 0, count = heap.AllocSize(used);
    vsk_logf("the program's heap, %s: %d KB in %d pieces, %d KB free (%d KB in one), of %d KB at most\n", aWhen, used / 1024, count, free / 1024, largest / 1024, heap.MaxLength() / 1024);
    }

// What the chip has of memory (32 MB on an E7, for all programs), and how much of it is
// taken: the log is told.
void VsChipMemory(const char* aWhen)
    {
    typedef EGLBoolean (*TQuery)(EGLDisplay, EGLint, EGLint*, EGLint, EGLint*);
    TQuery query = (TQuery)eglGetProcAddress("eglQueryProfilingDataNOK");
    EGLDisplay display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    EGLint data[256], count = 0;
    if (!query || !query(display, EGL_PROF_QUERY_GLOBAL_BIT_NOK | EGL_PROF_QUERY_MEMORY_USAGE_BIT_NOK, data, 256, &count)) { vsk_logf("chip's memory: %x\n", eglGetError()); return; }
    TInt total = 0, used = 0, ours = 0;
    TUint64 process = 0, self = RProcess().Id().Id();
    for (TInt i = 0; i + 1 < count;)
        {
        switch (data[i])
            {
            case EGL_PROF_TOTAL_MEMORY_NOK: total = data[i + 1]; i += 2; break;
            case EGL_PROF_USED_MEMORY_NOK: used = data[i + 1]; i += 2; break;
            // (A number of 64 bits is two of these.)
            case EGL_PROF_PROCESS_ID_NOK: process = MAKE_TUINT64((TUint)data[i + 2], (TUint)data[i + 1]); i += 3; break;
            case EGL_PROF_PROCESS_USED_PRIVATE_MEMORY_NOK: case EGL_PROF_PROCESS_USED_SHARED_MEMORY_NOK:
                if (process == self) ours += data[i + 1];
                else if (data[i + 1] > 500000) vsk_logf("  chip: program %u has %d KB\n", (TUint)process, data[i + 1] / 1024);
                i += 2; break;
            default: i++;
            }
        }
    vsk_logf("chip's memory, %s: %d KB of %d KB are taken, ours %d KB\n", aWhen, used / 1024, total / 1024, ours / 1024);
    }
