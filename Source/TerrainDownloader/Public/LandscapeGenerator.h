#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Pipeline/BlockContext.h"
#include "Pipeline/BlockIOs.h"
#include "LandscapeGenerator.generated.h"

class ALandscape;
class UImagePipelinePreset;



// Generate a Landscape from a heightmap preset, then optionally download imagery.
UCLASS()
class TERRAINDOWNLOADER_API ALandscapeGenerator : public AActor
{
	GENERATED_BODY()

public:
	ALandscapeGenerator();

    UPROPERTY(EditAnywhere, Category="Preset")
    TObjectPtr<UImagePipelinePreset> Preset;

	UPROPERTY(EditAnywhere, Category="Landscape",
		meta=(ToolTip=
			"Trim padding components when creating the Landscape. May crop height samples."))
	bool bTrimLandscapePadding = false;

	UPROPERTY(VisibleAnywhere, Transient, Category="Pipeline|Status")
	bool bIsRunning = false;
	UPROPERTY(VisibleAnywhere, Transient, Category="Pipeline|Status")
	double Progress = 0;
	UPROPERTY(VisibleAnywhere, Transient, Category="Pipeline|Status")
	FString Status = TEXT("Ready");
	UPROPERTY(VisibleAnywhere, Transient, Category="Pipeline|Results")
	FIntPoint Resolution{};
	UPROPERTY(VisibleAnywhere, Transient, Category="Pipeline|Results")
	FString SavedFilePath;
	UPROPERTY(VisibleAnywhere, Transient, Category="Pipeline|Results")
	double MinElevationMeters = 0;
	UPROPERTY(VisibleAnywhere, Transient, Category="Pipeline|Results")
	double MaxElevationMeters = 0;
    UPROPERTY(VisibleAnywhere, Transient, Category="Pipeline|Results")
    FIntPoint ImageryResolution{};
    UPROPERTY(VisibleAnywhere, Transient, Category="Pipeline|Results")
    FString ImagerySavedFilePath;
	UPROPERTY(VisibleInstanceOnly, Transient, Category="Pipeline|Results")
	TWeakObjectPtr<ALandscape> SpawnedLandscape;

	UFUNCTION(CallInEditor, Category="Pipeline", meta=(DisplayName="Generate Landscape"))
	void GenerateLandscape();
	UFUNCTION(CallInEditor, Category="Pipeline")
	void CancelDownload();

	virtual void Destroyed() override;
	virtual void BeginDestroy() override;

private:
	void FinishRun(EImagePipelineResultStatus ResultStatus, const FImagePipelineError* Error = nullptr);
	TOptional<FTerrainCancellationSource> ActiveCancellation;
};
