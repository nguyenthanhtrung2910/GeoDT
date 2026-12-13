#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "BuildingGenerator.generated.h"

class ALandscape;
class ABuilding;
class ALandscapeGenerator;
class USplineComponent;
struct FBuildingSplineRing;

UCLASS()
class BUILDINGGENERATION_API ABuildingGenerator : public AActor
{
	GENERATED_BODY()

public:
	ABuildingGenerator();

	UPROPERTY(EditAnywhere, Category="Buildings|Import", meta=(FilePathFilter="osm"))
	FFilePath OSMFile;
	UPROPERTY(EditInstanceOnly, Category="Buildings|Import")
	TObjectPtr<ALandscapeGenerator> LandscapeGenerator;
	UPROPERTY(EditAnywhere, Category="Buildings|Import")
	FString LayerName{TEXT("multipolygons")};
	UPROPERTY(EditAnywhere, Category="Buildings|Import")
	FString AttributeFilter{TEXT("building IS NOT NULL AND building <> 'no'")};
	UPROPERTY(EditAnywhere, Category="Buildings|Placement", meta=(Units="cm", ClampMin="0"))
	double PreviewHeightOffsetCm = 10.0;
	UPROPERTY(EditAnywhere, Category="Buildings|Placement")
	bool bSkipUncoveredBuildings = true;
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
