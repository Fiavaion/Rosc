// Copyright 2026 Fiavaion
// SPDX-License-Identifier: Apache-2.0

using UnrealBuildTool;

public class RoscRenderMac : ModuleRules
{
	public RoscRenderMac(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"MovieRenderPipelineCore"
		});

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"Engine",
			"ImageWriteQueue",
			"SlateCore"
		});

		PublicFrameworks.AddRange(new string[]
		{
			"AVFoundation",
			"CoreMedia",
			"CoreVideo"
		});
	}
}
