#pragma once

#include "CoreMinimal.h"
#include "Components/SceneComponent.h"
#include "WallComponent.generated.h"

class USplineComponent;
class UStaticMesh;
class UInstancedStaticMeshComponent;
class UDynamicMeshComponent;
namespace UE::Geometry { class FDynamicMesh3; }

UCLASS(ClassGroup=(Building), meta=(BlueprintSpawnableComponent))
class BUILDINGGENERATION_API UWallComponent : public USceneComponent
{
	GENERATED_BODY()

public:
	UWallComponent();
	UPROPERTY(EditInstanceOnly, Category="Wall")
	TObjectPtr<USplineComponent> Spline;
	UPROPERTY(VisibleInstanceOnly, Category="Wall", meta=(Units="cm"))
	double BaseHeightOffsetCm = 0.0;
	UPROPERTY(VisibleInstanceOnly, Transient, Category="Wall")
	bool bGenerationSucceeded = false;
	UPROPERTY(EditAnywhere, Category="Wall", meta=(Units="cm", ClampMin="0", ToolTip="Length of each main wall panel along local X. Zero keeps its original mesh length. Filler and post widths remain unchanged; spline points are preserved."))
	double WallLengthCm = 0.0;
	UPROPERTY(EditAnywhere, Category="Wall", meta=(Units="cm", ClampMin="0", ToolTip="Target local mesh height for panels, fillers and posts. Only mesh Z is scaled. Zero keeps each mesh's original height."))
	double WallHeightCm = 0.0;
	UPROPERTY(EditAnywhere, Category="Wall", meta=(ClampMin="1", ToolTip="Number of stacked copies of the complete wall layer. Floors are offset along local Z by Wall Height Cm, or the wall mesh's native height when Wall Height Cm is zero. Includes walls, fillers, posts and corners."))
	int32 NumFloors = 1;
	UPROPERTY(EditAnywhere, Category="Wall",
		meta=(ToolTip=
			"Rigid panel mesh: +X is length and +Z is up. Mesh bounds define panel length and bottom alignment."))
	TObjectPtr<UStaticMesh> WallMesh;
	UPROPERTY(EditAnywhere, Category="Wall", meta=(ToolTip="Optional post between panels and at open endpoints. Its width is reserved before fitting panels and fillers. No posts at corners. Bounds bottom is aligned to the spline."))
	TObjectPtr<UStaticMesh> PostMesh;
	UPROPERTY(VisibleAnywhere, Category="Wall")
	TObjectPtr<UInstancedStaticMeshComponent> PostInstances;
	UPROPERTY(EditAnywhere, Category="Wall", meta=(ToolTip="Source mesh for each corner. Rigid mode places its bottom-center at the bend. Deform mode folds a generated copy of a straight strip onto both wall arms; the source asset is never modified."))
	TObjectPtr<UStaticMesh> CornerMesh;
	UPROPERTY(EditAnywhere, Category="Wall", meta=(Units="cm", ClampMin="0", ToolTip="Group consecutive nearby bends turning in the same direction into one virtual corner. Limits the whole group's bounds and intersection distance. Zero disables grouping. Original spline points are unchanged."))
	double CornerMergeDistanceCm = 0.0;
	UPROPERTY(EditAnywhere, Category="Wall", meta=(ToolTip="Generate a Dynamic Mesh copy of the assigned corner strip and fold it around its center to follow both wall arms. Source asset is never modified. The strip runs along local X, with local Y thickness and Z up."))
	bool bDeformCornerMesh = true;
	UPROPERTY(EditAnywhere, Category="Wall", meta=(Units="deg", EditCondition="bDeformCornerMesh", ToolTip="Rotate source vertices before folding if the strip does not run along local X. Use 0 for ukjsdbjdw_LOD0_TIER2_003."))
	double CornerSourceYawDegrees = 0.0;
	UPROPERTY(EditAnywhere, Category="Wall", meta=(Units="deg", EditCondition="!bDeformCornerMesh", ToolTip="Rigid corners only: additional yaw to align the corner asset with the corner bisector."))
	double CornerYawOffsetDegrees = 0.0;
	UPROPERTY(VisibleAnywhere, Category="Wall")
	TObjectPtr<UInstancedStaticMeshComponent> CornerInstances;
	UPROPERTY(VisibleInstanceOnly, Category="Wall")
	TArray<TObjectPtr<UDynamicMeshComponent>> DeformedCornerComponents;
	UPROPERTY(EditAnywhere, Category="Wall", meta=(ToolTip="Rigid filler panels distributed between both ends of each straight run, with main panels in the middle. Local X bounds define usable length. A single filler stays whole on one side."))
	TArray<TObjectPtr<UStaticMesh>> FillerMeshes;
	UPROPERTY(EditAnywhere, Category="Wall", meta=(Units="cm", ClampMin="0", ToolTip="Allow this much additional unfilled length per run to prefer fewer filler panels. Zero strictly maximizes coverage."))
	double FillerGapToleranceCm = 2.0;
	UPROPERTY(VisibleInstanceOnly, Category="Wall")
	TArray<TObjectPtr<UInstancedStaticMeshComponent>> FillerInstances;
	UPROPERTY(VisibleInstanceOnly, Transient, Category="Wall")
	int32 RunCount = 0;
	UPROPERTY(VisibleAnywhere, Category="Wall")
	TObjectPtr<UInstancedStaticMeshComponent> WallInstances;
	UPROPERTY(VisibleInstanceOnly, Transient, Category="Wall")
	FString Status;

	UFUNCTION(BlueprintCallable, CallInEditor, Category="Wall")
	void GenerateWall();
	UFUNCTION(CallInEditor, Category="Wall", meta=(ToolTip="Reverse spline traversal and regenerate the wall to face the opposite side."))
	void ReverseSplineDirection();
	double GetStackHeightCm() const;
	void ClearGeneratedGeometry();
	virtual void OnComponentDestroyed(bool bDestroyingHierarchy) override;
#if WITH_EDITOR
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
#endif

private:
	void StackFloors(TArray<FTransform>& Placements, double FloorHeight) const;
	void MergeNearbyBends(TArray<FVector>& Points, bool bClosed) const;
	bool PrepareCornerSource(UE::Geometry::FDynamicMesh3& Mesh);
	bool DeformCorner(UE::Geometry::FDynamicMesh3& Mesh, const FVector& Incoming, const FVector& Outgoing, const FVector2D& Extensions, FVector2D& ArmLengths);
};
