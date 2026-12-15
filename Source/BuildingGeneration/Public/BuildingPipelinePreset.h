#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "Engine/DataTable.h"
#include "BuildingPipelinePreset.generated.h"

UCLASS(BlueprintType)
class BUILDINGGENERATION_API UBuildingPipelinePreset : public UDataAsset
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Category="Generation")
	bool bUseSplineArchitect = false;
	UPROPERTY(EditAnywhere, Category="Generation", meta=(EditCondition="bUseSplineArchitect", EditConditionHides, RowType="/Script/SplineArchitect.BuildingPreset"))
	FDataTableRowHandle SplineArchitectBuildingPreset;

	UPROPERTY(EditAnywhere, Category="Height", meta=(Units="cm", ClampMin="1"))
	double DefaultBuildingHeightCm = 300.0;
	UPROPERTY(EditAnywhere, Category="Height", meta=(Units="cm", ClampMin="1"))
	double FloorHeightCm = 300.0;

	double ResolveBuildingHeightCm(const TMap<FString, FString>& Attributes) const;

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

private:
	static TOptional<double> ParseHeightCm(const FString& Text);
};
