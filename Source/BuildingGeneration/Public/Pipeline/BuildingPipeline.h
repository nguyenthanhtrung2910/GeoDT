#pragma once

#include "CoreMinimal.h"
#include "VectorDataset.h"
#include "ProcessingPipeline.h"
#include "PipelineResult.h"

class OGRLinearRing;
class OGRPolygon;

struct FBuildingImportParams
{
	FString FilePath;
	FString LayerName{TEXT("multipolygons")};
	FString AttributeFilter{TEXT("building IS NOT NULL AND building <> 'no'")};
	// Required projected CRS. Use the same CRS and origin as the landscape.
	FString TargetCRS;
	// In target CRS units, before conversion to centimeters.
	FVector2D Origin{};
	// North-up rasters normally map increasing northing to decreasing Unreal Y.
	bool bInvertY = true;
	double ElevationCm = 0.0;
};

struct FBuildingSplineRing
{
	// Local centimeter coordinates; the closing point is not repeated.
	// Create a closed spline with Linear point interpolation from these points.
	TArray<FVector> Points;
};

struct FBuildingSplineFootprint
{
	// Multipolygon parts share their source feature's ID and attributes.
	int64 FeatureId = -1;
	TMap<FString, FString> Attributes;
	FBuildingSplineRing Exterior;
	TArray<FBuildingSplineRing> Interiors;
};

// Synchronous, single-caller pipeline. Owns the open dataset until rerun or destruction.
class BUILDINGGENERATION_API FBuildingPipeline : public FProcessingPipeline
{
public:
	virtual ~FBuildingPipeline() override;
	virtual TOptional<FPipelineError> Configure(const UDataAsset& Preset) override;
	virtual FResult Run(const FBlockContext& Context) override;

	FVectorDataset Dataset{};
	TOptional<TArray<FBuildingSplineFootprint>> Output{};

	FBuildingImportParams Params{};

private:
	// Retain temporary XML while GDAL may still read it lazily.
	FString PreparedOSMPath{};

	void ClosePreparedDataset();
	TOptional<FPipelineError> PrepareOSM(FString& DatasetPath);
	bool ReadRing(const OGRLinearRing* Ring, double UnitsToCm, FBuildingSplineRing& OutData) const;
	bool ReadPolygon(const OGRPolygon& Polygon, double UnitsToCm, FBuildingSplineFootprint& OutData) const;
};
