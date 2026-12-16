#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "WallGenerationPreset.generated.h"

class UStaticMesh;
class UMaterialInterface;

USTRUCT()
struct FWallGenerationSettings
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category="Wall",
		meta=(Units="cm", ClampMin="0", ToolTip=
			"Length of each main wall panel along local X. Zero keeps its original mesh length. Filler and post widths remain unchanged; spline points are preserved."
		))
	double WallLengthCm = 0.0;
	UPROPERTY(EditAnywhere, Category="Wall",
		meta=(Units="cm", ClampMin="0", ToolTip=
			"Target height for wall panels, fillers, posts and corners. Height changes along local Z. Zero keeps each mesh's original height."
		))
	double WallHeightCm = 0.0;
	UPROPERTY(EditAnywhere, Category="Wall",
		meta=(ClampMin="1", ToolTip=
			"Number of stacked copies of the complete wall layer. Floors are offset along local Z by Wall Height Cm, or the wall mesh's native height when Wall Height Cm is zero. Includes walls, fillers, posts and corners."
		))
	int32 NumFloors = 1;
	// Retained only to load existing presets and support the legacy OSM preset.
	UPROPERTY()
	TObjectPtr<UStaticMesh> WallMesh;
	UPROPERTY()
	TArray<TObjectPtr<UStaticMesh>> WallMeshVariants;
	UPROPERTY(EditAnywhere, Category="Wall",
		meta=(ToolTip=
			"Meshes randomly chosen for each wall panel. The first mesh defines native panel length and height when those settings are zero. Other meshes fit the same panel dimensions. Local +X is length and +Z is up."
		))
	TArray<TObjectPtr<UStaticMesh>> WallMeshes;
	UPROPERTY(EditAnywhere, Category="Wall",
		meta=(ToolTip="Seed for repeatable per-panel mesh choices. Change it for a different arrangement."))
	int32 WallMeshRandomSeed = 0;
	UPROPERTY(EditAnywhere, Category="Wall",
		meta=(ToolTip=
			"Optional post between panels and at open endpoints. Its width is reserved before fitting panels and fillers. No posts at corners. Bounds bottom is aligned to the spline."
		))
	TObjectPtr<UStaticMesh> PostMesh;
	UPROPERTY(EditAnywhere, Category="Wall",
		meta=(ToolTip=
			"Source mesh for each corner. Rigid mode places its bottom-center at the bend. Deform mode folds a generated copy of a straight strip onto both wall arms; the source asset is never modified."
		))
	TObjectPtr<UStaticMesh> CornerMesh;
	UPROPERTY(EditAnywhere, Category="Wall",
		meta=(Units="cm", ClampMin="0", ToolTip=
			"Group consecutive nearby bends turning in the same direction into one virtual corner. Limits the whole group's bounds and intersection distance. Zero disables grouping. Original spline points are unchanged."
		))
	double CornerMergeDistanceCm = 0.0;
	UPROPERTY(EditAnywhere, Category="Wall",
		meta=(ToolTip=
			"Generate a Dynamic Mesh copy of the assigned corner strip and fold it around its center to follow both wall arms. Source asset is never modified. The strip runs along local X, with local Y thickness and Z up."
		))
	bool bDeformCornerMesh = true;
	UPROPERTY(EditAnywhere, Category="Wall",
		meta=(Units="deg", EditCondition="bDeformCornerMesh", ToolTip=
			"Rotate source vertices before folding if the strip does not run along local X. Use 0 for ukjsdbjdw_LOD0_TIER2_003."
		))
	double CornerSourceYawDegrees = 0.0;
	UPROPERTY(EditAnywhere, Category="Wall",
		meta=(Units="deg", EditCondition="!bDeformCornerMesh", ToolTip=
			"Rigid corners only: additional yaw to align the corner asset with the corner bisector."))
	double CornerYawOffsetDegrees = 0.0;
	UPROPERTY(EditAnywhere, Category="Wall",
		meta=(ToolTip=
			"Rigid filler panels distributed between both ends of each straight run, with main panels in the middle. Local X bounds define usable length. A single filler stays whole on one side."
		))
	TArray<TObjectPtr<UStaticMesh>> FillerMeshes;
	UPROPERTY(EditAnywhere, Category="Wall",
		meta=(Units="cm", ClampMin="0", ToolTip=
			"Allow this much additional unfilled length per run to prefer fewer filler panels. Zero strictly maximizes coverage."
		))
	double FillerGapToleranceCm = 2.0;
	UPROPERTY(EditAnywhere, Category="Wall",
		meta=(ToolTip="Generate this wall layer in the opposite direction along its spline."))
	bool bReverseSplineDirection = false;
	UPROPERTY(EditAnywhere, Category="Floor and Roof", meta=(ToolTip="Generate a flat floor for a closed wall spline."))
	bool bGenerateFloor = true;
	UPROPERTY(EditAnywhere, Category="Floor and Roof",
		meta=(ToolTip="Generate a flat roof at the top of the complete wall stack."))
	bool bGenerateRoof = true;
	UPROPERTY(EditAnywhere, Category="Floor and Roof",
		meta=(Units="cm", EditCondition="bGenerateRoof", ToolTip=
			"Vertical offset from the wall stack's top. Positive raises the roof; negative lowers it. Does not change wall or building height."
		))
	double RoofOffsetCm = 0.0;
	UPROPERTY(EditAnywhere, Category="Floor and Roof", meta=(EditCondition="bGenerateFloor"))
	TObjectPtr<UMaterialInterface> FloorMaterial;
	UPROPERTY(EditAnywhere, Category="Floor and Roof", meta=(EditCondition="bGenerateRoof"))
	TObjectPtr<UMaterialInterface> RoofMaterial;
};

UCLASS(BlueprintType, EditInlineNew)
class BUILDINGGENERATION_API UWallGenerationPreset : public UDataAsset
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Category="Wall", meta=(ShowOnlyInnerProperties))
	FWallGenerationSettings Settings;
	virtual void PostLoad() override;
#if WITH_EDITOR
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
#endif
};
