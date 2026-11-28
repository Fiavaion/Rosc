// Copyright 2026 Fiavaion
// SPDX-License-Identifier: Apache-2.0

#include "Apple/ScopeAutoreleasePool.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "RoscMp4Writer.h"

// The Mac's own headers define an FVector; the engine's header takes them in under another name.
#include "Mac/MacSystemIncludes.h"
#import <AVFoundation/AVFoundation.h>

#if WITH_DEV_AUTOMATION_TESTS

namespace
{
	const FIntPoint TestSize(320, 180);
	const FFrameRate TestFrameRate(24000, 1001);
	constexpr int32 TestFrameCount = 24;
	constexpr int32 TestSampleRate = 48000;
	constexpr int32 TestChannelCount = 2;

	/** What a movie file holds, read back through AVFoundation. */
	struct FMp4Read
	{
		int32 PictureTrackCount = 0;
		int32 SoundTrackCount = 0;
		FIntPoint Size = FIntPoint::ZeroValue;
		float FrameRate = 0.0f;
		int32 FrameCount = 0;
		double SoundSeconds = 0.0;
		/** The first picture's colour a quarter and three quarters of the way across, half way down. */
		FColor Left = FColor::Black;
		FColor Right = FColor::Black;
	};

	FColor ReadPixel(CVPixelBufferRef Buffer, int32 X, int32 Y)
	{
		const uint8* Pixel = static_cast<const uint8*>(CVPixelBufferGetBaseAddress(Buffer)) + Y * CVPixelBufferGetBytesPerRow(Buffer) + X * 4;
		return FColor(Pixel[2], Pixel[1], Pixel[0]);
	}

	FMp4Read ReadMp4(const FString& File)
	{
		SCOPED_AUTORELEASE_POOL;
		FMp4Read Read;
		AVURLAsset* Asset = [AVURLAsset URLAssetWithURL:[NSURL fileURLWithPath:File.GetNSString()] options:nil];
		for (AVAssetTrack* Track in Asset.tracks)
		{
			if ([Track.mediaType isEqualToString:AVMediaTypeAudio])
			{
				++Read.SoundTrackCount;
				Read.SoundSeconds = CMTimeGetSeconds(Track.timeRange.duration);
			}
			if (![Track.mediaType isEqualToString:AVMediaTypeVideo])
			{
				continue;
			}
			++Read.PictureTrackCount;
			Read.Size = FIntPoint(FMath::RoundToInt(Track.naturalSize.width), FMath::RoundToInt(Track.naturalSize.height));
			Read.FrameRate = Track.nominalFrameRate;

			AVAssetReader* Reader = [[[AVAssetReader alloc] initWithAsset:Asset error:nil] autorelease];
			AVAssetReaderTrackOutput* Pictures = [[[AVAssetReaderTrackOutput alloc] initWithTrack:Track
				outputSettings:@{ (NSString*)kCVPixelBufferPixelFormatTypeKey: @(kCVPixelFormatType_32BGRA) }] autorelease];
			[Reader addOutput:Pictures];
			[Reader startReading];
			while (CMSampleBufferRef Picture = [Pictures copyNextSampleBuffer])
			{
				if (Read.FrameCount == 0)
				{
					CVPixelBufferRef Buffer = CMSampleBufferGetImageBuffer(Picture);
					CVPixelBufferLockBaseAddress(Buffer, kCVPixelBufferLock_ReadOnly);
					Read.Left = ReadPixel(Buffer, Read.Size.X / 4, Read.Size.Y / 2);
					Read.Right = ReadPixel(Buffer, Read.Size.X * 3 / 4, Read.Size.Y / 2);
					CVPixelBufferUnlockBaseAddress(Buffer, kCVPixelBufferLock_ReadOnly);
				}
				++Read.FrameCount;
				CFRelease(Picture);
			}
		}
		return Read;
	}

	/** Writes the test movie: red on the left and blue on the right, with a second of a tone under it if asked. */
	bool WriteTestMp4(FAutomationTestBase& Test, const FString& File, bool bSound)
	{
		FRoscMp4Writer::FOptions Options;
		Options.File = File;
		Options.Size = TestSize;
		Options.FrameRate = TestFrameRate;
		Options.VideoBitsPerSecond = 2 * 1024 * 1024;
		FRoscMp4Writer Writer(Options);

		FString Error;
		if (!Test.TestTrue(TEXT("The file starts"), Writer.Open(Error)))
		{
			Test.AddError(Error);
			return false;
		}

		TArray<FColor> Picture;
		Picture.SetNumUninitialized(TestSize.X * TestSize.Y);
		for (int32 Index = 0; Index < Picture.Num(); ++Index)
		{
			Picture[Index] = Index % TestSize.X < TestSize.X / 2 ? FColor(255, 0, 0) : FColor(0, 0, 255);
		}
		for (int32 Frame = 0; Frame < TestFrameCount; ++Frame)
		{
			if (!Writer.WriteFrame(Picture, Error))
			{
				Test.AddError(FString::Printf(TEXT("Picture %d was not written: %s"), Frame, *Error));
				return false;
			}
		}

		if (bSound)
		{
			TArray<int16> Tone;
			Tone.SetNumUninitialized(TestSampleRate * TestChannelCount);
			for (int32 Moment = 0; Moment < TestSampleRate; ++Moment)
			{
				const int16 Sample = static_cast<int16>(8000.0 * FMath::Sin(2.0 * UE_DOUBLE_PI * 440.0 * Moment / TestSampleRate));
				Tone[Moment * TestChannelCount] = Sample;
				Tone[Moment * TestChannelCount + 1] = Sample;
			}
			Writer.AddSound(Tone);
		}

		if (!Writer.Close(TestSampleRate, TestChannelCount, Error))
		{
			Test.AddError(FString::Printf(TEXT("The file was not finished: %s"), *Error));
			return false;
		}
		return true;
	}

	void CheckTestPictures(FAutomationTestBase& Test, const FMp4Read& Read)
	{
		Test.TestEqual(TEXT("One picture track"), Read.PictureTrackCount, 1);
		Test.TestEqual(TEXT("The pictures' size"), Read.Size, TestSize);
		Test.TestEqual(TEXT("The frame rate"), Read.FrameRate, static_cast<float>(TestFrameRate.AsDecimal()), 0.01f);
		Test.TestEqual(TEXT("Every picture is there"), Read.FrameCount, TestFrameCount);
		Test.AddInfo(FString::Printf(TEXT("Read back: left %s, right %s"), *Read.Left.ToString(), *Read.Right.ToString()));
		Test.TestTrue(TEXT("The left of the picture is red"), Read.Left.R > 200 && Read.Left.G < 60 && Read.Left.B < 60);
		Test.TestTrue(TEXT("The right of the picture is blue"), Read.Right.B > 200 && Read.Right.R < 60 && Read.Right.G < 60);
	}
}

/**
 * The Mac's MP4 writer: a movie written with it is read back through AVFoundation, with and
 * without sound, and its size, frame rate, frame count, colours and sound are checked.
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRoscMp4WriterTest, "Rosc.Render.Mp4Writer", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FRoscMp4WriterTest::RunTest(const FString& Parameters)
{
	const FString Folder = FPaths::ConvertRelativePathToFull(FPaths::AutomationTransientDir() / TEXT("RoscMp4Writer"));
	IFileManager::Get().MakeDirectory(*Folder, true);

	const FString SilentFile = Folder / TEXT("silent.mp4");
	if (WriteTestMp4(*this, SilentFile, false))
	{
		const FMp4Read Read = ReadMp4(SilentFile);
		CheckTestPictures(*this, Read);
		TestEqual(TEXT("A movie given no sound has no sound track"), Read.SoundTrackCount, 0);
	}

	const FString SoundFile = Folder / TEXT("sound.mp4");
	if (WriteTestMp4(*this, SoundFile, true))
	{
		const FMp4Read Read = ReadMp4(SoundFile);
		CheckTestPictures(*this, Read);
		TestEqual(TEXT("A movie given sound has one sound track"), Read.SoundTrackCount, 1);
		TestEqual(TEXT("The sound is as long as the pictures"), Read.SoundSeconds, TestFrameCount / TestFrameRate.AsDecimal(), 0.05);
		TestFalse(TEXT("The file the sound was joined in is not left behind"), IFileManager::Get().FileExists(*(Folder / TEXT("sound.joined.mp4"))));
	}

	IFileManager::Get().DeleteDirectory(*Folder, false, true);
	return true;
}

#endif
