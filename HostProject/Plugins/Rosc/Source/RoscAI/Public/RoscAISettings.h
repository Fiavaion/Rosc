// Copyright 2026 Fiavaion
// SPDX-License-Identifier: Apache-2.0

#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "Engine/EngineTypes.h"
#include "RoscAISettings.generated.h"

/** Where a picture job is run. */
UENUM()
enum class ERoscAIBackend : uint8
{
	/** Inside the editor: on this machine's graphics card on Windows, on its processor on a Mac. */
	Editor UMETA(DisplayName = "In the Editor"),
	/** In a helper program on this machine, started by Rosc with the user's Python. */
	Helper UMETA(DisplayName = "Helper on This Machine"),
	/** On a machine the user or studio runs. Pictures leave this machine, so it asks first. */
	Server UMETA(DisplayName = "Server Elsewhere")
};

/** How long the shot assistant's model thinks before it plans. */
UENUM()
enum class ERoscAssistantEffort : uint8
{
	/** As the model is set to think when nothing is asked. */
	ModelDefault UMETA(DisplayName = "The Model's Own"),
	Low UMETA(DisplayName = "Low"),
	Medium UMETA(DisplayName = "Medium"),
	High UMETA(DisplayName = "High")
};

/**
 * Per-user preferences for Rosc's AI features, under Editor Preferences > Plugins > Rosc AI.
 * Kept in the user's own settings for this project, never in project files that are shared:
 * they hold keys and what the user has agreed to.
 */
UCLASS(config = EditorPerProjectUserSettings, meta = (DisplayName = "Rosc AI"))
class ROSCAI_API URoscAISettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	/** Where depth, matte and focal length jobs are run. */
	UPROPERTY(config, EditAnywhere, Category = "Picture Jobs", meta = (DisplayName = "Run Picture Jobs"))
	ERoscAIBackend Backend = ERoscAIBackend::Editor;

	/**
	 * The folder model files are kept in, shared by all projects. Left empty, it is Rosc/Models
	 * in this user's own settings folder.
	 */
	UPROPERTY(config, EditAnywhere, Category = "Picture Jobs", meta = (DisplayName = "Models Folder"))
	FDirectoryPath ModelsFolder;

	/** The Python the helper is started with: one that has onnxruntime, numpy and pillow. Left empty, it is the one the system finds: python on Windows, python3 on a Mac. */
	UPROPERTY(config, EditAnywhere, Category = "Helper on This Machine", meta = (DisplayName = "Python"))
	FFilePath HelperPython;

	/** The address of a Rosc AI server on another machine, such as https://render01:8750. */
	UPROPERTY(config, EditAnywhere, Category = "Server Elsewhere", meta = (DisplayName = "Address"))
	FString ServerUrl;

	/** The key that server was started with. */
	UPROPERTY(config, EditAnywhere, Category = "Server Elsewhere", meta = (DisplayName = "Key", PasswordField = true))
	FString ServerKey;

	/** Your own Claude API key, for the shot assistant. */
	UPROPERTY(config, EditAnywhere, Category = "Shot Assistant", meta = (DisplayName = "Claude API Key", PasswordField = true))
	FString AssistantKey;

	/** The Claude model the shot assistant asks. Sonnet planned as well as Opus in Rosc's testing, at about half the price. */
	UPROPERTY(config, EditAnywhere, Category = "Shot Assistant", meta = (DisplayName = "Model"))
	FString AssistantModel = TEXT("claude-sonnet-5-5");

	/** How long the model thinks before it plans. Less is quicker and cheaper; more can plan harder moves better. */
	UPROPERTY(config, EditAnywhere, Category = "Shot Assistant", meta = (DisplayName = "Effort"))
	ERoscAssistantEffort AssistantEffort = ERoscAssistantEffort::ModelDefault;

	/** Where the shot assistant's requests go. Change it only when your studio routes the Claude API through a gateway of its own. */
	UPROPERTY(config, EditAnywhere, Category = "Shot Assistant", AdvancedDisplay, meta = (DisplayName = "Messages API Address"))
	FString AssistantUrl = TEXT("https://api.anthropic.com/v1/messages");

	/** The hosts the user has agreed to send data to from this project. Changed from the AI tab (see Rosc::AIConsent), so it is not shown here. */
	UPROPERTY(config)
	TArray<FString> ConsentedHosts;

	/**
	 * The models whose notice before download the user has agreed to, each as its id and the
	 * notice's fingerprint (ADR-012). Changed from the AI tab (see Rosc::AIConsent), so it is not shown here.
	 */
	UPROPERTY(config)
	TArray<FString> AcceptedModelNotices;

	virtual FName GetContainerName() const override;
	virtual FName GetCategoryName() const override;
};
