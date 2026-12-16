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
struct FBuildingSplineFootprint;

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
	UPROPERTY(EditAnywhere, Category="Buildings|Generation",
		meta=(ClampMin="0", ToolTip=
			"Zero-based index of the layer whose floor count is set by the OSM import. Other layers use their preset floor counts."
		))
	int32 WallPresetIndex = 0;
	UPROPERTY(EditAnywhere, Category="Buildings|Generation",
		meta=(ClampMin="1", ToolTip=
			"Floor count for modular OSM buildings with no usable height or building:levels tag."))
	int32 DefaultNumFloors = 1;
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
	UFUNCTION(CallInEditor, Category="Buildings", meta=(DisplayName="Delete Generated Buildings"))
	void DeleteGeneratedBuildings();

private:
	// Retained to remove spline components saved by the earlier generator on regeneration.
	UPROPERTY()
	TArray<TObjectPtr<USplineComponent>> GeneratedSplines;

	bool ProjectRing(FBuildingSplineRing& Ring, const ALandscape& Landscape) const;
	static void LevelFootprint(FBuildingSplineFootprint& Footprint);
	bool RemoveGeneratedBuildings(int32& DeletedCount);
};
