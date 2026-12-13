#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Building.generated.h"

class USplineComponent;
class UDynamicMeshComponent;
struct FBuildingSplineFootprint;
struct FBuildingSplineRing;

UCLASS()
class BUILDINGGENERATION_API ABuilding : public AActor
{
	GENERATED_BODY()

public:
	ABuilding();

	UPROPERTY(VisibleAnywhere, Category="Building|Footprint")
	TObjectPtr<USplineComponent> FootprintSpline;
	UPROPERTY(VisibleAnywhere, Category="Building|Geometry")
	TObjectPtr<UDynamicMeshComponent> BuildingMesh;
	UPROPERTY(EditAnywhere, Category="Building|Geometry", meta=(Units="cm", ClampMin="1"))
	double BuildingHeightCm = 300.0;
	UPROPERTY(EditAnywhere, Category="Building|Geometry", meta=(Units="cm", ClampMin="0"))
	double FoundationOffsetCm = 0.0;
	UPROPERTY(VisibleInstanceOnly, Transient, Category="Building|Geometry")
	FString MeshStatus{TEXT("Ready")};

	UFUNCTION(CallInEditor, Category="Building", meta=(DisplayName="Generate Building Mesh"))
	void GenerateBuildingMesh();
	UPROPERTY(VisibleInstanceOnly, Category="Building|Footprint")
	TArray<TObjectPtr<USplineComponent>> CourtyardSplines;
	UPROPERTY(VisibleInstanceOnly, Category="Building|Source")
	int64 FeatureId = -1;
	UPROPERTY(VisibleInstanceOnly, Category="Building|Source")
	TMap<FString, FString> Attributes;

	// Copies projected world-space rings and source metadata into this actor.
	void SetFootprint(const FBuildingSplineFootprint& Footprint);

private:
	static void FillSpline(USplineComponent& Spline, const FBuildingSplineRing& Ring);
};
