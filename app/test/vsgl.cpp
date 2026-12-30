// Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
// What a phone's graphics chip can do, as Chromium would use it: OpenGL ES 2 in
// a window, from a thread that does not own the window; the time of shaders,
// uploads and full screens; how much memory it has for tiles. The answers are in
// E:\VenetiumTest\vsgl.log. Ends by itself.
#include <e32std.h>
#include <e32base.h>
#include <e32math.h>
#include <f32file.h>
#include <w32std.h>
#include <hal.h>
#include <string.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES2/gl2.h>
#include <GLES2/gl2ext.h>

#ifndef GL_BGRA_EXT
#define GL_BGRA_EXT 0x80E1
#endif

static RFs gFs;   // (shared by both threads, and so is the file)
static RFile gLog;

static void Say(TRefByValue<const TDesC8> aFormat, ...)
    {
    VA_LIST list;
    VA_START(list, aFormat);
    TBuf8<900> line;
    TInt error = 0;
    TRAP(error, line.AppendFormatList(aFormat, list));
    line.Append('\n');
    gLog.Write(line);
    gLog.Flush();
    }

static void SayLong(const char* aName, const char* aText)
    {
    if (!aText) aText = "(null)";
    TPtrC8 name((const TUint8*)aName), text((const TUint8*)aText);
    gLog.Write(name); gLog.Write(_L8(": ")); gLog.Write(text); gLog.Write(_L8("\n"));
    gLog.Flush();
    }

static TInt Us(TUint32 aFrom) { return (TInt)((TInt64)(User::FastCounter() - aFrom) * 1000000 / 32768); }

struct TJob { GLuint iTarget[2]; volatile TInt iDrawn, iShown; EGLContext iSecond; EGLSurface iHidden; RWindow* iWindow; TSize iSize; EGLDisplay iDisplay; EGLConfig iConfig; EGLSurface iSurface; EGLContext iContext; };

static GLuint Shader(GLenum aType, const char* aText)
    {
    GLuint s = glCreateShader(aType);
    glShaderSource(s, 1, &aText, NULL);
    glCompileShader(s);
    GLint good = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &good);
    if (!good) { char t[500]; GLsizei n = 0; glGetShaderInfoLog(s, 499, &n, t); t[n < 0 ? 0 : n] = 0; SayLong("shader fails", t); }
    return s;
    }

static GLuint Program(const char* aName, const char* aFragment)
    {
    static const char vertex[] = "attribute vec4 p; attribute vec2 t; varying mediump vec2 v; uniform mat4 m; void main() { gl_Position = m * p; v = t; }";
    TUint32 from = User::FastCounter();
    GLuint p = glCreateProgram(), a = Shader(GL_VERTEX_SHADER, vertex), b = Shader(GL_FRAGMENT_SHADER, aFragment);
    glAttachShader(p, a); glAttachShader(p, b);
    glBindAttribLocation(p, 0, "p"); glBindAttribLocation(p, 1, "t");
    glLinkProgram(p);
    GLint good = 0;
    glGetProgramiv(p, GL_LINK_STATUS, &good);
    TInt us = Us(from);
    TPtrC8 name((const TUint8*)aName);
    Say(_L8("program %S: %d, %d us, error %x"), &name, good, us, glGetError());
    glUseProgram(p);
    static const GLfloat one[16] = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
    glUniformMatrix4fv(glGetUniformLocation(p, "m"), 1, GL_FALSE, one);
    glUniform1i(glGetUniformLocation(p, "s"), 0);
    return p;
    }

static void Quad(GLfloat x0, GLfloat y0, GLfloat x1, GLfloat y1)
    {
    GLfloat v[] = {x0, y0, 0, 1, x1, y0, 1, 1, x0, y1, 0, 0, x1, y1, 1, 0};
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 16, v);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 16, v + 2);
    glEnableVertexAttribArray(0); glEnableVertexAttribArray(1);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    }

static GLuint Texture(TInt aSize, GLenum aFormat, GLenum aType, const void* aPixels)
    {
    GLuint t = 0;
    glGenTextures(1, &t);
    glBindTexture(GL_TEXTURE_2D, t);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, aFormat, aSize, aSize, 0, aFormat, aType, aPixels);
    return t;
    }

static void Frames(const char* aName, const TJob& aJob, TInt aLayers, TBool aTiles)
    {
    User::ResetInactivityTime();
    // The chip's part alone, then with the wait for the screen.
    TUint32 from = User::FastCounter();
    for (TInt i = 0; i < 10; i++) { glClear(GL_COLOR_BUFFER_BIT); for (TInt k = 0; k < aLayers * (aTiles ? 6 : 1); k++) if (aTiles) Quad(-1 + (k & 1) * 1.42f, 1 - (k / 2 + 1) * 0.8f, 0.42f + (k & 1) * 1.42f, 1 - (k / 2) * 0.8f); else Quad(-1, -1, 1, 1); glFinish(); }
    TInt alone = Us(from) / 10;
    from = User::FastCounter();
    const TInt KFrames = 20;
    TInt first = 0;
    for (TInt i = 0; i < KFrames; i++)
        {
        glClear(GL_COLOR_BUFFER_BIT);
        for (TInt k = 0; k < aLayers; k++)
            {
            if (!aTiles) { Quad(-1, -1, 1, 1); continue; }
            for (TInt y = 0; y < 3; y++) for (TInt x = 0; x < 2; x++)
                {
                GLfloat x0 = -1 + x * 1.42f, y1 = 1 - y * 0.8f + (i % 10) * 0.02f;
                Quad(x0, y1 - 0.8f, x0 + 1.42f, y1);
                }
            }
        eglSwapBuffers(aJob.iDisplay, aJob.iSurface);
        if (i == 0) first = Us(from);
        }
    TPtrC8 name((const TUint8*)aName);
    TInt all = Us(from);
    Say(_L8("%S: %d us drawn, %d us a frame shown (the first %d), error %x"), &name, alone, (all - first) / (KFrames - 1), first, glGetError());
    }

// As the engine would: from a thread without a window, into textures that the
// window's thread shows.
static TInt Behind(TAny* aJob)
    {
    TJob& job = *(TJob*)aJob;
    CTrapCleanup* cleanup = CTrapCleanup::New();
    EGLBoolean made = eglMakeCurrent(job.iDisplay, job.iHidden, job.iHidden, job.iSecond);
    Say(_L8("behind: current %d, error %x"), made, eglGetError());
    TUint32* pixels = new TUint32[256 * 256];
    for (TInt i = 0; i < 256 * 256; i++) pixels[i] = (i & 0x1010) ? 0xff2060c0 : 0xffffffff;
    GLuint tile = Texture(256, GL_RGBA, GL_UNSIGNED_BYTE, pixels), buffers[2] = {0, 0};
    glGenFramebuffers(2, buffers);
    for (TInt i = 0; i < 2; i++)
        {
        glGenTextures(1, &job.iTarget[i]);
        glBindTexture(GL_TEXTURE_2D, job.iTarget[i]);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 360, 532, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
        glBindFramebuffer(GL_FRAMEBUFFER, buffers[i]);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, job.iTarget[i], 0);
        }
    Say(_L8("behind: a target %x, error %x"), glCheckFramebufferStatus(GL_FRAMEBUFFER), glGetError());
    Program("behind", "precision mediump float; uniform sampler2D s; varying mediump vec2 v; void main() { gl_FragColor = texture2D(s, v); }");
    glBindTexture(GL_TEXTURE_2D, tile);
    glViewport(0, 0, 360, 532);
    TUint32 from = User::FastCounter();
    TInt64 drawing = 0;
    for (TInt i = 0; i < 60; i++)
        {
        while (job.iShown < i - 1) User::After(1000);
        TUint32 began = User::FastCounter();
        glBindFramebuffer(GL_FRAMEBUFFER, buffers[i & 1]);
        glClear(GL_COLOR_BUFFER_BIT);
        for (TInt y = 0; y < 3; y++) for (TInt x = 0; x < 2; x++) { GLfloat x0 = -1 + x * 1.42f, y1 = 1 - y * 0.9f + (i % 10) * 0.03f; Quad(x0, y1 - 0.9f, x0 + 1.42f, y1); }
        glFinish();
        drawing += User::FastCounter() - began;
        job.iDrawn = i + 1;
        }
    Say(_L8("behind: 60 frames in %d ms, of them drawing %d us each, error %x"), Us(from) / 1000, (TInt)(drawing * 1000000 / 32768 / 60), glGetError());
    glFinish();
    eglMakeCurrent(job.iDisplay, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    delete[] pixels;
    delete cleanup;
    return KErrNone;
    }

static TInt Draw(TAny* aJob)
    {
    TJob& job = *(TJob*)aJob;
    EGLBoolean made = eglMakeCurrent(job.iDisplay, job.iSurface, job.iSurface, job.iContext);
    Say(_L8("current: %d, error %x"), made, eglGetError());
    if (!made) return 1;
    SayLong("vendor", (const char*)glGetString(GL_VENDOR));
    SayLong("renderer", (const char*)glGetString(GL_RENDERER));
    SayLong("version", (const char*)glGetString(GL_VERSION));
    SayLong("language", (const char*)glGetString(GL_SHADING_LANGUAGE_VERSION));
    SayLong("extensions", (const char*)glGetString(GL_EXTENSIONS));
    static const struct { GLenum iWhat; const char* iName; } KLimits[] = {
        {GL_MAX_TEXTURE_SIZE, "texture size"}, {GL_MAX_RENDERBUFFER_SIZE, "renderbuffer size"}, {GL_MAX_TEXTURE_IMAGE_UNITS, "texture units"},
        {GL_MAX_VERTEX_TEXTURE_IMAGE_UNITS, "vertex texture units"}, {GL_MAX_VERTEX_ATTRIBS, "attributes"}, {GL_MAX_VERTEX_UNIFORM_VECTORS, "vertex uniforms"},
        {GL_MAX_FRAGMENT_UNIFORM_VECTORS, "fragment uniforms"}, {GL_MAX_VARYING_VECTORS, "varyings"}, {GL_NUM_SHADER_BINARY_FORMATS, "shader binary formats"},
        {GL_NUM_COMPRESSED_TEXTURE_FORMATS, "compressed formats"}, {GL_IMPLEMENTATION_COLOR_READ_FORMAT, "read format"}, {GL_IMPLEMENTATION_COLOR_READ_TYPE, "read type"}};
    for (TUint i = 0; i < sizeof KLimits / sizeof *KLimits; i++) { GLint v[4] = {-1, 0, 0, 0}; glGetIntegerv(KLimits[i].iWhat, v); TPtrC8 name((const TUint8*)KLimits[i].iName); Say(_L8("  %S: %d"), &name, v[0]); }
    for (TInt i = 0; i < 4; i++) { GLint range[2] = {0, 0}, bits = 0; static const GLenum kinds[] = {GL_LOW_FLOAT, GL_MEDIUM_FLOAT, GL_HIGH_FLOAT, GL_HIGH_INT}; glGetShaderPrecisionFormat(GL_FRAGMENT_SHADER, kinds[i], range, &bits); Say(_L8("  fragment precision %d: range %d %d, bits %d"), i, range[0], range[1], bits); }
    glViewport(0, 0, job.iSize.iWidth, job.iSize.iHeight);
    glClearColor(1, 1, 1, 1);
    GLuint copy = Program("texture", "precision mediump float; uniform sampler2D s; varying mediump vec2 v; void main() { gl_FragColor = texture2D(s, v); }");
    GLuint swap = Program("texture, red and blue changed", "precision mediump float; uniform sampler2D s; varying mediump vec2 v; void main() { gl_FragColor = texture2D(s, v).bgra; }");
    GLuint blur = Program("eight reads", "precision mediump float; uniform sampler2D s; varying mediump vec2 v; void main() { vec4 c = vec4(0.0); c += texture2D(s, v); c += texture2D(s, v + vec2(0.01)); c += texture2D(s, v + vec2(0.02)); c += texture2D(s, v + vec2(0.03)); c += texture2D(s, v - vec2(0.01)); c += texture2D(s, v - vec2(0.02)); c += texture2D(s, v - vec2(0.03)); c += texture2D(s, v + vec2(0.0, 0.01)); gl_FragColor = c / 8.0; }");
    GLuint high = Program("high precision", "precision highp float; uniform sampler2D s; varying mediump vec2 v; void main() { highp vec2 w = v * 1000.0; gl_FragColor = texture2D(s, fract(w)); }");
    const TInt KTile = 256;
    TUint32* pixels = new TUint32[512 * 512];
    if (!pixels) { Say(_L8("no memory")); return 1; }
    for (TInt y = 0; y < 512; y++) for (TInt x = 0; x < 512; x++) pixels[y * 512 + x] = 0xff000000 | (x * 255 / 512) << 16 | (y * 255 / 512) << 8 | (((x ^ y) & 32) ? 255 : 0);
    TUint32 from = User::FastCounter();
    GLuint rgba = Texture(KTile, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
    glFinish();
    Say(_L8("a tile, RGBA: %d us, error %x"), Us(from), glGetError());
    from = User::FastCounter();
    GLuint bgra = Texture(KTile, GL_BGRA_EXT, GL_UNSIGNED_BYTE, pixels);
    glFinish();
    GLenum error = glGetError();
    Say(_L8("a tile, BGRA: %d us, error %x"), Us(from), error);
    if (error) glBindTexture(GL_TEXTURE_2D, rgba);
    from = User::FastCounter();
    for (TInt i = 0; i < 10; i++) glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, KTile, KTile, error ? GL_RGBA : GL_BGRA_EXT, GL_UNSIGNED_BYTE, pixels);
    glFinish();
    Say(_L8("the same tile again, ten times: %d us each, error %x"), Us(from) / 10, glGetError());
    from = User::FastCounter();
    GLuint small = Texture(KTile, GL_RGB, GL_UNSIGNED_SHORT_5_6_5, pixels);
    glFinish();
    Say(_L8("a tile of 16 bits: %d us, error %x"), Us(from), glGetError());
    glDeleteTextures(1, &small);
    glBindTexture(GL_TEXTURE_2D, error ? rgba : bgra);
    glUseProgram(copy);
    Frames("a screen, one layer", job, 1, EFalse);
    Frames("a screen, two layers", job, 2, EFalse);
    Frames("a screen, four layers", job, 4, EFalse);
    Frames("tiles that move, as a page scrolls", job, 1, ETrue);
    glEnable(GL_BLEND); glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    Frames("two layers, mixed", job, 2, EFalse);
    glDisable(GL_BLEND);
    glUseProgram(swap); Frames("red and blue changed", job, 1, EFalse);
    glUseProgram(high); Frames("high precision", job, 1, EFalse);
    glUseProgram(blur); Frames("eight reads", job, 1, EFalse);
    glUseProgram(copy);
    // Drawing into a texture, as the engine does for tiles.
    GLuint target = Texture(KTile, GL_RGBA, GL_UNSIGNED_BYTE, NULL), buffer = 0;
    glGenFramebuffers(1, &buffer);
    glBindFramebuffer(GL_FRAMEBUFFER, buffer);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, target, 0);
    Say(_L8("drawing into a texture: %x, error %x"), glCheckFramebufferStatus(GL_FRAMEBUFFER), glGetError());
    glViewport(0, 0, KTile, KTile);
    glBindTexture(GL_TEXTURE_2D, rgba);
    from = User::FastCounter();
    for (TInt i = 0; i < 20; i++) Quad(-1, -1, 1, 1);
    glFinish();
    Say(_L8("  20 times all of it: %d us each"), Us(from) / 20);
    from = User::FastCounter();
    glReadPixels(0, 0, KTile, KTile, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
    Say(_L8("  read back: %d us, error %x, a pixel %08x"), Us(from), glGetError(), pixels[1000]);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(0, 0, job.iSize.iWidth, job.iSize.iHeight);
    // How many tiles there is room for (each is drawn, so that it is really there).
    static GLuint many[400];
    TInt count = 0, before = 0, after = 0;
    HAL::Get(HALData::EMemoryRAMFree, before);
    from = User::FastCounter();
    for (; count < 400; count++)
        {
        many[count] = Texture(KTile, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
        if (glGetError() != GL_NO_ERROR) break;
        if (count % 8 == 0) { Quad(-1, -1, 1, 1); if (count % 40 == 0) eglSwapBuffers(job.iDisplay, job.iSurface); if (glGetError() != GL_NO_ERROR) break; }
        }
    HAL::Get(HALData::EMemoryRAMFree, after);
    Say(_L8("tiles of 256 KB: %d, %d ms, of the phone's memory %d KB"), count, Us(from) / 1000, (before - after) / 1024);
    glDeleteTextures(count, many);
    glDeleteTextures(1, &target); glDeleteFramebuffers(1, &buffer);
    glFinish();
    delete[] pixels;
    RThread thread;
    if (thread.Create(_L("vsgl-behind"), Behind, 0x10000, &User::Allocator(), &job) != KErrNone) return 1;
    TRequestStatus done;
    thread.Logon(done);
    thread.Resume();
    glUseProgram(copy);
    TUint32 swapping = 0;
    for (TInt i = 0; i < 60 && done == KRequestPending; i++)
        {
        while (job.iDrawn <= i && done == KRequestPending) User::After(1000);
        TUint32 began = User::FastCounter();
        glBindTexture(GL_TEXTURE_2D, job.iTarget[i & 1]);
        Quad(-1, -0.83f, 1, 0.83f);
        eglSwapBuffers(job.iDisplay, job.iSurface);
        swapping += User::FastCounter() - began;
        job.iShown = i + 1;
        }
    User::WaitForRequest(done);
    Say(_L8("shown in the window's thread: %d us each, error %x; the other ended %d, type %d"), (TInt)((TInt64)swapping * 1000000 / 32768 / 60), glGetError(), done.Int(), thread.ExitType());
    thread.Close();
    Say(_L8("all right"));
    eglMakeCurrent(job.iDisplay, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    return KErrNone;
    }

static void RunL()
    {
    User::LeaveIfError(gFs.Connect());
    gFs.ShareAuto();
    gFs.MkDirAll(_L("E:\\VenetiumTest\\"));
    if (gLog.Replace(gFs, _L("E:\\VenetiumTest\\vsgl.log"), EFileWrite | EFileShareAny) != KErrNone) User::LeaveIfError(gLog.Replace(gFs, _L("C:\\Data\\vsgl.log"), EFileWrite | EFileShareAny));

    Say(_L8("a window"));
    RWsSession session;
    User::LeaveIfError(session.Connect());
    CWsScreenDevice* screen = new (ELeave) CWsScreenDevice(session);
    User::LeaveIfError(screen->Construct());
    RWindowGroup group(session);
    User::LeaveIfError(group.Construct(1, ETrue));
    group.SetOrdinalPosition(0, 1000);
    User::ResetInactivityTime();
    RWindow window(session);
    User::LeaveIfError(window.Construct(group, 2));
    TJob job;
    job.iWindow = &window;
    job.iSize = screen->SizeInPixels();
    window.SetExtent(TPoint(0, 0), job.iSize);
    window.SetRequiredDisplayMode(EColor16MU);
    window.Activate();
    session.Flush();
    job.iDisplay = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    EGLint major = 0, minor = 0;
    EGLBoolean good = eglInitialize(job.iDisplay, &major, &minor);
    Say(_L8("screen %d x %d, EGL %d.%d: %d"), job.iSize.iWidth, job.iSize.iHeight, major, minor, good);
    SayLong("EGL vendor", eglQueryString(job.iDisplay, EGL_VENDOR));
    SayLong("EGL version", eglQueryString(job.iDisplay, EGL_VERSION));
    SayLong("EGL extensions", eglQueryString(job.iDisplay, EGL_EXTENSIONS));
    static const char* const KFunctions[] = {"eglCreateImageKHR", "eglCreateSyncKHR", "eglClientWaitSyncKHR", "glEGLImageTargetTexture2DOES", "glMapBufferOES", "glDiscardFramebufferEXT", "glGenVertexArraysOES", "eglSwapBuffersRegion2NOK", "eglPostSubBufferNV", "glGetProgramBinaryOES"};
    for (TUint i = 0; i < sizeof KFunctions / sizeof *KFunctions; i++) { TPtrC8 name((const TUint8*)KFunctions[i]); Say(_L8("  %S: %d"), &name, eglGetProcAddress(KFunctions[i]) != NULL); }
    static const EGLint wanted[] = {EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT, EGL_SURFACE_TYPE, EGL_WINDOW_BIT, EGL_RED_SIZE, 5, EGL_NONE};
    EGLConfig configs[60];
    EGLint count = 0;
    eglChooseConfig(job.iDisplay, wanted, configs, 60, &count);
    TInt best = -1;
    for (TInt i = 0; i < count; i++)
        {
        EGLint r = 0, g = 0, b = 0, a = 0, depth = 0, stencil = 0, samples = 0, kind = 0, id = 0, swap = 0;
        eglGetConfigAttrib(job.iDisplay, configs[i], EGL_RED_SIZE, &r); eglGetConfigAttrib(job.iDisplay, configs[i], EGL_GREEN_SIZE, &g); eglGetConfigAttrib(job.iDisplay, configs[i], EGL_BLUE_SIZE, &b); eglGetConfigAttrib(job.iDisplay, configs[i], EGL_ALPHA_SIZE, &a);
        eglGetConfigAttrib(job.iDisplay, configs[i], EGL_DEPTH_SIZE, &depth); eglGetConfigAttrib(job.iDisplay, configs[i], EGL_STENCIL_SIZE, &stencil); eglGetConfigAttrib(job.iDisplay, configs[i], EGL_SAMPLES, &samples); eglGetConfigAttrib(job.iDisplay, configs[i], EGL_SURFACE_TYPE, &kind); eglGetConfigAttrib(job.iDisplay, configs[i], EGL_CONFIG_ID, &id); eglGetConfigAttrib(job.iDisplay, configs[i], EGL_MIN_SWAP_INTERVAL, &swap);
        Say(_L8("  config %d: %d%d%d%d depth %d stencil %d samples %d surfaces %x least interval %d"), id, r, g, b, a, depth, stencil, samples, kind, swap);
        if (best < 0 && r == 8 && samples == 0 && depth == 0) best = i;
        }
    if (best < 0) best = 0;
    if (!count) { Say(_L8("no config")); return; }
    job.iConfig = configs[best];
    TUint32 from = User::FastCounter();
    job.iSurface = eglCreateWindowSurface(job.iDisplay, job.iConfig, &window, NULL);
    Say(_L8("the window's surface: %d, %d us, error %x"), job.iSurface != EGL_NO_SURFACE, Us(from), eglGetError());
    static const EGLint two[] = {EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE};
    from = User::FastCounter();
    job.iContext = eglCreateContext(job.iDisplay, job.iConfig, EGL_NO_CONTEXT, two);
    Say(_L8("a context: %d, %d us, error %x"), job.iContext != EGL_NO_CONTEXT, Us(from), eglGetError());
    EGLContext second = eglCreateContext(job.iDisplay, job.iConfig, job.iContext, two);
    Say(_L8("a second one that shares: %d, error %x"), second != EGL_NO_CONTEXT, eglGetError());
    static const EGLint little[] = {EGL_WIDTH, 1, EGL_HEIGHT, 1, EGL_NONE};
    EGLSurface hidden = eglCreatePbufferSurface(job.iDisplay, job.iConfig, little);
    Say(_L8("a hidden surface: %d, error %x"), hidden != EGL_NO_SURFACE, eglGetError());
    job.iSecond = second; job.iHidden = hidden; job.iDrawn = job.iShown = 0;
    Say(_L8("drawing: %d"), Draw(&job));
    eglDestroySurface(job.iDisplay, job.iSurface);
    eglTerminate(job.iDisplay);
    window.Close(); group.Close(); delete screen; session.Close();
    }

GLDEF_C TInt E32Main()
    {
    CTrapCleanup* cleanup = CTrapCleanup::New();
    TRAPD(r, RunL());
    Say(_L8("end: %d"), r);
    delete cleanup;
    return r;
    }
