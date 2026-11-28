// Copyright 2026 Fiavaion
// SPDX-License-Identifier: Apache-2.0

#pragma once

#include "CoreMinimal.h"
#include "Misc/FrameRate.h"

/**
 * Writes pictures, and sound when there is some, as H.264 and AAC in an MP4 file through
 * macOS's AVFoundation. Pictures are written as they come. A render only has its sound once its
 * last picture is made, so sound is kept and joined to the pictures when the file is closed.
 */
class FRoscMp4Writer
{
public:
	struct FOptions
	{
		FString File;
		FIntPoint Size = FIntPoint::ZeroValue;
		FFrameRate FrameRate = FFrameRate(24, 1);
		int32 VideoBitsPerSecond = 8 * 1024 * 1024;
	};

	explicit FRoscMp4Writer(const FOptions& InOptions);
	~FRoscMp4Writer();

	/** Starts the file. A file already there under the same name is replaced. */
	bool Open(FString& OutError);
	bool IsOpen() const;

	/** One picture of the file's size: 8-bit rows from the top, already coded for a Rec.709 display. */
	bool WriteFrame(TConstArrayView<FColor> Pixels, FString& OutError);

	/** Sound to go under the pictures from their start: 16-bit samples, one of each channel for every moment. */
	void AddSound(TConstArrayView<int16> Samples);

	/** Finishes the file. Sound of this rate and channel count is joined in if any was added. */
	bool Close(int32 SoundSampleRate, int32 SoundChannelCount, FString& OutError);

private:
	struct FState;

	bool JoinSound(int32 SampleRate, int32 ChannelCount, FString& OutError);

	FOptions Options;
	TUniquePtr<FState> State;
	TArray<int16> Sound;
	int64 FrameCount = 0;
};
