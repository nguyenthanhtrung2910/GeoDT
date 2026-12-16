#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "BuildingPipelinePreset.generated.h"

class UStaticMesh;
class UWallComponent;

UCLASS(BlueprintType)
class BUILDINGGENERATION_API UBuildingPipelinePreset : public UDataAsset
{
	GENERATED_BODY()

public:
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

	UPROPERTY(EditAnywhere, Category="Modular Walls", meta=(ToolTip="Assign a panel mesh to generate modular walls from the footprint. Leave empty to generate the solid building mesh."))
	TObjectPtr<UStaticMesh> WallMesh;
	UPROPERTY(EditAnywhere, Category="Modular Walls")
	TObjectPtr<UStaticMesh> PostMesh;
	UPROPERTY(EditAnywhere, Category="Modular Walls")
	TObjectPtr<UStaticMesh> CornerMesh;
	UPROPERTY(EditAnywhere, Category="Modular Walls")
	TArray<TObjectPtr<UStaticMesh>> FillerMeshes;
	UPROPERTY(EditAnywhere, Category="Modular Walls", meta=(Units="cm", ClampMin="0", ToolTip="Length of each wall panel. Zero uses the mesh length."))
	double WallLengthCm = 0.0;
	UPROPERTY(EditAnywhere, Category="Modular Walls", meta=(ClampMin="1", ToolTip="Number of modular floors. The resolved building height is divided evenly across them."))
	int32 NumFloors = 1;
	UPROPERTY(EditAnywhere, Category="Modular Walls", meta=(Units="cm", ClampMin="0"))
	double FillerGapToleranceCm = 2.0;
	UPROPERTY(EditAnywhere, Category="Modular Walls", meta=(Units="cm", ClampMin="0"))
	double CornerMergeDistanceCm = 0.0;
	UPROPERTY(EditAnywhere, Category="Modular Walls")
	bool bDeformCornerMesh = true;
	UPROPERTY(EditAnywhere, Category="Modular Walls", meta=(Units="deg", EditCondition="bDeformCornerMesh"))
	double CornerSourceYawDegrees = 0.0;
	UPROPERTY(EditAnywhere, Category="Modular Walls", meta=(Units="deg", EditCondition="!bDeformCornerMesh"))
	double CornerYawOffsetDegrees = 0.0;

	void ConfigureWallLayer(UWallComponent& Layer, double BuildingHeightCm) const;

private:
	static TOptional<double> ParseHeightCm(const FString& Text);
};
