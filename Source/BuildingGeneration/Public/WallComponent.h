#pragma once

#include "CoreMinimal.h"
#include "Components/SceneComponent.h"
#include "WallGenerationPreset.h"
#include "WallComponent.generated.h"

class USplineComponent;
class UStaticMesh;
class UInstancedStaticMeshComponent;
class UDynamicMeshComponent;

namespace UE::Geometry
{
	class FDynamicMesh3;
}

UCLASS(ClassGroup=(Building), meta=(BlueprintSpawnableComponent))
class BUILDINGGENERATION_API UWallComponent : public USceneComponent
{
	GENERATED_BODY()

public:
	UWallComponent();
	UPROPERTY(EditAnywhere, Category="Wall")
	TObjectPtr<UWallGenerationPreset> Preset;
	// Imported buildings use their resolved total height rather than the preset's per-floor height.
	UPROPERTY()
	double ImportedTotalHeightCm = 0.0;
	FWallGenerationSettings ResolveSettings() const;
	void SetImportedPreset(UWallGenerationPreset& Source, bool bCopyInlinePreset, double TotalHeightCm,
	                       int32 NumFloorsOverride = 0);
	UPROPERTY(EditInstanceOnly, Category="Wall")
	TObjectPtr<USplineComponent> Spline;
	UPROPERTY(VisibleInstanceOnly, Category="Wall", meta=(Units="cm"))
	double BaseHeightOffsetCm = 0.0;
	UPROPERTY(VisibleInstanceOnly, Transient, Category="Wall")
	bool bGenerationSucceeded = false;
	UPROPERTY()
	double WallLengthCm = 0.0;
	UPROPERTY()
	double WallHeightCm = 0.0;
	UPROPERTY()
	int32 NumFloors = 1;
	UPROPERTY()
	TObjectPtr<UStaticMesh> WallMesh;
	UPROPERTY()
	TObjectPtr<UStaticMesh> PostMesh;
	UPROPERTY(VisibleAnywhere, Category="Wall")
	TObjectPtr<UInstancedStaticMeshComponent> PostInstances;
	UPROPERTY()
	TObjectPtr<UStaticMesh> CornerMesh;
	UPROPERTY()
	double CornerMergeDistanceCm = 0.0;
	UPROPERTY()
	bool bDeformCornerMesh = true;
	UPROPERTY()
	double CornerSourceYawDegrees = 0.0;
	UPROPERTY()
	double CornerYawOffsetDegrees = 0.0;
	UPROPERTY(VisibleAnywhere, Category="Wall")
	TObjectPtr<UInstancedStaticMeshComponent> CornerInstances;
	UPROPERTY(VisibleInstanceOnly, Category="Wall")
	TArray<TObjectPtr<UDynamicMeshComponent>> DeformedCornerComponents;
	UPROPERTY(VisibleInstanceOnly, Category="Wall|Floor and Roof")
	TObjectPtr<UDynamicMeshComponent> FloorMesh;
	UPROPERTY(VisibleInstanceOnly, Category="Wall|Floor and Roof")
	TObjectPtr<UDynamicMeshComponent> RoofMesh;
	UPROPERTY()
	TArray<TObjectPtr<UStaticMesh>> FillerMeshes;
	UPROPERTY()
	double FillerGapToleranceCm = 2.0;
	UPROPERTY(VisibleInstanceOnly, Category="Wall")
	TArray<TObjectPtr<UInstancedStaticMeshComponent>> FillerInstances;
	UPROPERTY(VisibleInstanceOnly, Transient, Category="Wall")
	int32 RunCount = 0;
	UPROPERTY(VisibleAnywhere, Category="Wall")
	TObjectPtr<UInstancedStaticMeshComponent> WallInstances;
	UPROPERTY(VisibleInstanceOnly, Category="Wall")
	TArray<TObjectPtr<UInstancedStaticMeshComponent>> WallVariantInstances;
	UPROPERTY(VisibleInstanceOnly, Transient, Category="Wall")
	FString Status;

	UFUNCTION(BlueprintCallable, CallInEditor, Category="Wall")
	void GenerateWall();
	UPROPERTY()
	bool bReverseSplineDirection = false;
	double GetStackHeightCm() const;
	void ClearGeneratedGeometry();
	virtual void OnComponentDestroyed(bool bDestroyingHierarchy) override;
#if WITH_EDITOR
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
#endif

private:
	UPROPERTY()
	int32 ImportedNumFloors = 0;
	bool PlaceWallVariants(const FWallGenerationSettings& Settings, const TArray<FTransform>& Placements);
	bool GenerateFloorAndRoof(const FWallGenerationSettings& Settings);
	UPROPERTY(Instanced)
	TObjectPtr<UWallGenerationPreset> OwnedPreset;
	void StackFloors(TArray<FTransform>& Placements, double FloorHeight, int32 FloorCount) const;
	static void MergeNearbyBends(TArray<FVector>& Points, bool bClosed, double MergeDistance);
	bool PrepareCornerSource(UE::Geometry::FDynamicMesh3& Mesh, const FWallGenerationSettings& Settings);
	bool DeformCorner(UE::Geometry::FDynamicMesh3& Mesh, const FVector& Incoming, const FVector& Outgoing,
	                  const FVector2D& Extensions, FVector2D& ArmLengths, double TargetHeight);
};
