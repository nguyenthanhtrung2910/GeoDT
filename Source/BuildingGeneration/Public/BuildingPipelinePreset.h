#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "BuildingPipelinePreset.generated.h"

class UStaticMesh;
class UWallComponent;
class UWallGenerationPreset;
class ABuilding;

USTRUCT()
struct FBuildingWallLayerPreset
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category="Wall Layer", meta=(ToolTip="An existing Wall Generation Preset asset."))
	TObjectPtr<UWallGenerationPreset> Preset;
	UPROPERTY(EditAnywhere, Instanced, Category="Wall Layer",
		meta=(ToolTip=
			"Create a preset owned by this building preset. An inline preset takes precedence over the asset reference."
		))
	TObjectPtr<UWallGenerationPreset> InlinePreset;
};

UCLASS(BlueprintType)
class BUILDINGGENERATION_API UBuildingPipelinePreset : public UDataAsset
{
	GENERATED_BODY()

public:
	// Retain saved height defaults for the solid building fallback.
	UPROPERTY()
	double DefaultBuildingHeightCm = 300.0;
	UPROPERTY()
	double FloorHeightCm = 300.0;

	double ResolveBuildingHeightCm(const TMap<FString, FString>& Attributes) const;
	static int32 ResolveNumFloors(const TMap<FString, FString>& Attributes, double WallFloorHeightCm,
	                              int32 DefaultNumFloors);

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

	// Retain wall layer data serialized by earlier pipeline presets.
	UPROPERTY()
	TArray<FBuildingWallLayerPreset> WallLayers;

	bool HasModularWalls() const;
	void ConfigureWallLayers(ABuilding& Building) const;

private:
	UPROPERTY()
	TObjectPtr<UWallGenerationPreset> WallPreset;
	void ConfigureLegacyWallLayer(UWallComponent& Layer, double BuildingHeightCm) const;
	// Keep serialized settings for building presets saved before WallPreset was introduced.
	UPROPERTY()
	TObjectPtr<UStaticMesh> WallMesh;
	UPROPERTY()
	TObjectPtr<UStaticMesh> PostMesh;
	UPROPERTY()
	TObjectPtr<UStaticMesh> CornerMesh;
	UPROPERTY()
	TArray<TObjectPtr<UStaticMesh>> FillerMeshes;
	UPROPERTY()
	double WallLengthCm = 0.0;
	UPROPERTY()
	int32 NumFloors = 1;
	UPROPERTY()
	double FillerGapToleranceCm = 2.0;
	UPROPERTY()
	double CornerMergeDistanceCm = 0.0;
	UPROPERTY()
	bool bDeformCornerMesh = true;
	UPROPERTY()
	double CornerSourceYawDegrees = 0.0;
	UPROPERTY()
	double CornerYawOffsetDegrees = 0.0;

	static TOptional<double> ParseHeightCm(const FString& Text);
	static TOptional<double> ReadBuildingLevels(const TMap<FString, FString>& Attributes);
};
