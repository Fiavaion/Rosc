// Copyright 2026 Fiavaion
// SPDX-License-Identifier: Apache-2.0

#include "RoscMp4Writer.h"

#include "Apple/ScopeAutoreleasePool.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProcess.h"
#include "Misc/Paths.h"

// The Mac's own headers define an FVector; the engine's header takes them in under another name.
#include "Mac/MacSystemIncludes.h"
#import <AVFoundation/AVFoundation.h>

namespace
{
	/** AAC at this rate is what the engine's MP4 writer on Windows gives its sound. */
	constexpr int32 SoundBitsPerSecond = 192000;
	/** Sound is handed to the file in pieces of this many moments. */
	constexpr int32 SoundFramesPerPiece = 4096;
	/** How long to wait when the file is not ready for more. */
	constexpr float WaitSeconds = 0.001f;

	FString DescribeError(NSError* Error, const TCHAR* Otherwise)
	{
		return Error != nil ? FString([Error localizedDescription]) : FString(Otherwise);
	}

	NSURL* MakeFileUrl(const FString& File)
	{
		return [NSURL fileURLWithPath:File.GetNSString()];
	}

	/** Waits for AVFoundation to finish a file it is writing. */
	bool FinishWriting(AVAssetWriter* Writer)
	{
		dispatch_semaphore_t Done = dispatch_semaphore_create(0);
		[Writer finishWritingWithCompletionHandler:^{ dispatch_semaphore_signal(Done); }];
		dispatch_semaphore_wait(Done, DISPATCH_TIME_FOREVER);
		dispatch_release(Done);
		return Writer.status == AVAssetWriterStatusCompleted;
	}

	/** The picture track of a movie file, retained, or nil. Loading it is asked for and waited on. */
	AVAssetTrack* LoadPictureTrack(AVAsset* Asset)
	{
		__block AVAssetTrack* Track = nil;
		dispatch_semaphore_t Done = dispatch_semaphore_create(0);
		[Asset loadTracksWithMediaType:AVMediaTypeVideo completionHandler:^(NSArray<AVAssetTrack*>* Tracks, NSError* Error)
		{
			Track = [[Tracks firstObject] retain];
			dispatch_semaphore_signal(Done);
		}];
		dispatch_semaphore_wait(Done, DISPATCH_TIME_FOREVER);
		dispatch_release(Done);
		return Track;
	}

	/** A piece of 16-bit sound as AVFoundation takes it, starting at a moment counted in samples. */
	CMSampleBufferRef MakeSoundPiece(CMAudioFormatDescriptionRef Format, const int16* Samples, int32 FrameCount, int32 ChannelCount, int64 StartFrame, int32 SampleRate)
	{
		const size_t ByteCount = static_cast<size_t>(FrameCount) * ChannelCount * sizeof(int16);
		CMBlockBufferRef Block = nullptr;
		if (CMBlockBufferCreateWithMemoryBlock(kCFAllocatorDefault, nullptr, ByteCount, kCFAllocatorDefault, nullptr, 0, ByteCount, kCMBlockBufferAssureMemoryNowFlag, &Block) != kCMBlockBufferNoErr)
		{
			return nullptr;
		}
		CMSampleBufferRef Piece = nullptr;
		if (CMBlockBufferReplaceDataBytes(Samples, Block, 0, ByteCount) == kCMBlockBufferNoErr)
		{
			CMAudioSampleBufferCreateReadyWithPacketDescriptions(kCFAllocatorDefault, Block, Format, FrameCount, CMTimeMake(StartFrame, SampleRate), nullptr, &Piece);
		}
		CFRelease(Block);
		return Piece;
	}
}

struct FRoscMp4Writer::FState
{
	AVAssetWriter* Writer = nil;
	AVAssetWriterInput* Input = nil;
	AVAssetWriterInputPixelBufferAdaptor* Adaptor = nil;

	~FState()
	{
		[Adaptor release];
		[Input release];
		[Writer release];
	}
};

FRoscMp4Writer::FRoscMp4Writer(const FOptions& InOptions)
	: Options(InOptions)
{
}

FRoscMp4Writer::~FRoscMp4Writer()
{
	SCOPED_AUTORELEASE_POOL;
	if (State.IsValid())
	{
		// Given up part of the way: what was written is no movie.
		[State->Writer cancelWriting];
		State.Reset();
	}
}

bool FRoscMp4Writer::IsOpen() const
{
	return State.IsValid();
}

bool FRoscMp4Writer::Open(FString& OutError)
{
	SCOPED_AUTORELEASE_POOL;
	check(!State.IsValid());

	// AVFoundation does not write over a file.
	IFileManager::Get().Delete(*Options.File, false, true, true);

	NSError* Error = nil;
	TUniquePtr<FState> NewState = MakeUnique<FState>();
	NewState->Writer = [[AVAssetWriter alloc] initWithURL:MakeFileUrl(Options.File) fileType:AVFileTypeMPEG4 error:&Error];
	if (NewState->Writer == nil)
	{
		OutError = DescribeError(Error, TEXT("The file could not be started."));
		return false;
	}
	// The index goes at the front of the file, so it starts playing before it has all arrived.
	NewState->Writer.shouldOptimizeForNetworkUse = YES;

	NSDictionary* Settings = @{
		AVVideoCodecKey: AVVideoCodecTypeH264,
		AVVideoWidthKey: @(Options.Size.X),
		AVVideoHeightKey: @(Options.Size.Y),
		AVVideoCompressionPropertiesKey: @{
			AVVideoAverageBitRateKey: @(Options.VideoBitsPerSecond),
			AVVideoProfileLevelKey: AVVideoProfileLevelH264HighAutoLevel,
			AVVideoExpectedSourceFrameRateKey: @(FMath::RoundToInt(Options.FrameRate.AsDecimal()))
		},
		AVVideoColorPropertiesKey: @{
			AVVideoColorPrimariesKey: AVVideoColorPrimaries_ITU_R_709_2,
			AVVideoTransferFunctionKey: AVVideoTransferFunction_ITU_R_709_2,
			AVVideoYCbCrMatrixKey: AVVideoYCbCrMatrix_ITU_R_709_2
		}
	};
	if (![NewState->Writer canApplyOutputSettings:Settings forMediaType:AVMediaTypeVideo])
	{
		OutError = FString::Printf(TEXT("macOS cannot write H.264 at %d x %d."), Options.Size.X, Options.Size.Y);
		return false;
	}

	NewState->Input = [[AVAssetWriterInput alloc] initWithMediaType:AVMediaTypeVideo outputSettings:Settings];
	NewState->Input.expectsMediaDataInRealTime = NO;
	// Times are counted in the frame rate's own units, so no frame's time is rounded.
	NewState->Input.mediaTimeScale = Options.FrameRate.Numerator;
	NewState->Adaptor = [[AVAssetWriterInputPixelBufferAdaptor alloc] initWithAssetWriterInput:NewState->Input sourcePixelBufferAttributes:@{
		(NSString*)kCVPixelBufferPixelFormatTypeKey: @(kCVPixelFormatType_32BGRA),
		(NSString*)kCVPixelBufferWidthKey: @(Options.Size.X),
		(NSString*)kCVPixelBufferHeightKey: @(Options.Size.Y)
	}];
	[NewState->Writer addInput:NewState->Input];

	if (![NewState->Writer startWriting])
	{
		OutError = DescribeError(NewState->Writer.error, TEXT("The file could not be started."));
		return false;
	}
	[NewState->Writer startSessionAtSourceTime:kCMTimeZero];

	State = MoveTemp(NewState);
	FrameCount = 0;
	return true;
}

bool FRoscMp4Writer::WriteFrame(TConstArrayView<FColor> Pixels, FString& OutError)
{
	SCOPED_AUTORELEASE_POOL;
	check(State.IsValid() && Pixels.Num() == Options.Size.X * Options.Size.Y);

	while (!State->Input.readyForMoreMediaData && State->Writer.status == AVAssetWriterStatusWriting)
	{
		FPlatformProcess::Sleep(WaitSeconds);
	}

	CVPixelBufferRef Buffer = nullptr;
	if (State->Writer.status != AVAssetWriterStatusWriting
		|| CVPixelBufferPoolCreatePixelBuffer(kCFAllocatorDefault, State->Adaptor.pixelBufferPool, &Buffer) != kCVReturnSuccess)
	{
		OutError = DescribeError(State->Writer.error, TEXT("There was no room for the picture."));
		return false;
	}

	// FColor is laid out blue, green, red, alpha, which is the buffer's own order. Its rows may be longer than the picture's.
	CVPixelBufferLockBaseAddress(Buffer, 0);
	uint8* Rows = static_cast<uint8*>(CVPixelBufferGetBaseAddress(Buffer));
	const size_t RowBytes = CVPixelBufferGetBytesPerRow(Buffer);
	for (int32 Row = 0; Row < Options.Size.Y; ++Row)
	{
		FMemory::Memcpy(Rows + Row * RowBytes, &Pixels[Row * Options.Size.X], Options.Size.X * sizeof(FColor));
	}
	CVPixelBufferUnlockBaseAddress(Buffer, 0);

	const bool bAppended = [State->Adaptor appendPixelBuffer:Buffer withPresentationTime:CMTimeMake(FrameCount * Options.FrameRate.Denominator, Options.FrameRate.Numerator)];
	CVPixelBufferRelease(Buffer);
	if (!bAppended)
	{
		OutError = DescribeError(State->Writer.error, TEXT("The picture could not be written."));
		return false;
	}
	++FrameCount;
	return true;
}

void FRoscMp4Writer::AddSound(TConstArrayView<int16> Samples)
{
	Sound.Append(Samples.GetData(), Samples.Num());
}

bool FRoscMp4Writer::Close(int32 SoundSampleRate, int32 SoundChannelCount, FString& OutError)
{
	SCOPED_AUTORELEASE_POOL;
	check(State.IsValid());

	// A file whose writing has already failed takes no more calls: AVFoundation raises an exception for them.
	bool bWritten = false;
	if (State->Writer.status == AVAssetWriterStatusWriting)
	{
		[State->Input markAsFinished];
		[State->Writer endSessionAtSourceTime:CMTimeMake(FrameCount * Options.FrameRate.Denominator, Options.FrameRate.Numerator)];
		bWritten = FinishWriting(State->Writer);
	}
	if (!bWritten)
	{
		OutError = DescribeError(State->Writer.error, TEXT("The file could not be finished."));
	}
	State.Reset();

	if (!bWritten || Sound.IsEmpty())
	{
		return bWritten;
	}
	if (SoundSampleRate <= 0 || SoundChannelCount < 1 || SoundChannelCount > 2)
	{
		OutError = FString::Printf(TEXT("The movie is written without its sound: sound of %d channels at %d Hz is not one or two channels."), SoundChannelCount, SoundSampleRate);
		return false;
	}
	return JoinSound(SoundSampleRate, SoundChannelCount, OutError);
}

bool FRoscMp4Writer::JoinSound(int32 SampleRate, int32 ChannelCount, FString& OutError)
{
	// The pictures are copied as they are, coded once, into a second file beside the sound, which
	// is coded here. AVFoundation holds back one track of a file until the other has caught up, so
	// the two cannot be written one after the other into the same file.
	const FString JoinedFile = FPaths::ChangeExtension(Options.File, TEXT("joined.mp4"));
	IFileManager::Get().Delete(*JoinedFile, false, true, true);

	NSError* Error = nil;
	AVURLAsset* Pictures = [AVURLAsset URLAssetWithURL:MakeFileUrl(Options.File) options:nil];
	AVAssetTrack* PictureTrack = [LoadPictureTrack(Pictures) autorelease];
	AVAssetReader* Reader = PictureTrack != nil ? [[[AVAssetReader alloc] initWithAsset:Pictures error:&Error] autorelease] : nil;
	AVAssetWriter* Writer = [[[AVAssetWriter alloc] initWithURL:MakeFileUrl(JoinedFile) fileType:AVFileTypeMPEG4 error:&Error] autorelease];
	if (Reader == nil || Writer == nil)
	{
		OutError = DescribeError(Error, TEXT("The pictures could not be read back to join the sound to them."));
		return false;
	}
	Writer.shouldOptimizeForNetworkUse = YES;

	AVAssetReaderTrackOutput* PicturesOut = [[[AVAssetReaderTrackOutput alloc] initWithTrack:PictureTrack outputSettings:nil] autorelease];
	[Reader addOutput:PicturesOut];
	AVAssetWriterInput* PicturesIn = [[[AVAssetWriterInput alloc] initWithMediaType:AVMediaTypeVideo outputSettings:nil
		sourceFormatHint:(CMFormatDescriptionRef)[PictureTrack.formatDescriptions firstObject]] autorelease];
	PicturesIn.expectsMediaDataInRealTime = NO;
	PicturesIn.mediaTimeScale = Options.FrameRate.Numerator;
	[Writer addInput:PicturesIn];

	AVAssetWriterInput* SoundIn = [[[AVAssetWriterInput alloc] initWithMediaType:AVMediaTypeAudio outputSettings:@{
		AVFormatIDKey: @(kAudioFormatMPEG4AAC),
		AVSampleRateKey: @(SampleRate),
		AVNumberOfChannelsKey: @(ChannelCount),
		AVEncoderBitRateKey: @(SoundBitsPerSecond)
	}] autorelease];
	SoundIn.expectsMediaDataInRealTime = NO;
	[Writer addInput:SoundIn];

	AudioStreamBasicDescription SoundLayout = {};
	SoundLayout.mSampleRate = SampleRate;
	SoundLayout.mFormatID = kAudioFormatLinearPCM;
	SoundLayout.mFormatFlags = kLinearPCMFormatFlagIsSignedInteger | kLinearPCMFormatFlagIsPacked;
	SoundLayout.mBitsPerChannel = 8 * sizeof(int16);
	SoundLayout.mChannelsPerFrame = ChannelCount;
	SoundLayout.mBytesPerFrame = ChannelCount * sizeof(int16);
	SoundLayout.mFramesPerPacket = 1;
	SoundLayout.mBytesPerPacket = SoundLayout.mBytesPerFrame;
	CMAudioFormatDescriptionRef SoundFormat = nullptr;
	if (CMAudioFormatDescriptionCreate(kCFAllocatorDefault, &SoundLayout, 0, nullptr, 0, nullptr, nullptr, &SoundFormat) != noErr
		|| ![Reader startReading] || ![Writer startWriting])
	{
		if (SoundFormat != nullptr)
		{
			CFRelease(SoundFormat);
		}
		OutError = DescribeError(Writer.error != nil ? Writer.error : Reader.error, TEXT("The sound could not be joined to the pictures."));
		return false;
	}
	[Writer startSessionAtSourceTime:kCMTimeZero];

	// Each track is given its next piece when the file asks for it, so the two end up side by side in the file.
	const int64 SoundFrameCount = Sound.Num() / ChannelCount;
	int64 SoundFrame = 0;
	bool bPicturesDone = false;
	bool bSoundDone = false;
	bool bAppended = true;
	while (bAppended && !(bPicturesDone && bSoundDone) && Writer.status == AVAssetWriterStatusWriting)
	{
		bool bMoved = false;
		if (!bPicturesDone && PicturesIn.readyForMoreMediaData)
		{
			if (CMSampleBufferRef Picture = [PicturesOut copyNextSampleBuffer])
			{
				bAppended = [PicturesIn appendSampleBuffer:Picture];
				CFRelease(Picture);
			}
			else
			{
				[PicturesIn markAsFinished];
				bPicturesDone = true;
			}
			bMoved = true;
		}
		if (bAppended && !bSoundDone && SoundIn.readyForMoreMediaData)
		{
			const int32 PieceFrames = static_cast<int32>(FMath::Min<int64>(SoundFramesPerPiece, SoundFrameCount - SoundFrame));
			if (PieceFrames > 0)
			{
				CMSampleBufferRef Piece = MakeSoundPiece(SoundFormat, &Sound[SoundFrame * ChannelCount], PieceFrames, ChannelCount, SoundFrame, SampleRate);
				bAppended = Piece != nullptr && [SoundIn appendSampleBuffer:Piece];
				if (Piece != nullptr)
				{
					CFRelease(Piece);
				}
				SoundFrame += PieceFrames;
			}
			else
			{
				[SoundIn markAsFinished];
				bSoundDone = true;
			}
			bMoved = true;
		}
		if (!bMoved)
		{
			FPlatformProcess::Sleep(WaitSeconds);
		}
	}
	CFRelease(SoundFormat);

	// The movie is as long as its pictures; sound that runs past them is left off. A file whose writing has
	// failed is not ended or finished: it is given up below.
	bool bJoined = bAppended && bPicturesDone && bSoundDone && Reader.status != AVAssetReaderStatusFailed && Writer.status == AVAssetWriterStatusWriting;
	if (bJoined)
	{
		[Writer endSessionAtSourceTime:CMTimeMake(FrameCount * Options.FrameRate.Denominator, Options.FrameRate.Numerator)];
		bJoined = FinishWriting(Writer);
	}
	if (!bJoined)
	{
		[Writer cancelWriting];
		OutError = DescribeError(Writer.error != nil ? Writer.error : Reader.error, TEXT("The sound could not be joined to the pictures."));
		return false;
	}

	if (!IFileManager::Get().Move(*Options.File, *JoinedFile, true, true))
	{
		OutError = TEXT("The movie with its sound could not be put in place of the one without.");
		return false;
	}
	return true;
}
