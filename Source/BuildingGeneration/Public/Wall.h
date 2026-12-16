#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Wall.generated.h"

class USplineComponent;
class UWallComponent;
class UStaticMesh;
class UInstancedStaticMeshComponent;
class UDynamicMeshComponent;

UCLASS()
class BUILDINGGENERATION_API AWall : public AActor
{
	GENERATED_BODY()
public:
	AWall();
	UPROPERTY(VisibleAnywhere, Category="Wall")
	TObjectPtr<USplineComponent> Spline;
	UPROPERTY(VisibleAnywhere, Category="Wall")
	TObjectPtr<UWallComponent> WallComponent;
	UFUNCTION(BlueprintCallable, CallInEditor, Category="Wall")
	void GenerateWall();
	UFUNCTION(CallInEditor, Category="Wall")
	void ReverseSplineDirection();
	virtual void OnConstruction(const FTransform& Transform) override;
	virtual void PostLoad() override;

private:
	void RemoveLegacyGeometry();

	// Retain serialized settings from walls saved before generation moved to UWallComponent.
	UPROPERTY()
	bool bLegacySettingsMigrated = false;
	UPROPERTY()
	TObjectPtr<UStaticMesh> WallMesh_DEPRECATED;
	UPROPERTY()
	TObjectPtr<UStaticMesh> PostMesh_DEPRECATED;
	UPROPERTY()
	TObjectPtr<UStaticMesh> CornerMesh_DEPRECATED;
	UPROPERTY()
	TArray<TObjectPtr<UStaticMesh>> FillerMeshes_DEPRECATED;
	UPROPERTY()
	double WallLengthCm_DEPRECATED = 0.0;
	UPROPERTY()
	double WallHeightCm_DEPRECATED = 0.0;
	UPROPERTY()
	int32 NumFloors_DEPRECATED = 1;
	UPROPERTY()
	double CornerMergeDistanceCm_DEPRECATED = 0.0;
	UPROPERTY()
	bool bDeformCornerMesh_DEPRECATED = false;
	UPROPERTY()
	double CornerSourceYawDegrees_DEPRECATED = 0.0;
	UPROPERTY()
	double CornerYawOffsetDegrees_DEPRECATED = 0.0;
	UPROPERTY()
	double FillerGapToleranceCm_DEPRECATED = 2.0;
	UPROPERTY()
	TObjectPtr<UInstancedStaticMeshComponent> WallInstances_DEPRECATED;
	UPROPERTY()
	TObjectPtr<UInstancedStaticMeshComponent> PostInstances_DEPRECATED;
	UPROPERTY()
	TObjectPtr<UInstancedStaticMeshComponent> CornerInstances_DEPRECATED;
	UPROPERTY()
	TArray<TObjectPtr<UInstancedStaticMeshComponent>> FillerInstances_DEPRECATED;
	UPROPERTY()
	TArray<TObjectPtr<UDynamicMeshComponent>> DeformedCornerComponents_DEPRECATED;
};
