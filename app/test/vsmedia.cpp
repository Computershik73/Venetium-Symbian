// Copyright 2026 The Venetium-symbian Authors. GPL-3.0 (see LICENSE).
// What a phone has for sound and films, as Chromium would use it: its video
// decoders (DevVideo), in what form they give their pictures and how fast, with
// E:\VenetiumTest\*.h264 (an access unit delimiter before each picture); the kinds of
// sound its device takes; how a stream of samples goes. The answers are in
// E:\VenetiumTest\vsmedia.log. Ends by itself.
#include <e32base.h>
#include <e32math.h>
#include <e32svr.h>
#include <f32file.h>
#include <mdaaudiooutputstream.h>
#include <mda/common/audio.h>
#include <mmf/devvideo/devvideoplay.h>
#include <mmf/devvideo/devvideoconstants.h>
#include <mmf/server/sounddevice.h>
#include <string.h>
#include <w32std.h>
#include <graphics/surface.h>
#include <mmf/common/mmfvideo.h>
#include <coemain.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES2/gl2.h>

#include "../../engine/venetium_symbian/media/vs_film_copy.h"

static TInt gCopies;   // (0: none; 1: as the engine does)
static venetium::FilmCopy gCopy;
static RFs gFs;
static RFile gLog;
static void Say(TRefByValue<const TDesC8> aFormat, ...)
    {
    VA_LIST list;
    VA_START(list, aFormat);
    TBuf8<900> line;
    TRAPD(error, line.AppendFormatList(aFormat, list));
    if (error) line.Append(_L8("?"));
    line.Append('\n');
    gLog.Write(line);
    gLog.Flush();
    }
static TInt Ms() { return User::NTickCount(); }

// ---- the decoders --------------------------------------------------------------------------------------------

static void DescribeL(CMMFDevVideoPlay* aPlay, TUid aUid)
    {
    CVideoDecoderInfo* info = aPlay->VideoDecoderInfoLC(aUid);
    TBuf8<120> name, maker;
    name.Copy(info->Identifier().Left(120));
    maker.Copy(info->Manufacturer().Left(120));
    TSize most = info->MaxPictureSize();
    Say(_L8("decoder %08x \"%S\" of \"%S\": in hardware %d, straight to the screen %d, at most %dx%d, %u bit/s"), aUid.iUid, &name, &maker, info->Accelerated(), info->SupportsDirectDisplay(), most.iWidth, most.iHeight, info->MaxBitrate());
    const RPointerArray<CCompressedVideoFormat>& formats = info->SupportedFormats();
    for (TInt i = 0; i < formats.Count() && i < 40; i++) { TPtrC8 mime(formats[i]->MimeType()); Say(_L8("    %S"), &mime); }
    const RArray<TPictureRateAndSize>& rates = info->MaxPictureRates();
    for (TInt i = 0; i < rates.Count() && i < 12; i++) Say(_L8("    %dx%d: %d a second"), rates[i].iPictureSize.iWidth, rates[i].iPictureSize.iHeight, (TInt)rates[i].iPictureRate);
    CleanupStack::PopAndDestroy(info);
    }

static TInt gMost, gCount, gPre, gPost;   // (what is asked of its buffers; 0: as they are)

static void ChipSays(const char* aWhen);
static TInt gTimes[2000], gTimesCount, gNoWait;   // (when each of the film's pictures is to be seen, in ms)
static TInt gStamps;   // (which way it is told when a picture is to be seen)
static TInt gPace;   // (one picture in so many ms)
static TInt gAhead, gNoEnd;   // (how many it may have that did not come out yet)
static TInt gLevel = -1;   // (how much it leaves out)
static TSize gTo(640, 360);
static TInt gScale;   // (1: made smaller by the chip, told before the output; 2: after the header)
static TInt gWay, gUnits;   // (which way it is asked for; how much of the film)

class CFilm : public CTimer, public MMMFDevVideoPlayObserver
    {
public:
    CFilm() : CTimer(EPriorityStandard) { ConstructL(); CActiveScheduler::Add(this); }
    ~CFilm() { Cancel(); delete iPlay; delete iFile; }

    // aLayout: which of the output formats it has to take; -1: the first.
    void PlayL(TUid aDecoder, const TDesC& aName, const TDesC8& aMime, TInt aFormat)
        {
        RFile file;
        User::LeaveIfError(file.Open(gFs, aName, EFileRead));
        TInt size = 0;
        file.Size(size);
        delete iFile; iFile = NULL;
        iFile = HBufC8::NewL(size);
        TPtr8 p = iFile->Des();
        file.Read(p, size);
        file.Close();
        iAt = 0; iIn = iOut = 0; iError = KErrNone; iEnded = EFalse; iFirst = 0; iKind = 0;
        delete iPlay; iPlay = NULL;
        iPlay = CMMFDevVideoPlay::NewL(*this);
        iDevice = iPlay->SelectDecoderL(aDecoder);
        TInt unit = Next(0), key = unit;
        for (TInt i = 0; i + 4 < unit; i++) { TInt k = (*iFile)[i + 3] & 31; if (!(*iFile)[i] && !(*iFile)[i + 1] && (*iFile)[i + 2] == 1 && (k == 5 || k == 6 || k == 1)) { key = i; break; } }
        CCompressedVideoFormat* format = gWay == 8 ? CCompressedVideoFormat::NewL(aMime, iFile->Left(key)) : CCompressedVideoFormat::NewL(aMime);
        CleanupStack::PushL(format);
        iPlay->SetInputFormatL(iDevice, *format, EDuCodedPicture, EDuElementaryStream, ETrue);
        if (gWay == 1 || gWay == 2) Header(unit);
        CleanupStack::PopAndDestroy(format);
        RArray<TUncompressedVideoFormat> formats;
        iPlay->GetOutputFormatListL(iDevice, formats);
        // Planes of 4:2:0, or (1) one plane of 4:2:2, or what the first has.
        TInt chosen = -1;
        for (TInt i = 0; i < formats.Count() && chosen < 0; i++)
            {
            const TUncompressedVideoFormat& f = formats[i];
            if (f.iDataFormat == EYuvRawData && f.iYuvFormat.iPattern == (aFormat == 1 ? EYuv422Chroma1 : EYuv420Chroma1) && f.iYuvFormat.iCoefficients == EYuvBt601Range0) chosen = i;
            }
        Say(_L8("    takes output %d of %d: pattern %x layout %x, pixels %d:%d"), chosen, formats.Count(), formats[Max(0, chosen)].iYuvFormat.iPattern, formats[Max(0, chosen)].iYuvFormat.iDataLayout, formats[Max(0, chosen)].iYuvFormat.iAspectRatioNum, formats[Max(0, chosen)].iYuvFormat.iAspectRatioDenom);
        if (gWay == 1 || gWay == 5)
            for (TInt i = 0; i < formats.Count() && gWay == 1; i++)
                {
                const TUncompressedVideoFormat& f = formats[i];
                if (f.iDataFormat == EYuvRawData) Say(_L8("    output %d: yuv, colors %x, pattern %x, layout %x"), i, f.iYuvFormat.iCoefficients, f.iYuvFormat.iPattern, f.iYuvFormat.iDataLayout);
                else Say(_L8("    output %d: kind %x, %x"), i, f.iDataFormat, f.iRgbFormat);
                }
        if (gWay == 6) Header(unit);
        if (gScale == 1) Smaller();
        TRAPD(o, iPlay->SetOutputFormatL(iDevice, formats[Max(0, chosen)]));
        if (o) Say(_L8("    the output: %d"), o);
        if (gWay == 7) Header(unit);
        if (gScale == 2) Smaller();
        formats.Close();
        iPlay->SynchronizeDecoding(EFalse);
        TRAPD(d, iPlay->SetVideoDestScreenL(gWay == 4));
        CMMFDevVideoPlay::TBufferOptions options;
        iPlay->GetBufferOptions(options);
        if (gMost || gCount || gPre || gPost)
            {
            if (gMost) options.iMaxInputBufferSize = gMost;
            if (gCount) options.iMinNumInputBuffers = gCount;
            options.iPreDecodeBufferSize = gPre;
            options.iMaxPostDecodeBufferSize = gPost;
            TRAPD(b, iPlay->SetBufferOptionsL(options));
            Say(_L8("    asked for %d inputs of %d, before %d, after %d: %d"), gCount, gMost, gPre, gPost, b);
            iPlay->GetBufferOptions(options);
            }
        Say(_L8("    buffers: before %u, after %u, each at most %u, at least %u of them; not to the screen: %d"), options.iPreDecodeBufferSize, options.iMaxPostDecodeBufferSize, options.iMaxInputBufferSize, options.iMinNumInputBuffers, d);
        iBegan = Ms();
        ChipSays("    before");
        iPlay->Initialize();
        iLast = iSecond = iCopy = 0; iAverage = 0;
        After(1000000);
        CActiveScheduler::Start();
        Cancel();
        TInt took = Ms() - iBegan;
        Say(_L8("    -> %d; %d in, %d out, the first after %d ms, the last after %d ms: %d in 10 s; a copy takes %d us; all %d ms"), iError, iIn, iOut, iFirst, iLast, iLast ? iOut * 10000 / iLast : 0, iOut ? iCopy / iOut : 0, took);
        ChipSays("    after its pictures");
        if (iOrder.Length()) { Say(_L8("    out:%S"), &iOrder); iOrder.Zero(); }
        if (iReady)
            {
            CMMFDevVideoPlay::TPictureCounters c; Mem::FillZ(&c, sizeof c);
            iPlay->GetPictureCounters(c);
            Say(_L8("    counted: skipped %u, decoded %u, in all %u, to the screen %u"), c.iPicturesSkipped, c.iPicturesDecoded, c.iTotalPictures, c.iPicturesDisplayed);
            Say(_L8("    bytes before %u, pictures' %u, free %u"), iPlay->PreDecoderBufferBytes(), iPlay->PictureBufferBytes(), iPlay->NumFreeBuffers());
            }
        if (iReady) iPlay->Stop();
        delete iPlay; iPlay = NULL; iReady = EFalse;
        }
private:
    void Smaller()
        {
        TRAPD(t, iPlay->SetPostProcessTypesL(iDevice, EPpScale));
        TRAPD(z, iPlay->SetScaleOptionsL(iDevice, gTo, gLevel != -2));
        Say(_L8("    smaller: %d, %d"), t, z);
        }
    void Header(TInt aSize)
        {
        TVideoInputBuffer b;
        b.iData.Set((TUint8*)iFile->Ptr(), aSize, aSize);
        TVideoPictureHeader* h = NULL;
        TRAPD(g, h = iPlay->GetHeaderInformationL(EDuCodedPicture, EDuElementaryStream, &b));
        TInt c = 1;
        if (h)
            {
            TRAP(c, iPlay->ConfigureDecoderL(*h));
            Say(_L8("    %dx%d in memory, shown %d,%d"), h->iSizeInMemory.iWidth, h->iSizeInMemory.iHeight, h->iDisplayedRect.Width(), h->iDisplayedRect.Height());
            iPlay->ReturnHeader(h);
            }
        Say(_L8("    the header: %d, told it: %d"), g, c);
        }
    // (No end comes of itself: when nothing more came for a while.)
    void RunL()
        {
        if (iReady && iOut && Ms() - iBegan - iLast > 1500) { CActiveScheduler::Stop(); return; }
        if (++iSecond > 14) { iError = KErrTimedOut; CActiveScheduler::Stop(); return; }
        After(1000000);
        }
    void End(TInt aError) { if (!iEnded) { iEnded = ETrue; iError = aError; CActiveScheduler::Stop(); } }
    // From delimiter (00 00 01 09) to delimiter.
    TInt Next(TInt aFrom)
        {
        const TUint8* p = iFile->Ptr();
        TInt n = iFile->Length();
        for (TInt i = aFrom + 4; i + 4 < n; i++) if (!p[i] && !p[i + 1] && p[i + 2] == 1 && p[i + 3] == 9) return p[i - 1] ? i : i - 1;
        return n;
        }
    void FeedL()
        {
        while (iAt < iFile->Length() && (!gUnits || iIn < gUnits) && (!gAhead || iIn - iOut < gAhead) && iPlay->NumFreeBuffers() > 0)
            {
            TInt to = Next(iAt);
            TVideoInputBuffer* b = iPlay->GetBufferL(to - iAt);
            if (!b) break;
            b->iData = iFile->Mid(iAt, to - iAt);
            const TInt64 seen = gTimesCount ? TInt64(gTimes[iIn]) * 1000 : TInt64(iIn) * 40000, given = TInt64(iIn) * 40000;
            b->iPresentationTimestamp = gStamps == 2 ? given : gStamps == 5 ? TInt64(0) : seen;
            b->iDecodingTimestamp = given;
            b->iSequenceNumber = iIn;
            b->iOptions = gStamps == 0 || gStamps == 2 || gStamps == 5 ? TVideoInputBuffer::EPresentationTimestamp | TVideoInputBuffer::ESequenceNumber
                : gStamps == 1 ? TVideoInputBuffer::EPresentationTimestamp | TVideoInputBuffer::EDecodingTimestamp | TVideoInputBuffer::ESequenceNumber
                : gStamps == 3 ? (TUint)TVideoInputBuffer::ESequenceNumber : gStamps == 4 ? 0u : (TUint)TVideoInputBuffer::EPresentationTimestamp;
            b->iPreRoll = EFalse;
            iPlay->WriteCodedDataL(b);
            iIn++;
            iAt = to;
            if (gPace) User::After(gPace * 1000);
            if (gPace) break;
            }
        if (iAt >= iFile->Length() && !iTold && !gNoEnd) { iTold = ETrue; iPlay->InputEnd(); }
        }
    void TakeL()
        {
        for (;;)
            {
            TUint count = 0, bytes = 0; TTimeIntervalMicroSeconds first, last;
            iPlay->GetNewPictureInfo(count, first, last);
            if (!count) break;
            TVideoPicture* picture = iPlay->NextPictureL();
            if (!picture) break;
            iKind = picture->iData.iDataFormat;
            iLast = Ms() - iBegan;
            if (iOut < 70 && gTimesCount) { iOrder.AppendFormat(_L8(" %d/%x"), (TInt)(picture->iTimestamp.Int64() / 1000), picture->iOptions); if (iOrder.Length() > 220) { Say(_L8("    out:%S"), &iOrder); iOrder.Zero(); } }
            if (picture->iData.iDataFormat == EYuvRawData && picture->iData.iRawData)
                {
                static TUint8 to[1280 * 720 * 2];
                TUint32 from = User::FastCounter();
                const TInt w = picture->iData.iDataSize.iWidth, h = picture->iData.iDataSize.iHeight;
                const TUint8* p = picture->iData.iRawData->Ptr();
                const venetium::FilmCopy::Less less = venetium::FilmCopy::LessFor(w);
                const TInt tw = venetium::FilmCopy::Size(w, less), th = venetium::FilmCopy::Size(h, less), ts = (tw + 31) & ~31;
                TUint8* t = (TUint8*)(((TUint)to + 31) & ~31);
                if (gCopies == 11) for (TInt o = 0; o < w * h * 3 / 2; o += 1280) venetium::FilmCopy::Burst(t, p + o, 1280);
                else if (gCopies == 12) for (TInt o = 0; o < w * h * 3 / 2; o += 1280) Mem::Copy(t, p + o, 1280);
                else if (gCopies)
                    {
                    gCopy.Plane(p, w, w, h, t, ts, tw, th, less);
                    gCopy.Plane(p + w * h, w / 2, w / 2, h / 2, t + ts * th, ts / 2, tw / 2, th / 2, less);
                    gCopy.Plane(p + w * h * 5 / 4, w / 2, w / 2, h / 2, t + ts * th * 5 / 4, ts / 2, tw / 2, th / 2, less);
                    }
                iCopy += (TInt)((TInt64)(User::FastCounter() - from) * 1000000 / 32768);
                }
            if (!iOut++)
                {
                iFirst = Ms() - iBegan;
                TPictureData& d = picture->iData;
                Say(_L8("    a picture: kind %x, %dx%d, options %x, crop %d,%d %d,%d, time %d"), d.iDataFormat, d.iDataSize.iWidth, d.iDataSize.iHeight, picture->iOptions, picture->iCropRect.iTl.iX, picture->iCropRect.iTl.iY, picture->iCropRect.iBr.iX, picture->iCropRect.iBr.iY, (TInt)picture->iTimestamp.Int64());
                if ((d.iDataFormat == EYuvRawData || d.iDataFormat == ERgbRawData) && d.iRawData)
                    {
                    Say(_L8("    its bytes: %d at %x"), d.iRawData->Length(), d.iRawData->Ptr());
                    RFile file; TBuf<60> to; to.Format(_L("E:\\VenetiumTest\\picture%d.raw"), iNumber++);
                    if (file.Replace(gFs, to, EFileWrite) == KErrNone) { file.Write(*d.iRawData); file.Close(); }
                    }
                }
            (void)bytes;
            iPlay->ReturnPicture(picture);
            }
        }
    // MMMFDevVideoPlayObserver
    void MdvpoNewPictures()
        {
        TRAPD(r, TakeL(); FeedL());
        if (r) { Say(_L8("    taking: %d"), r); End(r); }
        }
    void MdvpoNewBuffers() { TRAPD(r, FeedL()); if (r) { Say(_L8("    feeding: %d"), r); End(r); } }
    void MdvpoReturnPicture(TVideoPicture*) {}
    void MdvpoSupplementalInformation(const TDesC8&, const TTimeIntervalMicroSeconds&, const TPictureId&) {}
    void MdvpoPictureLoss() { Say(_L8("    a picture is lost")); }
    void MdvpoPictureLoss(const TArray<TPictureId>& aPictures) { Say(_L8("    %d pictures are lost"), aPictures.Count()); }
    void MdvpoSliceLoss(TUint, TUint, const TPictureId&) {}
    void MdvpoReferencePictureSelection(const TDesC8&) {}
    void MdvpoTimedSnapshotComplete(TInt, TPictureData*, const TTimeIntervalMicroSeconds&, const TPictureId&) {}
    void MdvpoFatalError(TInt aError) { Say(_L8("    a fatal error: %d"), aError); End(aError); }
    void MdvpoInitComplete(TInt aError)
        {
        Say(_L8("    made ready in %d ms: %d; free buffers %d"), Ms() - iBegan, aError, aError ? 0 : iPlay->NumFreeBuffers());
        if (aError) { End(aError); return; }
        ChipSays("    ready");
        iReady = ETrue; iTold = EFalse;
        iBegan = Ms();
        iPlay->Start();
        TRAPD(r, FeedL());
        if (r) { Say(_L8("    feeding: %d"), r); End(r); }
        }
    void MdvpoStreamEnd() { TRAP_IGNORE(TakeL()); End(KErrNone); }

    TBuf8<260> iOrder;
    CMMFDevVideoPlay* iPlay;
    THwDeviceId iDevice;
    HBufC8* iFile;
    TInt iLast, iSecond, iCopy, iAverage, iNumber;
    TInt iAt, iIn, iOut, iError, iBegan, iFirst;
    TUint iKind;
    TBool iEnded, iReady, iTold;
    };

static void FilmsL()
    {
    CFilm* film = new (ELeave) CFilm;
    CleanupStack::PushL(film);
    CMMFDevVideoPlay* play = CMMFDevVideoPlay::NewL(*film);
    CleanupStack::PushL(play);
    RArray<TUid> all, fit;
    play->GetDecoderListL(all);
    Say(_L8("%d video decoders"), all.Count());
    for (TInt i = 0; i < all.Count(); i++) TRAP_IGNORE(DescribeL(play, all[i]));
    TBuf8<60> mime(_L8("video/H264; profile-level-id=42801E"));
    TRAPD(r, play->FindDecodersL(mime, 0, fit, EFalse));
    Say(_L8("for %S: %d, %d of them"), &mime, r, fit.Count());
    RArray<TUid> hardware;
    for (TInt i = 0; i < fit.Count(); i++) hardware.Append(fit[i]);
    CleanupStack::PopAndDestroy(play);
    static const TText* const names[] = {(const TText*)L"E:\\VenetiumTest\\base360.h264", (const TText*)L"E:\\VenetiumTest\\main360.h264", (const TText*)L"E:\\VenetiumTest\\high720.h264"};
    static const char* const mimes[] = {"video/H264; profile-level-id=42801E", "video/H264; profile-level-id=4D401E", "video/H264; profile-level-id=64001F"};
    for (TInt d = 0; d < hardware.Count(); d++)
        for (TInt n = 0; n < 3; n++)
            for (TInt f = 0; f < (n ? 1 : 2); f++)
                {
                TPtrC name(names[n]); TPtrC8 kind((const TUint8*)mimes[n]); TBuf8<60> narrow; narrow.Copy(name);
                Say(_L8("--- %08x with %S, output %d"), hardware[d].iUid, &narrow, f);
                TRAPD(e, film->PlayL(hardware[d], name, kind, f));
                if (e) Say(_L8("    -> leaves with %d"), e);
                }
    CleanupStack::PopAndDestroy(film);
    }

// ---- sound -----------------------------------------------------------------------------------------------------------

class CTone : public CBase, public MMdaAudioOutputStreamCallback
    {
public:
    void GoL(TInt aRate, TInt aCaps, TInt aChannels, TInt aFrames)
        {
        iRate = aRate; iCaps = aCaps; iChannels = aChannels; iFrames = aFrames; iWritten = iCopied = 0; iPhase = 0;
        iBegan = Ms();
        iStream = CMdaAudioOutputStream::NewL(*this, EMdaPriorityNormal, EMdaPriorityPreferenceTimeAndQuality);
        iStream->Open(&iSettings);
        CActiveScheduler::Start();
        delete iStream; iStream = NULL;
        }
private:
    void WriteL(TInt i)
        {
        for (TInt n = 0; n < iFrames; n++, iPhase++)
            {
            TReal s = 0;
            Math::Sin(s, iPhase * 2 * 3.14159265 * 440 / iRate);
            for (TInt c = 0; c < iChannels; c++) iData[i][n * iChannels + c] = (TInt16)(s * 2500);
            }
        iPart[i].Set((TUint8*)iData[i], iFrames * iChannels * 2);
        iStream->WriteL(iPart[i]);
        iWritten++;
        }
    void MaoscOpenComplete(TInt aError)
        {
        Say(_L8("sound %d Hz, %d channels: open after %d ms: %d; volume %d of %d"), iRate, iChannels, Ms() - iBegan, aError, iStream->Volume(), iStream->MaxVolume());
        if (aError) { CActiveScheduler::Stop(); return; }
        TRAPD(r, iStream->SetAudioPropertiesL(iCaps, iChannels == 2 ? TMdaAudioDataSettings::EChannelsStereo : TMdaAudioDataSettings::EChannelsMono));
        iStream->SetVolume(iStream->MaxVolume() / 3);
        iBegan = Ms();
        TRAPD(w, for (TInt i = 0; i < 4; i++) WriteL(i));
        if (r || w) { Say(_L8("    properties %d, writing %d"), r, w); CActiveScheduler::Stop(); }
        }
    void MaoscBufferCopied(TInt aError, const TDesC8&)
        {
        TInt i = iCopied++ % 4;
        if (iCopied <= 12 || aError) Say(_L8("    part %d taken after %d ms: %d; %d ms are played"), iCopied, Ms() - iBegan, aError, (TInt)(iStream->Position().Int64() / 1000));
        if (aError) { CActiveScheduler::Stop(); return; }
        if (iWritten * iFrames < iRate) { TRAP_IGNORE(WriteL(i)); }
        else if (iCopied == iWritten) { User::After(150000); iStream->Stop(); }
        }
    void MaoscPlayComplete(TInt aError) { Say(_L8("    over: %d after %d ms"), aError, Ms() - iBegan); CActiveScheduler::Stop(); }
    CMdaAudioOutputStream* iStream;
    TMdaAudioDataSettings iSettings;
    TInt iRate, iCaps, iChannels, iFrames, iWritten, iCopied, iPhase, iBegan;
    TInt16 iData[4][4096 * 2];
    TPtrC8 iPart[4];

    };

class CKinds : public CBase, public MDevSoundObserver
    {
public:
    void GoL()
        {
        CMMFDevSound* device = CMMFDevSound::NewL();
        CleanupStack::PushL(device);
        TRAPD(r, device->InitializeL(*this, EMMFStatePlaying));
        CActiveScheduler::Start();
        RArray<TFourCC> kinds;
        TMMFPrioritySettings p; p.iPref = EMdaPriorityPreferenceTimeAndQuality; p.iPriority = EMdaPriorityNormal; p.iState = EMMFStatePlaying;
        TRAPD(k, device->GetSupportedInputDataTypesL(kinds, p));
        Say(_L8("the sound device: %d, %d; %d kinds"), r, k, kinds.Count());
        for (TInt i = 0; i < kinds.Count(); i++) { TUint32 c = kinds[i].FourCC(); Say(_L8("    '%c%c%c%c'"), c & 255, (c >> 8) & 255, (c >> 16) & 255, c >> 24); }
        CleanupStack::PopAndDestroy(device);
        }
private:
    void InitializeComplete(TInt) { CActiveScheduler::Stop(); }
    void ToneFinished(TInt) {}
    void BufferToBeFilled(CMMFBuffer*) {}
    void PlayError(TInt) {}
    void BufferToBeEmptied(CMMFBuffer*) {}
    void RecordError(TInt) {}
    void ConvertError(TInt) {}
    void DeviceMessage(TUid, const TDesC8&) {}
    };

// ---- the decoder beside OpenGL: what of it is in its way ------------------------------------------------------------------

static void ChipSays(const char* aWhen)
    {
    typedef EGLBoolean (*TQuery)(EGLDisplay, EGLint, EGLint*, EGLint, EGLint*);
    TQuery query = (TQuery)eglGetProcAddress("eglQueryProfilingDataNOK");
    EGLint data[256], count = 0, total = 0, used = 0;
    if (query && query(eglGetDisplay(EGL_DEFAULT_DISPLAY), EGL_PROF_QUERY_GLOBAL_BIT_NOK | EGL_PROF_QUERY_MEMORY_USAGE_BIT_NOK, data, 256, &count))
        for (TInt i = 0; i + 1 < count;)
            {
            if (data[i] == EGL_PROF_TOTAL_MEMORY_NOK) { total = data[i + 1]; i += 2; }
            else if (data[i] == EGL_PROF_USED_MEMORY_NOK) { used = data[i + 1]; i += 2; }
            else if (data[i] == EGL_PROF_PROCESS_ID_NOK) i += 3;
            else i += 2;
            }
    TPtrC8 when((const TUint8*)aWhen);
    Say(_L8("%S: the chip has %d KB of %d taken"), &when, used >> 10, total >> 10);
    }
static void TryBesideL(CFilm* aFilm, const char* aWhen)
    {
    ChipSays(aWhen);
    TRAPD(e, aFilm->PlayL(TUid::Uid(0x10204c21), _L("E:\\VenetiumTest\\base360.h264"), _L8("video/H264; profile-level-id=42801E"), 0));
    if (e) Say(_L8("    -> leaves with %d"), e);
    }
static void WaysL()
    {
    CFilm* film = new (ELeave) CFilm;
    CleanupStack::PushL(film);
    eglInitialize(eglGetDisplay(EGL_DEFAULT_DISPLAY), NULL, NULL);
    static const struct { TInt iLevel, iCount, iMost, iAhead, iWidth, iHeight; const char* iName; } KWays[] = {
        {-1, 0, 0, 10, 640, 360, "640x360"}, {-1, 0, 0, 10, 544, 306, "544x306"}, {-1, 0, 0, 10, 480, 270, "480x270"}};
    gUnits = 170; gWay = 7; gNoEnd = 1; gScale = 2; gCopies = 0; gStamps = 0;
    for (TUint t = 0; t < sizeof KWays / sizeof *KWays; t++)
        {
        TPtrC8 name((const TUint8*)KWays[t].iName);
        gLevel = KWays[t].iLevel; gCount = KWays[t].iCount; gMost = KWays[t].iMost; gAhead = KWays[t].iAhead; gTo.SetSize(KWays[t].iWidth, KWays[t].iHeight);
        gTimesCount = 0; gPace = 0;
        Say(_L8("--- %S"), &name);
        TRAPD(e, film->PlayL(TUid::Uid(0x10204c21), _L("E:\\VenetiumTest\\q720.h264"), _L8("video/H264; profile-level-id=64401F"), 0));
        if (e) Say(_L8("    -> leaves with %d"), e);
        }
    ChipSays("at last");
    CleanupStack::PopAndDestroy(film);
    }

// ---- (A film straight to the screen: the E7's decoder does not do that, SetVideoDestScreenL gives -5, and it has no
// surfaces to give: its CustomInterface() knows 0x10283231 and 0x1028264b alone. NumComplexityLevels() ends the program.)

// ---- a picture given by another thread: must it wait for the chip? -----------------------------------------------------
struct TFill
    {
    EGLDisplay iDisplay; EGLConfig iConfig; EGLContext iDraws, iFills; EGLSurface iDrawn, iHidden;
    RSemaphore iGo, iDone; GLuint iTextures[2]; TInt iWay, iAt; TUint8 iValue; TBool iOver; TInt iUs, iError;
    };
static TInt Filler(TAny* a)
    {
    TFill& f = *(TFill*)a;
    if (!eglMakeCurrent(f.iDisplay, f.iHidden, f.iHidden, f.iFills)) f.iError = eglGetError();
    glGenTextures(2, f.iTextures);
    TUint8* p = new TUint8[640 * 360];
    for (TInt i = 0; i < 2; i++)
        {
        glBindTexture(GL_TEXTURE_2D, f.iTextures[i]);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_LUMINANCE, 640, 360, 0, GL_LUMINANCE, GL_UNSIGNED_BYTE, NULL);
        }
    glFinish();
    f.iDone.Signal();
    for (;;)
        {
        f.iGo.Wait();
        if (f.iOver) break;
        Mem::Fill(p, 640 * 360, f.iValue);
        const TUint32 from = User::FastCounter();
        glBindTexture(GL_TEXTURE_2D, f.iTextures[f.iAt]);
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 640, 360, GL_LUMINANCE, GL_UNSIGNED_BYTE, p);
        if (f.iWay == 0) glFinish(); else if (f.iWay == 1) glFlush();
        f.iUs += (TInt)((TInt64)(User::FastCounter() - from) * 1000000 / 32768);
        // (Its memory is another picture's at once.)
        Mem::Fill(p, 640 * 360, 7);
        f.iDone.Signal();
        }
    eglMakeCurrent(f.iDisplay, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    delete[] p; eglReleaseThread();
    return 0;
    }
static void FillL()
    {
    TFill f; Mem::FillZ(&f, sizeof f);
    f.iDisplay = eglGetDisplay(EGL_DEFAULT_DISPLAY); eglInitialize(f.iDisplay, NULL, NULL);
    static const EGLint wanted[] = {EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT, EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_NONE};
    EGLint n = 0; eglChooseConfig(f.iDisplay, wanted, &f.iConfig, 1, &n);
    static const EGLint two[] = {EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE}, large[] = {EGL_WIDTH, 360, EGL_HEIGHT, 640, EGL_NONE}, little[] = {EGL_WIDTH, 1, EGL_HEIGHT, 1, EGL_NONE};
    f.iDraws = eglCreateContext(f.iDisplay, f.iConfig, EGL_NO_CONTEXT, two); f.iFills = eglCreateContext(f.iDisplay, f.iConfig, f.iDraws, two);
    f.iDrawn = eglCreatePbufferSurface(f.iDisplay, f.iConfig, large); f.iHidden = eglCreatePbufferSurface(f.iDisplay, f.iConfig, little);
    eglMakeCurrent(f.iDisplay, f.iDrawn, f.iDrawn, f.iDraws);
    const char* texts[] = {"attribute vec4 p; varying mediump vec2 v; void main() { gl_Position = vec4(p.xy, 0.0, 1.0); v = p.xy * 0.5 + 0.5; }",
        "precision mediump float; uniform sampler2D s; varying mediump vec2 v; void main() { gl_FragColor = vec4(texture2D(s, v).rgb, 1.0); }"};
    GLuint program = glCreateProgram();
    for (TInt i = 0; i < 2; i++) { GLuint s = glCreateShader(i ? GL_FRAGMENT_SHADER : GL_VERTEX_SHADER); glShaderSource(s, 1, &texts[i], NULL); glCompileShader(s); glAttachShader(program, s); }
    glBindAttribLocation(program, 0, "p"); glLinkProgram(program); glUseProgram(program); glEnableVertexAttribArray(0);
    static const GLfloat corners[] = {-1, -1, 1, -1, -1, 1, 1, 1}; glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, corners);
    f.iGo.CreateLocal(0); f.iDone.CreateLocal(0);
    RThread thread; User::LeaveIfError(thread.Create(_L("filler"), Filler, 0x4000, &User::Allocator(), &f)); thread.Resume();
    f.iDone.Wait();
    Say(_L8("filler: %x"), f.iError);
    for (TInt way = 0; way < 3; way++)
        for (TInt heavy = 0; heavy < 2; heavy++)
            {
            f.iWay = way; f.iUs = 0; TInt wrong = 0, first = 0; const TInt began = Ms();
            for (TInt i = 0; i < 60; i++)
                {
                // The chip has much to do with the one before; and then with this one.
                glBindTexture(GL_TEXTURE_2D, f.iTextures[(i + 1) & 1]);
                for (TInt k = 0; k < (heavy ? 40 : 1); k++) glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
                glFlush();
                f.iAt = i & 1; f.iValue = 20 + i * 37 % 200; f.iGo.Signal(); f.iDone.Wait();
                glBindTexture(GL_TEXTURE_2D, f.iTextures[i & 1]);
                glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
                TUint8 got[4], got2[4];
                glReadPixels(3, 3, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, got); glReadPixels(350, 630, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, got2);
                if (Abs(got[0] - f.iValue) > 2 || Abs(got2[0] - f.iValue) > 2) { if (!wrong++) first = got[0] << 16 | got2[0] << 8 | f.iValue; }
                }
            Say(_L8("way %d (finish, flush, neither), the chip busy %d: %d us to give one, %d of 60 wrong (%x); all %d ms"), way, heavy, f.iUs / 60, wrong, first, Ms() - began);
            }
    f.iOver = ETrue; f.iGo.Signal(); TRequestStatus s; thread.Logon(s); User::WaitForRequest(s); thread.Close();
    eglMakeCurrent(f.iDisplay, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    eglTerminate(f.iDisplay);
    }

static void AllL()
    {
    RFile only;
    if (only.Open(gFs, _L("E:\\VenetiumTest\\beside"), EFileRead) == KErrNone) { only.Close(); TRAPD(b, FillL(); WaysL()); Say(_L8("ways: %d"), b); return; }
    CTone* tone = new (ELeave) CTone;
    CleanupStack::PushL(tone);
    if (User::CommandLineLength()) { }
    TRAPD(a, tone->GoL(44100, TMdaAudioDataSettings::ESampleRate44100Hz, 2, 1024)); if (a) Say(_L8("44100: %d"), a);
    TRAPD(b, tone->GoL(48000, TMdaAudioDataSettings::ESampleRate48000Hz, 2, 4096)); if (b) Say(_L8("48000: %d"), b);
    CleanupStack::PopAndDestroy(tone);
    CKinds* kinds = new (ELeave) CKinds;
    CleanupStack::PushL(kinds);
    TRAPD(k, kinds->GoL()); if (k) Say(_L8("the device: %d"), k);
    CleanupStack::PopAndDestroy(kinds);
    TRAPD(f, FilmsL()); if (f) Say(_L8("films: %d"), f);
    }

GLDEF_C TInt E32Main()
    {
    CTrapCleanup* cleanup = CTrapCleanup::New();
    CActiveScheduler* scheduler = new CActiveScheduler;
    CActiveScheduler::Install(scheduler);
    gFs.Connect();
    gFs.MkDirAll(_L("E:\\VenetiumTest\\"));
    if (gLog.Replace(gFs, _L("E:\\VenetiumTest\\vsmedia.log"), EFileWrite | EFileShareAny) == KErrNone)
        {
        TRAPD(r, AllL());
        Say(_L8("done: %d"), r);
        gLog.Close();
        }
    gFs.Close();
    delete scheduler;
    delete cleanup;
    return KErrNone;
    }
