#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Building.generated.h"

class USplineComponent;
class UDynamicMeshComponent;
class UWallComponent;
class UBuildingPipelinePreset;
class UBuildingGenerationPreset;
struct FBuildingSplineFootprint;
struct FBuildingSplineRing;

UCLASS()
class BUILDINGGENERATION_API ABuilding : public AActor
{
	GENERATED_BODY()

public:
	ABuilding();
	UPROPERTY(EditInstanceOnly, Category="Building")
	TObjectPtr<UBuildingGenerationPreset> BuildingGenerationPreset;
	UPROPERTY(VisibleInstanceOnly, Category="Building")
	TArray<TObjectPtr<UWallComponent>> WallLayers;
	UPROPERTY(VisibleInstanceOnly, Transient, Category="Building")
	FString WallLayerStatus;
	UFUNCTION(BlueprintCallable, CallInEditor, Category="Building")
	void GenerateWallLayers();
	virtual void OnConstruction(const FTransform& Transform) override;

	UPROPERTY(VisibleAnywhere, Category="Building|Footprint")
	TObjectPtr<USplineComponent> FootprintSpline;
	UPROPERTY(VisibleAnywhere, Category="Building|Geometry")
	TObjectPtr<UDynamicMeshComponent> BuildingMesh;
	UPROPERTY(VisibleInstanceOnly, Category="Building|Geometry", meta=(Units="cm"))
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
	void SetFootprint(const FBuildingSplineFootprint& Footprint, bool bPreferModularWalls = false);

private:
	friend class ABuildingGenerator;
	friend class UBuildingPipelinePreset;
	friend class UBuildingGenerationPreset;
	UPROPERTY()
	int32 ImportedWallPresetIndex = INDEX_NONE;
	UPROPERTY()
	int32 ImportedNumFloors = 0;
	void ResizeWallLayers(int32 Count);
	UWallComponent& AppendWallLayer();
	static void FillSpline(USplineComponent& Spline, const FBuildingSplineRing& Ring);
};
