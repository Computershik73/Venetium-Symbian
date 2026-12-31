// Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).

#include "media.h"
#include "chip.h"

#include <e32base.h>
#include <e32svr.h>
#include <mdaaudiooutputstream.h>
#include <mda/common/audio.h>
#include <mmf/devvideo/devvideoconstants.h>
#include <mmf/devvideo/devvideoplay.h>
#include <string.h>

#include "../../engine/venetium_symbian/shell/vs_app.h"
#include "../../host/kernel/linux_abi.h"
#include "../../host/kernel/vsk.h"
#include "../../host/symbian/port.h"

static volatile TInt gVolume = 10;   // of KVsLoudest
TInt VsVolume() { return gVolume; }
void VsSetVolume(TInt aVolume) { gVolume = Max(0, Min(KVsLoudest, aVolume)); }

// ---- waiting for news in the engine's thread ---------------------------------------------------------------------

// The thread's own scheduler, which runs only within Wait().
class CVsLoop : public CActive
    {
public:
    static CVsLoop* NewL()
        {
        CVsLoop* self = new (ELeave) CVsLoop;
        CleanupStack::PushL(self);
        if (!CActiveScheduler::Current())
            {
            self->iOwn = new (ELeave) CActiveScheduler;
            CActiveScheduler::Install(self->iOwn);
            }
        CActiveScheduler::Add(self);
        User::LeaveIfError(self->iThread.Open(RThread().Id()));
        User::LeaveIfError(self->iTimer.CreateLocal());
        User::LeaveIfError(self->iLock.CreateLocal());
        self->iClock = new (ELeave) CClock(*self);
        self->Arm();
        CleanupStack::Pop(self);
        return self;
        }
    ~CVsLoop()
        {
        if (IsAdded()) { Wake(); Cancel(); }
        delete iClock;
        iTimer.Close();
        iThread.Close();
        iLock.Close();
        if (iOwn) { Deque(); CActiveScheduler::Install(NULL); delete iOwn; }
        }
    // Until there is news, or that long. -> whether there was.
    TBool Wait(TInt aMs)
        {
        if (!iNews && aMs > 0)
            {
            iClock->Start(iTimer, aMs);
            iRuns = ETrue;
            CActiveScheduler::Start();
            iRuns = EFalse;
            iClock->Cancel();
            }
        TBool news = iNews;
        iNews = EFalse;
        return news;
        }
    // From what happens within Wait().
    void News() { iNews = ETrue; if (iRuns) { iRuns = EFalse; CActiveScheduler::Stop(); } }
    // From any thread.
    void Wake()
        {
        iLock.Wait();
        if (iArmed) { iArmed = EFalse; TRequestStatus* status = &iStatus; iThread.RequestComplete(status, KErrNone); }
        iLock.Signal();
        }
private:
    class CClock : public CActive
        {
    public:
        CClock(CVsLoop& aLoop) : CActive(EPriorityStandard), iLoop(aLoop) { CActiveScheduler::Add(this); }
        ~CClock() { Cancel(); }
        void Start(RTimer& aTimer, TInt aMs) { iTimer = &aTimer; aTimer.HighRes(iStatus, aMs * 1000); SetActive(); }
        void RunL() { if (iLoop.iRuns) { iLoop.iRuns = EFalse; CActiveScheduler::Stop(); } }
        void DoCancel() { iTimer->Cancel(); }
        CVsLoop& iLoop;
        RTimer* iTimer;
        };
    friend class CClock;
    CVsLoop() : CActive(EPriorityHigh) {}
    void Arm() { iStatus = KRequestPending; SetActive(); iLock.Wait(); iArmed = ETrue; iLock.Signal(); }
    void RunL() { Arm(); News(); }
    void DoCancel() {}
    CActiveScheduler* iOwn;
    CClock* iClock;
    RThread iThread;
    RTimer iTimer;
    RFastLock iLock;
    TBool iNews, iRuns, iArmed;
    };

// ---- sound ----------------------------------------------------------------------------------------------------------

class CVsSound : public CBase, public MMdaAudioOutputStreamCallback
    {
public:
    ~CVsSound()
        {
        if (iStream && iOpen) iStream->Stop();
        delete iStream;
        for (TInt i = 0; i < KParts; i++) delete iPart[i];
        delete iLoop;
        }
    void OpenL(TInt aRate, TInt aChannels, TInt aFrames)
        {
        static const struct { TInt iRate, iCaps; } KRates[] = {
            {8000, TMdaAudioDataSettings::ESampleRate8000Hz}, {11025, TMdaAudioDataSettings::ESampleRate11025Hz}, {12000, TMdaAudioDataSettings::ESampleRate12000Hz},
            {16000, TMdaAudioDataSettings::ESampleRate16000Hz}, {22050, TMdaAudioDataSettings::ESampleRate22050Hz}, {24000, TMdaAudioDataSettings::ESampleRate24000Hz},
            {32000, TMdaAudioDataSettings::ESampleRate32000Hz}, {44100, TMdaAudioDataSettings::ESampleRate44100Hz}, {48000, TMdaAudioDataSettings::ESampleRate48000Hz}};
        TInt caps = 0;
        for (TUint i = 0; i < sizeof KRates / sizeof *KRates; i++) if (KRates[i].iRate == aRate) caps = KRates[i].iCaps;
        if (!caps || aChannels < 1 || aChannels > 2 || aFrames < 64 || aFrames > 65536) User::Leave(KErrNotSupported);
        iRate = aRate; iChannels = aChannels; iFrames = aFrames;
        TUint32 from = User::NTickCount();
        iLoop = CVsLoop::NewL();
        for (TInt i = 0; i < KParts; i++) iPart[i] = HBufC8::NewL(aFrames * aChannels * 2);
        iStream = CMdaAudioOutputStream::NewL(*this, EMdaPriorityNormal, EMdaPriorityPreferenceTimeAndQuality);
        iError = KRequestPending;
        iStream->Open(&iSettings);
        TUint32 began = User::NTickCount();
        while (iError == KRequestPending && User::NTickCount() - began < 4000) iLoop->Wait(500);
        User::LeaveIfError(iError == KRequestPending ? KErrTimedOut : iError);
        iOpen = ETrue;
        iStream->SetAudioPropertiesL(caps, aChannels == 2 ? TMdaAudioDataSettings::EChannelsStereo : TMdaAudioDataSettings::EChannelsMono);
        Loud();
        vsk_logf("sound: %d Hz, %d channels, open after %u ms\n", aRate, aChannels, User::NTickCount() - from);
        }
    long Wait(TInt aMs)
        {
        TUint32 began = User::NTickCount();
        while (iOut >= KParts && !iError)
            {
            TInt left = aMs - (TInt)(User::NTickCount() - began);
            if (left <= 0) return -L_EAGAIN;
            iLoop->Wait(left);
            }
        if (iError) return VsErrno(iError);
        // (What the device has is not heard yet: it says how far it is.)
        TInt64 heard = iStream->Position().Int64() * iRate / 1000000;
        return Max((TInt)(iWritten - heard), 0);
        }
    long Write(const TInt16* aSamples, TInt aLoud)
        {
        if (iError) return VsErrno(iError);
        if (iOut >= KParts) return -L_EAGAIN;
        if (iVolume != gVolume) Loud();
        HBufC8* part = iPart[iNext];
        iNext = (iNext + 1) % KParts;
        TPtr8 to = part->Des();
        to.Copy((const TUint8*)aSamples, iFrames * iChannels * 2);
        if (aLoud < 256)
            {
            TInt16* s = (TInt16*)to.Ptr();
            for (TInt i = 0; i < iFrames * iChannels; i++) s[i] = (TInt16)(s[i] * aLoud >> 8);
            }
        TRAPD(r, iStream->WriteL(*part));
        if (r != KErrNone) return VsErrno(r);
        iOut++;
        iWritten += iFrames;
        if (++iParts == 400)
            {
            const TUint32 now = User::NTickCount();
            if (iToldAt) vsk_logf("sound: %d ms of it in %u ms; it ran dry %d times\n", (TInt)((TInt64)iFrames * 400000 / iRate), now - iToldAt, iDry);
            iToldAt = now; iParts = iDry = 0;
            }
        return iFrames;
        }
private:
    enum { KParts = 4 };
    void Loud()
        {
        iVolume = gVolume;
        // (Its steps are even, ears' are not: the square of it.)
        iStream->SetVolume(iStream->MaxVolume() * iVolume * iVolume / (KVsLoudest * KVsLoudest));
        }
    void MaoscOpenComplete(TInt aError) { iError = aError; iLoop->News(); }
    void MaoscBufferCopied(TInt aError, const TDesC8&)
        {
        iOut--;
        if (aError != KErrNone && aError != KErrAbort) { vsk_logf("sound: a part: %d\n", aError); iError = aError; }
        iLoop->News();
        }
    void MaoscPlayComplete(TInt aError)
        {
        // (It ran dry: the next part begins it again.)
        iDry++;
        if (aError != KErrNone && aError != KErrUnderflow && aError != KErrCancel) { vsk_logf("sound: over: %d\n", aError); iError = aError; }
        iLoop->News();
        }
    CVsLoop* iLoop;
    CMdaAudioOutputStream* iStream;
    TMdaAudioDataSettings iSettings;
    HBufC8* iPart[KParts];
    TInt iRate, iChannels, iFrames, iNext, iOut, iError, iVolume, iParts, iDry;
    TUint32 iToldAt;
    TInt64 iWritten;
    TBool iOpen;
    };

// ---- films ------------------------------------------------------------------------------------------------------------

volatile TBool gVsUpright = ETrue;

class CVsFilm : public CBase, public MMMFDevVideoPlayObserver
    {
public:
    ~CVsFilm()
        {
        Give();
        if (iPlay && iReady && !iFatal) iPlay->Stop();
        delete iPlay;
        delete iLoop;
        }
    void OpenL(const VsFilm& aFilm)
        {
        iFilm = aFilm;
        TUint32 began = User::NTickCount();
        iLoop = CVsLoop::NewL();
        iPlay = CMMFDevVideoPlay::NewL(*this);
        TBuf8<80> mime;
        mime.Format(_L8("video/H264; profile-level-id=%02X%02X%02X"), aFilm.profile, aFilm.profile == 66 ? 0x80 : aFilm.profile == 77 ? 0x40 : 0x40, Max(10, Min(31, aFilm.level)));
        // (To look for it takes half a second: it is the same for the next film.)
        static TBuf8<80> known;
        static TUid knownDecoder;
        static TUncompressedVideoFormat knownOutput;
        TUid chosen = knownDecoder;
        const TBool again = known == mime;
        if (!again)
            {
            RArray<TUid> decoders;
            CleanupClosePushL(decoders);
            iPlay->FindDecodersL(mime, 0, decoders, EFalse);
            // One in hardware, for pictures so large.
            chosen = KNullUid;
            for (TInt i = 0; i < decoders.Count() && chosen == KNullUid; i++)
                {
                CVideoDecoderInfo* info = iPlay->VideoDecoderInfoLC(decoders[i]);
                TSize most = info->MaxPictureSize();
                if (info->Accelerated() && Max(aFilm.width, aFilm.height) <= Max(most.iWidth, most.iHeight) && aFilm.width * aFilm.height <= most.iWidth * most.iHeight) chosen = decoders[i];
                CleanupStack::PopAndDestroy(info);
                }
            CleanupStack::PopAndDestroy(&decoders);
            if (chosen == KNullUid) User::Leave(KErrNotSupported);
            }
        iDevice = iPlay->SelectDecoderL(chosen);
        CCompressedVideoFormat* format = CCompressedVideoFormat::NewL(mime);
        CleanupStack::PushL(format);
        iPlay->SetInputFormatL(iDevice, *format, EDuCodedPicture, EDuElementaryStream, ETrue);
        CleanupStack::PopAndDestroy(format);
        // Planes, as Chromium has pictures, with the colors as they are in the film.
        if (!again)
            {
            RArray<TUncompressedVideoFormat> formats;
            CleanupClosePushL(formats);
            iPlay->GetOutputFormatListL(iDevice, formats);
            TInt best = -1;
            for (TInt i = 0; i < formats.Count() && best < 0; i++)
                {
                const TYuvFormat& f = formats[i].iYuvFormat;
                if (formats[i].iDataFormat == EYuvRawData && f.iPattern == EYuv420Chroma1 && f.iDataLayout == EYuvDataPlanar && f.iCoefficients == EYuvBt601Range0) best = i;
                }
            if (best < 0) User::Leave(KErrNotSupported);
            knownOutput = formats[best];
            knownDecoder = chosen;
            known = mime;
            CleanupStack::PopAndDestroy(&formats);
            }
        iPlay->SetOutputFormatL(iDevice, knownOutput);
        // With the first picture's header it is ready after 0.5 s and has 14 MB of the
        // chip's 32 for 640x360; without, after 1.6 s, with 20 MB: for the largest there are.
        // (Last: told of it before, it has no planes to choose.)
        TSize seen(aFilm.width, aFilm.height);
        if (aFilm.first)
            {
            TVideoInputBuffer first;
            first.iData.Set((TUint8*)aFilm.first, aFilm.first_size, aFilm.first_size);
            TVideoPictureHeader* header = NULL;
            TRAPD(h, header = iPlay->GetHeaderInformationL(EDuCodedPicture, EDuElementaryStream, &first));
            if (header)
                {
                TRAP(h, iPlay->ConfigureDecoderL(*header));
                if (header->iDisplayedRect.Width() > 0 && header->iDisplayedRect.Height() > 0) seen = header->iDisplayedRect.Size();
                iPlay->ReturnHeader(header);
                }
            if (h != KErrNone || !header) vsk_logf("film: its header: %d\n", h);
            }
        TSize to;
        iWhole = KMaxTInt;
        iSeen = seen; iUpright = gVsUpright;
        if (VsFilmFits(seen.iWidth, seen.iHeight, iUpright, &to.iWidth, &to.iHeight))
            {
            TRAPD(s, iPlay->SetPostProcessTypesL(iDevice, EPpScale); iPlay->SetScaleOptionsL(iDevice, to, ETrue));
            if (s == KErrNone) iWhole = Max(seen.iWidth, seen.iHeight);
            vsk_logf("film: %dx%d are made %dx%d: %d\n", seen.iWidth, seen.iHeight, to.iWidth, to.iHeight, s);
            }
        iPlay->SynchronizeDecoding(EFalse);
        TRAP_IGNORE(iPlay->SetVideoDestScreenL(EFalse));
        // (Else it has five of 1.2 MB, out of this program's heap. A picture is never
        // larger than half of what it is unpacked.)
        CMMFDevVideoPlay::TBufferOptions options;
        iPlay->GetBufferOptions(options);
        options.iMaxInputBufferSize = Max(0x40000, (aFilm.width * aFilm.height * 3 / 4 + 0xffff) & ~0xffff);
        TRAPD(o, iPlay->SetBufferOptionsL(options));
        if (o != KErrNone) vsk_logf("film: its buffers: %d\n", o);
        VsHeapTell("before a film");
        VsChipMemory("before a film");
        iError = KRequestPending;
        iPlay->Initialize();
        const TUint32 asked = User::NTickCount();
        while (iError == KRequestPending && User::NTickCount() - asked < 6000) iLoop->Wait(500);
        User::LeaveIfError(iError == KRequestPending ? KErrTimedOut : iError);
        iReady = ETrue;
        iPlay->Start();
        VsChipMemory("with a film");
        VsHeapTell("with a film");
        vsk_logf("film: %dx%d, profile %d, level %d, by %08x, ready after %u ms\n", aFilm.width, aFilm.height, aFilm.profile, aFilm.level, chosen.iUid, User::NTickCount() - began);
        }
    long Put(const TUint8* aData, TInt aSize, TInt64 aTime)
        {
        if (iError) return VsErrno(iError);
        if (aSize & VS_FILM_KEY)
            {
            aSize &= ~VS_FILM_KEY;
            // (Upright for another size than lying: only where that is so.)
            TSize one(iSeen), other(iSeen);
            if (iUpright != gVsUpright && (VsFilmFits(iSeen.iWidth, iSeen.iHeight, 0, &one.iWidth, &one.iHeight), VsFilmFits(iSeen.iWidth, iSeen.iHeight, 1, &other.iWidth, &other.iHeight), one != other)) return -L_EAGAIN;
            }
        if (iPlay->NumFreeBuffers() == 0) return 0;
        TInt given = 0;
        TRAPD(r, given = PutL(aData, aSize, aTime));
        return r == KErrNone ? given : VsErrno(r);
        }
    long Get(VsPicture* aTo)
        {
        Give();
        if (iError) return VsErrno(iError);
        TInt got = 0;
        TRAPD(r, got = GetL(aTo));
        return r == KErrNone ? got : VsErrno(r);
        }
    long Wait(TInt aMs)
        {
        iLoop->Wait(aMs);
        return iError ? VsErrno(iError) : 0;
        }
    void Wake() { iLoop->Wake(); }
private:
    TInt PutL(const TUint8* aData, TInt aSize, TInt64 aTime)
        {
        TVideoInputBuffer* b = iPlay->GetBufferL(aSize);
        if (!b) return 0;
        b->iData.Copy(aData, aSize);
        b->iOptions = TVideoInputBuffer::EPresentationTimestamp | TVideoInputBuffer::ESequenceNumber;
        b->iPresentationTimestamp = aTime;
        b->iSequenceNumber = iSequence++;
        b->iPreRoll = EFalse;
        iPlay->WriteCodedDataL(b);
        return 1;
        }
    TInt GetL(VsPicture* aTo)
        {
        TUint count = 0;
        TTimeIntervalMicroSeconds first, last;
        iPlay->GetNewPictureInfo(count, first, last);
        if (!count) return 0;
        iTaken = iPlay->NextPictureL();
        if (!iTaken) return 0;
        const TPictureData& d = iTaken->iData;
        if (iGot++ == 20) VsChipMemory("while a film plays");
        const TInt w = d.iDataSize.iWidth, h = d.iDataSize.iHeight;
        if (d.iDataFormat != EYuvRawData || !d.iRawData || d.iRawData->Length() < w * h * 3 / 2) User::Leave(KErrCorrupt);
        aTo->planes[0] = d.iRawData->Ptr();
        aTo->planes[1] = aTo->planes[0] + w * h;
        aTo->planes[2] = aTo->planes[1] + w * h / 4;
        aTo->strides[0] = w;
        aTo->strides[1] = aTo->strides[2] = w / 2;
        aTo->smaller = iWhole != KMaxTInt && Max(w, h) < iWhole;
        aTo->width = w;
        aTo->height = h;
        aTo->time_us = iTaken->iTimestamp.Int64();
        // (A film that is watched keeps the light on.)
        if (User::NTickCount() - iLight > 3000) { iLight = User::NTickCount(); User::ResetInactivityTime(); }
        return 1;
        }
    void Give() { if (iTaken) { iPlay->ReturnPicture(iTaken); iTaken = NULL; } }

    // MMMFDevVideoPlayObserver
    void MdvpoNewBuffers() { iLoop->News(); }
    void MdvpoReturnPicture(TVideoPicture*) {}
    void MdvpoSupplementalInformation(const TDesC8&, const TTimeIntervalMicroSeconds&, const TPictureId&) {}
    void MdvpoPictureLoss() {}
    void MdvpoPictureLoss(const TArray<TPictureId>&) {}
    void MdvpoSliceLoss(TUint, TUint, const TPictureId&) {}
    void MdvpoReferencePictureSelection(const TDesC8&) {}
    void MdvpoTimedSnapshotComplete(TInt, TPictureData*, const TTimeIntervalMicroSeconds&, const TPictureId&) {}
    void MdvpoNewPictures() { iLoop->News(); }
    void MdvpoFatalError(TInt aError) { vsk_logf("film: the decoder gives up: %d\n", aError); iError = aError ? aError : KErrGeneral; iFatal = ETrue; iLoop->News(); }
    void MdvpoInitComplete(TInt aError) { iError = aError; iLoop->News(); }
    void MdvpoStreamEnd() { iLoop->News(); }

    CVsLoop* iLoop;
    CMMFDevVideoPlay* iPlay;
    VsFilm iFilm;
    THwDeviceId iDevice;
    TVideoPicture* iTaken;
    TSize iSeen; TBool iUpright;   // (for which of both ways of the screen its pictures are)
    TInt iError, iWhole;   // (iWhole: the longer side of what is made smaller)
    TUint iSequence, iLight, iGot;
    TBool iReady, iFatal;
    };

// ---- by their numbers -----------------------------------------------------------------------------------------------------

enum { KMost = 8 };
static CVsSound* gSounds[KMost];
static CVsFilm* gFilms[KMost];

template <class T> static long Place(T** aAll, T* aOne)
    {
    for (TInt i = 0; i < KMost; i++)
        if (__sync_bool_compare_and_swap(&aAll[i], (T*)NULL, aOne)) return i + 1;
    return -L_ENOMEM;
    }
template <class T> static T* Of(T** aAll, long aNumber) { return aNumber > 0 && aNumber <= KMost ? aAll[aNumber - 1] : NULL; }

// The program ends (VsMediaLeave): whoever calls next closes what is its own, and does not
// get back to the engine, which would stumble over that. gOpening: is about to have one.
static volatile TBool gLeaving;
static TInt gOpening;
static void Rest() { for (;;) User::After(60000000); }

long VsMedia(long n, long a, long b, long c, long d, long e)
    {
    if (gLeaving && n != VS_APP_film_wake)
        {
        if (n >= VS_APP_sound_wait && n <= VS_APP_sound_close && Of(gSounds, a)) { delete gSounds[a - 1]; gSounds[a - 1] = NULL; }
        if (n > VS_APP_film_open && n <= VS_APP_film_close && Of(gFilms, a)) { delete gFilms[a - 1]; gFilms[a - 1] = NULL; }
        Rest();
        }
    if (n == VS_APP_sound_open || n == VS_APP_film_open)
        {
        TInt r = KErrNoMemory;
        long number = 0;
        __sync_fetch_and_add(&gOpening, 1);
        if (n == VS_APP_sound_open)
            {
            CVsSound* sound = new CVsSound;
            if (sound) { TRAP(r, sound->OpenL(a, b, c)); }
            if (r != KErrNone || gLeaving || (number = Place(gSounds, sound)) <= 0) delete sound;
            }
        else
            {
            CVsFilm* film = new CVsFilm;
            if (film) { TRAP(r, film->OpenL(*(const VsFilm*)a)); }
            if (r != KErrNone || gLeaving || (number = Place(gFilms, film)) <= 0) delete film;
            }
        __sync_fetch_and_sub(&gOpening, 1);
        if (gLeaving && number <= 0) Rest();
        if (number > 0) return number;
        vsk_logf("%s: %d\n", n == VS_APP_sound_open ? "sound" : "film", r);
        return number < 0 ? number : VsErrno(r);
        }
    if (n >= VS_APP_sound_wait && n <= VS_APP_sound_close)
        {
        CVsSound* sound = Of(gSounds, a);
        if (!sound) return -L_EBADF;
        switch (n)
            {
            case VS_APP_sound_wait: return sound->Wait(b);
            case VS_APP_sound_write: return sound->Write((const TInt16*)b, c);
            case VS_APP_sound_close: delete sound; gSounds[a - 1] = NULL; return 0;
            }
        }
    CVsFilm* film = Of(gFilms, a);
    if (!film) return -L_EBADF;
    switch (n)
        {
        case VS_APP_film_put: return film->Put((const TUint8*)b, c, MAKE_TINT64((TUint)e, (TUint)d));
        case VS_APP_film_get: return film->Get((VsPicture*)b);
        case VS_APP_film_wait: return film->Wait(b);
        case VS_APP_film_wake: film->Wake(); return 0;
        case VS_APP_film_close: delete film; gFilms[a - 1] = NULL; return 0;
        }
    return -L_ENOSYS;
    }

// Each is closed by its own thread, which hears of it within half a second. A program that
// ends with the decoder open can leave the graphics chip, and so the phone, standing still.
void VsMediaLeave()
    {
    gLeaving = ETrue;
    const TUint32 began = User::NTickCount();
    TInt left = 1;
    while (left && User::NTickCount() - began < 3000)
        {
        left = gOpening;
        for (TInt i = 0; i < KMost; i++) left += (gSounds[i] != NULL) + (gFilms[i] != NULL);
        if (left) User::After(20000);
        }
    vsk_logf("sound and films are closed after %u ms, %d are left\n", User::NTickCount() - began, left);
    }
