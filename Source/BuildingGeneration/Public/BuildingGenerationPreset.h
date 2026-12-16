#pragma once

#include "CoreMinimal.h"
#include "BuildingPipelinePreset.h"
#include "BuildingGenerationPreset.generated.h"

class ABuilding;

// Geometry settings independent of the OSM import pipeline.
UCLASS(BlueprintType)
class BUILDINGGENERATION_API UBuildingGenerationPreset : public UDataAsset
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Category="Modular Walls",
		meta=(ToolTip=
			"Wall layers ordered from bottom to top. Each layer retains its configured floor height and floor count; building height is their sum."
		))
	TArray<FBuildingWallLayerPreset> WallLayers;

	bool HasModularWalls() const;
	UWallGenerationPreset* GetWallPreset(int32 Index) const;
	double GetWallFloorHeightCm(int32 Index) const;
	void ConfigureWallLayers(ABuilding& Building) const;
};
