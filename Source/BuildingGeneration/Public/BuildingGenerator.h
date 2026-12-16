#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "BuildingGenerator.generated.h"

class ALandscape;
class ALandscapeGenerator;
class ABuilding;
class UBuildingPipelinePreset;
class UBuildingGenerationPreset;
class USplineComponent;
struct FBuildingSplineRing;

UCLASS()
class BUILDINGGENERATION_API ABuildingGenerator : public AActor
{
	GENERATED_BODY()

public:
	ABuildingGenerator();

	UPROPERTY(EditAnywhere, Category="Buildings|Import")
	TObjectPtr<UBuildingPipelinePreset> Preset;
	UPROPERTY(EditAnywhere, Category="Buildings|Generation")
	TObjectPtr<UBuildingGenerationPreset> GenerationPreset;
	UPROPERTY(EditInstanceOnly, Category="Buildings|Import")
	TObjectPtr<ALandscapeGenerator> LandscapeGenerator;
	UPROPERTY(VisibleInstanceOnly, Category="Buildings|Overpass", meta=(MultiLine="true"))
	FString OverpassQuery;

	UFUNCTION(CallInEditor, Category="Buildings|Overpass", meta=(DisplayName="Generate Overpass Query"))
	void GenerateOverpassQuery();
	UPROPERTY(VisibleInstanceOnly, Transient, Category="Buildings|Status")
	FString Status{TEXT("Ready")};
	UPROPERTY(VisibleInstanceOnly, Category="Buildings|Results")
	TArray<TObjectPtr<ABuilding>> GeneratedBuildings;

	UFUNCTION(CallInEditor, Category="Buildings", meta=(DisplayName="Generate Building Splines"))
	void GenerateBuildingSplines();

private:
	// Retained to remove spline components saved by the earlier generator on regeneration.
	UPROPERTY()
	TArray<TObjectPtr<USplineComponent>> GeneratedSplines;

	bool ProjectRing(FBuildingSplineRing& Ring, const ALandscape& Landscape) const;
};
