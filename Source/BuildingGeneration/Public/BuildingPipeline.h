#pragma once

#include "CoreMinimal.h"
#include "VectorDataset.h"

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

struct FBuildingPipelineError
{
	FName Code;
	FString Message;
};

struct FBuildingPipelineResult
{
	// Failure never returns partial footprints. Empty successful imports are valid.
	TArray<FBuildingSplineFootprint> Footprints;
	TOptional<FBuildingPipelineError> Error;
	bool IsSuccess() const { return !Error.IsSet(); }
};

// Synchronous, single-caller pipeline. Owns the open dataset until rerun or destruction.
class BUILDINGGENERATION_API FBuildingPipeline
{
public:
	~FBuildingPipeline();
	FBuildingImportParams Params;
	FVectorDataset Dataset;
	FBuildingPipelineResult Run();

private:
	// Retain temporary XML while GDAL may still read it lazily.
	FString PreparedOSMPath;
	void ClosePreparedDataset();
	TOptional<FBuildingPipelineError> PrepareOSM(FString& DatasetPath);
	bool ReadRing(const OGRLinearRing* Ring, double UnitsToCm, FBuildingSplineRing& Output) const;
	bool ReadPolygon(const OGRPolygon& Polygon, double UnitsToCm, FBuildingSplineFootprint& Output) const;
};
