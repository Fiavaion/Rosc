// Copyright 2026 Fiavaion
// SPDX-License-Identifier: Apache-2.0

#include "RoscMovieGraphMp4Node.h"

#include "Graph/MovieGraphBlueprintLibrary.h"
#include "Graph/MovieGraphConfig.h"
#include "Graph/MovieGraphDataTypes.h"
#include "Graph/MovieGraphPipeline.h"
#include "Graph/Nodes/MovieGraphBurnInNode.h"
#include "Graph/Nodes/MovieGraphGlobalOutputSettingNode.h"
#include "ImagePixelData.h"
#include "ImageWriteTask.h"
#include "Misc/App.h"
#include "MoviePipelineImageQuantization.h"
#include "MovieRenderPipelineCoreModule.h"
#include "MovieRenderPipelineDataTypes.h"
#include "RoscMp4Writer.h"
#include "Textures/SlateIcon.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(RoscMovieGraphMp4Node)

#define LOCTEXT_NAMESPACE "RoscMovieGraphMp4Node"

namespace
{
	struct FRoscMp4CodecWriter : public MovieRenderGraph::IVideoCodecWriter
	{
		TUniquePtr<FRoscMp4Writer> Writer;
		FFrameRate FrameRate;
		bool bIncludeSound = true;
		/** Set when the file could not be started or written to; nothing more is tried after that. */
		bool bFailed = false;
	};

	/** The node of this class the render settled on for a branch. */
	const URoscMovieGraphMp4Node* FindEvaluatedNode(const UMovieGraphEvaluatedConfig* Config, const FName BranchName)
	{
		constexpr bool bIncludeCDOs = false;
		constexpr bool bExactMatch = true;
		const URoscMovieGraphMp4Node* Node = Config->GetSettingForBranch<URoscMovieGraphMp4Node>(BranchName, bIncludeCDOs, bExactMatch);
		checkf(Node != nullptr, TEXT("The Rosc MP4 node could not be found in the graph in branch [%s]."), *BranchName.ToString());
		return Node;
	}
}

#if WITH_EDITOR
FText URoscMovieGraphMp4Node::GetNodeTitle(const bool bGetDescriptive) const
{
	return LOCTEXT("NodeTitle", "H.264 MP4 (Rosc)");
}

FText URoscMovieGraphMp4Node::GetMenuCategory() const
{
	return LOCTEXT("NodeCategory", "Output Type");
}

FText URoscMovieGraphMp4Node::GetKeywords() const
{
	return LOCTEXT("NodeKeywords", "mp4 h264 mac mpeg mov movie video rosc");
}

FLinearColor URoscMovieGraphMp4Node::GetNodeTitleColor() const
{
	return FLinearColor(0.047f, 0.654f, 0.537f);
}

FSlateIcon URoscMovieGraphMp4Node::GetIconAndTint(FLinearColor& OutColor) const
{
	OutColor = FLinearColor::White;
	return FSlateIcon(FName("MovieRenderPipelineStyle"), "MovieRenderPipeline.Graph.Icon.RenderMovieFile");
}
#endif

TUniquePtr<MovieRenderGraph::IVideoCodecWriter> URoscMovieGraphMp4Node::Initialize_GameThread(const FMovieGraphVideoNodeInitializationContext& InInitializationContext)
{
	constexpr bool bIncludeCDOs = true;
	constexpr bool bExactMatch = true;
	UMovieGraphGlobalOutputSettingNode* OutputSetting =
		InInitializationContext.EvaluatedConfig->GetSettingForBranch<UMovieGraphGlobalOutputSettingNode>(GlobalsPinName, bIncludeCDOs, bExactMatch);
	const URoscMovieGraphMp4Node* EvaluatedNode = FindEvaluatedNode(InInitializationContext.EvaluatedConfig, InInitializationContext.PassData->Key.RootBranchName);

	FRoscMp4Writer::FOptions Options;
	Options.File = InInitializationContext.FileName;
	Options.Size = InInitializationContext.Resolution;
	Options.FrameRate = UMovieGraphBlueprintLibrary::GetEffectiveFrameRate(OutputSetting, InInitializationContext.Pipeline->GetDataSourceInstance()->GetDisplayRate());
	// Megabits as the engine's MP4 node counts them, so the same setting gives the same file size.
	Options.VideoBitsPerSecond = FMath::RoundToInt(EvaluatedNode->AverageBitrateInMbps * 1024 * 1024);

	TUniquePtr<FRoscMp4CodecWriter> NewWriter = MakeUnique<FRoscMp4CodecWriter>();
	NewWriter->Writer = MakeUnique<FRoscMp4Writer>(Options);
	NewWriter->FrameRate = Options.FrameRate;
	NewWriter->bIncludeSound = EvaluatedNode->bIncludeAudio;
	CachedPipeline = InInitializationContext.Pipeline;
	return NewWriter;
}

bool URoscMovieGraphMp4Node::Initialize_EncodeThread(MovieRenderGraph::IVideoCodecWriter* InWriter)
{
	FRoscMp4CodecWriter* CodecWriter = static_cast<FRoscMp4CodecWriter*>(InWriter);
	FString Error;
	if (!CodecWriter->Writer->Open(Error))
	{
		UE_LOG(LogMovieRenderPipeline, Error, TEXT("Rosc could not start the MP4 movie: %s"), *Error);
		CodecWriter->bFailed = true;
		return false;
	}
	return true;
}

void URoscMovieGraphMp4Node::WriteFrame_EncodeThread(MovieRenderGraph::IVideoCodecWriter* InWriter, FImagePixelData* InPixelData, TArray<FMovieGraphPassData>&& InCompositePasses,
	TObjectPtr<UMovieGraphEvaluatedConfig> InEvaluatedConfig, const FString& InBranchName)
{
	FRoscMp4CodecWriter* CodecWriter = static_cast<FRoscMp4CodecWriter*>(InWriter);
	if (CodecWriter->bFailed || !CodecWriter->Writer->IsOpen())
	{
		return;
	}

	// Eight bits for a display, then the burn-in laid over, as the engine's movie nodes do it.
	constexpr int32 TargetBitDepth = 8;
	const TUniquePtr<FImagePixelData> Quantized = UE::MoviePipeline::QuantizeImagePixelDataToBitDepth(InPixelData, TargetBitDepth);
	for (const FMovieGraphPassData& CompositePass : InCompositePasses)
	{
		TAsyncCompositeImage<FColor>(CompositePass.Value->MoveImageDataToNew())(Quantized.Get());
	}

	const void* Data = nullptr;
	int64 DataSize = 0;
	Quantized->GetRawData(Data, DataSize);
	FString Error;
	if (!CodecWriter->Writer->WriteFrame(MakeArrayView(static_cast<const FColor*>(Data), static_cast<int32>(DataSize / sizeof(FColor))), Error))
	{
		UE_LOG(LogMovieRenderPipeline, Error, TEXT("Rosc could not write a picture of the MP4 movie: %s"), *Error);
		CodecWriter->bFailed = true;
	}
}

void URoscMovieGraphMp4Node::BeginFinalize_EncodeThread(MovieRenderGraph::IVideoCodecWriter* InWriter)
{
	FRoscMp4CodecWriter* CodecWriter = static_cast<FRoscMp4CodecWriter*>(InWriter);
	// Without sound being rendered (as with -nosound) there is none to ask for.
	if (CodecWriter->bFailed || !CodecWriter->Writer->IsOpen() || !CodecWriter->bIncludeSound || !FApp::CanEverRenderAudio())
	{
		return;
	}

	MovieRenderGraph::Audio::WriteShotAudioSamples(
		CachedPipeline->GetAudioRendererInstance()->GetAudioState(),
		CodecWriter->LightweightSourceData,
		CodecWriter->FrameRate,
		[CodecWriter](TArrayView<int16> Samples)
		{
			CodecWriter->Writer->AddSound(Samples);
		});
}

void URoscMovieGraphMp4Node::Finalize_EncodeThread(MovieRenderGraph::IVideoCodecWriter* InWriter)
{
	FRoscMp4CodecWriter* CodecWriter = static_cast<FRoscMp4CodecWriter*>(InWriter);
	if (CodecWriter->bFailed || !CodecWriter->Writer->IsOpen())
	{
		return;
	}

	// The render's sound is in the form its first finished piece has.
	int32 SampleRate = 0;
	int32 ChannelCount = 0;
	if (CachedPipeline.IsValid() && CachedPipeline->GetAudioRendererInstance() != nullptr)
	{
		const MoviePipeline::FAudioState& Sound = CachedPipeline->GetAudioRendererInstance()->GetAudioState();
		if (!Sound.FinishedSegments.IsEmpty())
		{
			SampleRate = FMath::RoundToInt(Sound.FinishedSegments[0].SampleRate);
			ChannelCount = FMath::RoundToInt(Sound.FinishedSegments[0].NumChannels);
		}
	}

	FString Error;
	if (!CodecWriter->Writer->Close(SampleRate, ChannelCount, Error))
	{
		UE_LOG(LogMovieRenderPipeline, Error, TEXT("Rosc could not finish the MP4 movie: %s"), *Error);
	}
}

const TCHAR* URoscMovieGraphMp4Node::GetFilenameExtension() const
{
	return TEXT("mp4");
}

bool URoscMovieGraphMp4Node::IsAudioSupported() const
{
	return true;
}

void URoscMovieGraphMp4Node::InjectNodesPostEvaluation(const FName& InBranchName, UMovieGraphEvaluatedConfig* InEvaluatedConfig, TArray<UMovieGraphSettingNode*>& OutInjectedNodes)
{
	if (bEnableBurnIn)
	{
		UMovieGraphOutputBurnInNode* BurnInNode = NewObject<UMovieGraphOutputBurnInNode>(InEvaluatedConfig);
		BurnInNode->bOverride_OutputName = true;
		BurnInNode->bOverride_FileNameFormat = true;
		BurnInNode->bOverride_OutputRestriction = true;
		BurnInNode->bOverride_LayerNameFormat = true;
		BurnInNode->bOverride_BurnInClass = true;
		BurnInNode->bOverride_bCompositeOntoFinalImage = true;
		BurnInNode->OutputName = TEXT("MP4");
		BurnInNode->FileNameFormat = BurnInFileNameFormat;
		BurnInNode->OutputRestriction = FSoftClassPath(GetClass());
		BurnInNode->LayerNameFormat = FString();
		BurnInNode->BurnInClass = BurnInClass;
		BurnInNode->bCompositeOntoFinalImage = bCompositeOntoFinalImage;
		OutInjectedNodes.Add(BurnInNode);
	}
}

#undef LOCTEXT_NAMESPACE
