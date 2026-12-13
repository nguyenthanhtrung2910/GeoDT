#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "BuildingPipelinePreset.generated.h"

UCLASS(BlueprintType)
class BUILDINGGENERATION_API UBuildingPipelinePreset : public UDataAsset
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Category="Import", meta=(FilePathFilter="osm"))
	FFilePath OSMFile;
	UPROPERTY(EditAnywhere, Category="Import")
	FString LayerName{TEXT("multipolygons")};
	UPROPERTY(EditAnywhere, Category="Import")
	FString AttributeFilter{TEXT("building IS NOT NULL AND building <> 'no'")};
	UPROPERTY(EditAnywhere, Category="Coordinates")
	bool bInvertY = true;
	UPROPERTY(EditAnywhere, Category="Coordinates", meta=(Units="cm"))
	double ElevationCm = 0.0;
	UPROPERTY(EditAnywhere, Category="Placement", meta=(Units="cm", ClampMin="0"))
	double PreviewHeightOffsetCm = 10.0;
	UPROPERTY(EditAnywhere, Category="Placement")
	bool bSkipUncoveredBuildings = true;
};
