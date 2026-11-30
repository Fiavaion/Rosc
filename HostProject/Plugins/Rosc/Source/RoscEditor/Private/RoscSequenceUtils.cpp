// Copyright 2026 Fiavaion
// SPDX-License-Identifier: Apache-2.0

#include "RoscSequenceUtils.h"

#include "AssetToolsModule.h"
#include "CineCameraActor.h"
#include "Components/ActorComponent.h"
#include "Editor.h"
#include "GameFramework/Actor.h"
#include "LevelSequence.h"
#include "LevelSequenceEditorBlueprintLibrary.h"
#include "Misc/PackageName.h"
#include "MovieScene.h"
#include "MovieSceneCommonHelpers.h"
#include "MovieSceneSequencePlayer.h"
#include "ObjectTools.h"
#include "Sections/MovieSceneSubSection.h"
#include "Tracks/MovieSceneFloatTrack.h"
#include "RoscCameraPackageComponent.h"

FFrameRate Rosc::SequenceUtils::GetFrameRate(double FramesPerSecond)
{
	const int32 Nominal = FMath::RoundToInt32(FramesPerSecond);
	if (FMath::IsNearlyEqual(FramesPerSecond, static_cast<double>(Nominal), 0.001))
	{
		return FFrameRate(Nominal, 1);
	}
	// The NTSC family runs a thousandth slow: 23.976 is 24000/1001, 29.97 is 30000/1001.
	if (FMath::IsNearlyEqual(FramesPerSecond, Nominal * 1000.0 / 1001.0, 0.01))
	{
		return FFrameRate(Nominal * 1000, 1001);
	}
	return FFrameRate(FMath::RoundToInt32(FramesPerSecond * 1000.0), 1000);
}

FFrameRate Rosc::SequenceUtils::GetCameraFrameRate(const ACineCameraActor* Camera)
{
	const URoscCameraPackageComponent* Package = URoscCameraPackageComponent::Find(Camera);
	return GetFrameRate(Package != nullptr ? Package->Package.FramesPerSecond : 24.0);
}

ULevelSequence* Rosc::SequenceUtils::CreateSequence(const FString& PackageName, FFrameRate DisplayRate)
{
	IAssetTools& AssetTools = FAssetToolsModule::GetModule().Get();

	FString UniquePackageName;
	FString AssetName;
	AssetTools.CreateUniqueAssetName(PackageName, FString(), UniquePackageName, AssetName);

	ULevelSequence* Sequence = Cast<ULevelSequence>(AssetTools.CreateAsset(AssetName, FPackageName::GetLongPackagePath(UniquePackageName), ULevelSequence::StaticClass(), nullptr));
	if (Sequence != nullptr)
	{
		Sequence->Initialize();
		Sequence->GetMovieScene()->SetDisplayRate(DisplayRate);
	}
	return Sequence;
}

Rosc::SequenceUtils::FScopedPlayhead::FScopedPlayhead()
	: Ticks(ULevelSequenceEditorBlueprintLibrary::GetGlobalPosition(EMovieSceneTimeUnit::TickResolution).Frame)
{
}

Rosc::SequenceUtils::FScopedPlayhead::~FScopedPlayhead()
{
	SetPlayheadTicks(Ticks);
}

void Rosc::SequenceUtils::NotifySequencer(bool bImmediately)
{
	if (GEditor->IsTransactionActive())
	{
		return;
	}
	if (bImmediately)
	{
		ULevelSequenceEditorBlueprintLibrary::ForceUpdate();
	}
	else
	{
		ULevelSequenceEditorBlueprintLibrary::RefreshCurrentLevelSequence();
	}
}

void Rosc::SequenceUtils::SetPlayheadTicks(FFrameTime Ticks)
{
	ULevelSequenceEditorBlueprintLibrary::SetGlobalPosition(FMovieSceneSequencePlaybackParams(Ticks, EUpdatePositionMethod::Scrub), EMovieSceneTimeUnit::TickResolution);
}

Rosc::SequenceUtils::FBakeTarget Rosc::SequenceUtils::FindOrCreateBakeTarget(const AActor* NamedAfter, const TCHAR* NameSuffix, const ACineCameraActor* Camera)
{
	FBakeTarget Target;
	Target.Sequence = ULevelSequenceEditorBlueprintLibrary::GetFocusedLevelSequence();
	if (Target.Sequence != nullptr)
	{
		Target.StartFrame = ULevelSequenceEditorBlueprintLibrary::GetLocalPosition().Frame.FloorToFrame();
		return Target;
	}

	ULevelSequence* NewSequence = CreateSequence(FString(SequenceFolder) / ObjectTools::SanitizeObjectName(NamedAfter->GetActorLabel() + NameSuffix), GetCameraFrameRate(Camera));
	if (NewSequence != nullptr && ULevelSequenceEditorBlueprintLibrary::OpenLevelSequence(NewSequence))
	{
		Target.Sequence = NewSequence;
	}
	return Target;
}

FGuid Rosc::SequenceUtils::FindBinding(ULevelSequence* Sequence, UObject* Object)
{
	return Sequence->FindBindingFromObject(Object, MovieSceneHelpers::CreateTransientSharedPlaybackState(Object->GetWorld(), Sequence));
}

FGuid Rosc::SequenceUtils::FindOrAddBinding(ULevelSequence* Sequence, AActor* Actor)
{
	FGuid Binding = FindBinding(Sequence, Actor);
	if (!Binding.IsValid())
	{
		Binding = Sequence->GetMovieScene()->AddPossessable(Actor->GetActorLabel(), Actor->GetClass());
		Sequence->BindPossessableObject(Binding, *Actor, Actor->GetWorld());
	}
	return Binding;
}

FGuid Rosc::SequenceUtils::FindOrAddComponentBinding(ULevelSequence* Sequence, UActorComponent* Component)
{
	FGuid Binding = FindBinding(Sequence, Component);
	if (!Binding.IsValid())
	{
		// A component is bound under its actor, and is found again by its name within that actor.
		AActor* Owner = Component->GetOwner();
		const FGuid OwnerBinding = FindOrAddBinding(Sequence, Owner);
		UMovieScene* MovieScene = Sequence->GetMovieScene();
		Binding = MovieScene->AddPossessable(Component->GetName(), Component->GetClass());
		MovieScene->FindPossessable(Binding)->SetParent(OwnerBinding, MovieScene);
		Sequence->BindPossessableObject(Binding, *Component, Owner);
	}
	return Binding;
}

UMovieSceneFloatTrack* Rosc::SequenceUtils::FindFloatTrack(UMovieScene* MovieScene, const FGuid& Binding, FName PropertyName)
{
	if (const FMovieSceneBinding* Existing = MovieScene->FindBinding(Binding))
	{
		for (UMovieSceneTrack* Track : Existing->GetTracks())
		{
			UMovieSceneFloatTrack* FloatTrack = Cast<UMovieSceneFloatTrack>(Track);
			if (FloatTrack != nullptr && FloatTrack->GetPropertyName() == PropertyName)
			{
				return FloatTrack;
			}
		}
	}
	return nullptr;
}

UMovieSceneFloatTrack* Rosc::SequenceUtils::FindOrAddFloatTrack(UMovieScene* MovieScene, const FGuid& Binding, FName PropertyName, const FString& PropertyPath, const FText& DisplayName)
{
	UMovieSceneFloatTrack* Track = FindFloatTrack(MovieScene, Binding, PropertyName);
	if (Track == nullptr)
	{
		Track = MovieScene->AddTrack<UMovieSceneFloatTrack>(Binding);
		Track->SetPropertyNameAndPath(PropertyName, PropertyPath);
		Track->SetDisplayName(DisplayName);
	}
	return Track;
}

void Rosc::SequenceUtils::IncludeInPlaybackRange(UMovieScene* MovieScene, const TRange<FFrameNumber>& Range)
{
	const TRange<FFrameNumber> PlaybackRange = MovieScene->GetPlaybackRange();
	if (PlaybackRange.IsEmpty() || !PlaybackRange.Contains(Range))
	{
		MovieScene->SetPlaybackRange(PlaybackRange.IsEmpty() ? Range : TRange<FFrameNumber>::Hull(PlaybackRange, Range));
	}
}

void Rosc::SequenceUtils::IncludeInShot(ULevelSequence* Sequence, const TRange<FFrameNumber>& Range)
{
	// From the sequence that was baked into up to the one Sequencer has open: each holds the one before.
	const TArray<UMovieSceneSubSection*> Holders = ULevelSequenceEditorBlueprintLibrary::GetFocusedLevelSequence() == Sequence
		? ULevelSequenceEditorBlueprintLibrary::GetSubSequenceHierarchy()
		: TArray<UMovieSceneSubSection*>();
	UMovieScene* MovieScene = Sequence->GetMovieScene();
	TRange<FFrameNumber> Needed = Range;
	for (int32 Level = Holders.Num(); MovieScene != nullptr; --Level)
	{
		const TRange<FFrameNumber> Before = MovieScene->GetPlaybackRange();
		MovieScene->Modify();
		IncludeInPlaybackRange(MovieScene, Needed);
		const TRange<FFrameNumber> After = MovieScene->GetPlaybackRange();
		if (Before.IsEmpty() || !Before.HasUpperBound() || !After.HasUpperBound())
		{
			return;
		}
		const FFrameNumber OldEnd = UE::MovieScene::DiscreteExclusiveUpper(Before);
		const FFrameNumber NewEnd = UE::MovieScene::DiscreteExclusiveUpper(After);
		if (NewEnd <= OldEnd)
		{
			return;
		}

		// The sequence is seen through its camera to its new end.
		if (const UMovieSceneTrack* Cuts = MovieScene->GetCameraCutTrack())
		{
			for (UMovieSceneSection* Cut : Cuts->GetAllSections())
			{
				if (Cut->HasEndFrame() && Cut->GetExclusiveEndFrame() == OldEnd)
				{
					Cut->Modify();
					Cut->SetEndFrame(TRangeBound<FFrameNumber>::Exclusive(NewEnd));
					Cut->MarkAsChanged();
				}
			}
		}

		// The shot that holds it plays it to its new end, measured through the shot's own timing.
		UMovieSceneSubSection* Holder = Level > 0 ? Holders[Level - 1] : nullptr;
		if (Holder == nullptr || !Holder->HasStartFrame() || !Holder->HasEndFrame())
		{
			return;
		}
		const FFrameNumber ShotStart = Holder->GetInclusiveStartFrame();
		const FFrameNumber ShotEnd = Holder->GetExclusiveEndFrame();
		const FMovieSceneSequenceTransform ToInner = Holder->OuterToInnerTransform();
		const double InnerAtStart = ToInner.TransformTime(FFrameTime(ShotStart)).AsDecimal();
		const double InnerAtEnd = ToInner.TransformTime(FFrameTime(ShotEnd)).AsDecimal();
		const double InnerPerOuter = ShotEnd > ShotStart ? (InnerAtEnd - InnerAtStart) / (ShotEnd - ShotStart).Value : 0.0;
		if (InnerPerOuter <= 0.0 || NewEnd.Value <= InnerAtEnd)
		{
			return;
		}
		const FFrameNumber Grow(FMath::CeilToInt32((NewEnd.Value - InnerAtEnd) / InnerPerOuter - 1.e-6));

		UMovieScene* Outer = Holder->GetTypedOuter<UMovieScene>();
		const TRange<FFrameNumber> OuterRange = Outer->GetPlaybackRange();
		if (UMovieSceneTrack* Track = Holder->GetTypedOuter<UMovieSceneTrack>())
		{
			Track->Modify();
			for (UMovieSceneSection* Later : Track->GetAllSections())
			{
				if (Later != Holder && Later->HasStartFrame() && Later->GetInclusiveStartFrame() >= ShotEnd)
				{
					Later->Modify();
					Later->MoveSection(Grow);
					Later->MarkAsChanged();
				}
			}
		}
		Holder->Modify();
		Holder->SetEndFrame(TRangeBound<FFrameNumber>::Exclusive(ShotEnd + Grow));
		// Marked, so that Sequencer compiles the shot's new length and plays to it.
		Holder->MarkAsChanged();

		// The holding sequence grows by as much, when it played to this shot's end or past it.
		const FFrameNumber OuterEnd = OuterRange.HasUpperBound() ? UE::MovieScene::DiscreteExclusiveUpper(OuterRange) : ShotEnd;
		Needed = TRange<FFrameNumber>(ShotStart, (OuterEnd >= ShotEnd ? OuterEnd : ShotEnd) + Grow);
		MovieScene = Outer;
	}
}
