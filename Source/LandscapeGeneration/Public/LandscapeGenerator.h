#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "PipelineContext.h"
#include "Pipeline/BlockIOs.h"
#include "LandscapeGenerator.generated.h"

class ALandscape;
class UTexture2D;
class UMaterialInstanceConstant;
class UMaterialInterface;
class UImagePipelinePreset;


// Generate a Landscape from a heightmap preset, then optionally download imagery.
UCLASS()
class LANDSCAPEGENERATION_API ALandscapeGenerator : public AActor
{
	GENERATED_BODY()

public:
	ALandscapeGenerator();

	UPROPERTY(EditAnywhere, Category="Preset")
	TObjectPtr<UImagePipelinePreset> HeightmapPreset;

    UPROPERTY(EditAnywhere, Category="Preset", meta=(ToolTip="Optional imagery pipeline. Use matching area bounds to align it with the heightmap."))
    TObjectPtr<UImagePipelinePreset> ImageryPreset;

	UPROPERTY(EditAnywhere, Category="Landscape",
		meta=(ToolTip=
			"Trim padding components when creating the Landscape. May crop height samples."))
	bool bTrimLandscapePadding = false;
	UPROPERTY(EditInstanceOnly, Category="Landscape", meta=(ToolTip="Optional existing landscape to cut a visibility hole in, using the generated landscape's world-space footprint. Target material must support landscape visibility holes."))
	TObjectPtr<ALandscape> TargetLandscape;
	UPROPERTY(EditAnywhere, Category="Landscape", meta=(Units="cm", ClampMin="0", ToolTip="Blend the smaller landscape's border heights to Target Landscape over this width. Zero disables height blending. Imagery is unchanged."))
	double BoundaryBlendWidthCm = 1000.0;
	UPROPERTY(VisibleInstanceOnly, Category="Landscape")
	TObjectPtr<UMaterialInstanceConstant> TargetHoleMaterial;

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
	UPROPERTY(VisibleAnywhere, Transient, Category="Pipeline|Results")
	FIntPoint HeightmapResolution{};
	UPROPERTY(VisibleInstanceOnly, Category="Pipeline|Results")
	TObjectPtr<UTexture2D> ImportedImagery;
	UPROPERTY(VisibleInstanceOnly, Category="Pipeline|Results")
	TObjectPtr<UMaterialInstanceConstant> ImageryMaterial;
	UPROPERTY(VisibleInstanceOnly, Category="Pipeline|Results")
	TWeakObjectPtr<ALandscape> SpawnedLandscape;

	UPROPERTY(VisibleInstanceOnly, Category="Landscape|Georeference")
	FString LandscapeCRS;
	// Projected coordinate of the first source sample (pixel center).
	UPROPERTY(VisibleInstanceOnly, Category="Landscape|Georeference")
	FVector2D GeographicOrigin{};
	// Maps centimeter offsets east/south from GeographicOrigin into Landscape vertex coordinates.
	UPROPERTY(VisibleInstanceOnly, Category="Landscape|Georeference")
	FTransform GeographicToLandscape{};

	UFUNCTION(CallInEditor, Category="Pipeline", meta=(DisplayName="Generate Landscape"))
	void GenerateLandscape();

    UFUNCTION(CallInEditor, Category="Pipeline", meta=(DisplayName="Delete Landscape"))
    void DeleteGeneratedLandscape();

	// Editor/game-thread operation; updates the generated Landscape and its metadata.
	TOptional<FPipelineError> SpawnLandscape(const FHeightmapResult& Heightmap, bool bTrimPadding = false);
	UFUNCTION(CallInEditor, Category="Pipeline")
	void CancelDownload();

	virtual void Destroyed() override;
	virtual void BeginDestroy() override;

private:
	TOptional<FPipelineError> BlendBoundaryHeights();
	TOptional<FPipelineError> CutTargetLandscapeHole();
	void RemoveTargetLandscapeHole();
	UPROPERTY()
	TWeakObjectPtr<ALandscape> HoleLandscape;
	UPROPERTY()
	FGuid HoleLayerGuid;
	UPROPERTY()
	TObjectPtr<UMaterialInterface> PreviousTargetHoleMaterial;
    bool DeleteGeneratedContent();
	TOptional<FPipelineError> ApplyImageryMaterial(const FImageryResult& Image, const FIntPoint& HeightmapSize,
	                                               const FIntPoint& LandscapeSize);
	void FinishRun(EPipelineResultStatus ResultStatus, const FPipelineError* Error = nullptr);
	TOptional<FCancellationSource> ActiveCancellation;
    bool bDeleteGeneratedWhenFinished = false;
};
