// Copyright 2026 Fiavaion
// SPDX-License-Identifier: Apache-2.0

#include "Graph/MovieGraphConfig.h"
#include "Graph/Nodes/MovieGraphGlobalGameOverrides.h"
#include "Misc/AutomationTest.h"
#include "MoviePipelineGameMode.h"
#include "RoscDeliver.h"
#include "RoscRenderGraph.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRoscRenderGraphSettingsTest, "Rosc.Render.Graph.Settings", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

/**
 * The engine applies a render's own settings only where the graph has its Global Game Overrides
 * node: every graph Rosc builds has it, with the render game mode and the delivery's quality level.
 */
bool FRoscRenderGraphSettingsTest::RunTest(const FString& Parameters)
{
	const auto FindSettings = [this](ERoscRenderQuality Quality) -> const UMovieGraphGlobalGameOverridesNode*
	{
		FRoscRenderSpec Spec;
		Spec.OutputDirectory = TEXT("Deliveries");
		Spec.FileName = TEXT("shot0010");
		Spec.Quality = Quality;
		FText Error;
		const UMovieGraphConfig* Graph = Rosc::RenderGraph::Build(Spec, GetTransientPackage(), Error);
		if (!TestNotNull(*FString::Printf(TEXT("The graph is built (%s)"), *Error.ToString()), Graph))
		{
			return nullptr;
		}
		for (const TObjectPtr<UMovieGraphNode>& Node : Graph->GetNodes())
		{
			if (const UMovieGraphGlobalGameOverridesNode* Settings = Cast<UMovieGraphGlobalGameOverridesNode>(Node))
			{
				return Settings;
			}
		}
		return nullptr;
	};

	const UMovieGraphGlobalGameOverridesNode* Draft = FindSettings(ERoscRenderQuality::Epic);
	const UMovieGraphGlobalGameOverridesNode* Master = FindSettings(ERoscRenderQuality::Cinematic);
	if (!TestNotNull(TEXT("A graph has the engine's render settings"), Draft) || !TestNotNull(TEXT("A graph has the engine's render settings"), Master))
	{
		return false;
	}
	TestTrue(TEXT("A render is in the engine's render game mode, which has no pawn"),
		Draft->bOverride_SoftGameModeOverride && Draft->SoftGameModeOverride.Get() == AMoviePipelineGameMode::StaticClass());
	TestTrue(TEXT("A draft is rendered at the Epic level"), Draft->bOverride_ScalabilityQualityLevel && Draft->ScalabilityQualityLevel == EMovieGraphScalabilityQualityLevel::Epic);
	TestTrue(TEXT("The others are rendered at the Cinematic level"), Master->bOverride_ScalabilityQualityLevel && Master->ScalabilityQualityLevel == EMovieGraphScalabilityQualityLevel::Cinematic);
	return true;
}

#endif
