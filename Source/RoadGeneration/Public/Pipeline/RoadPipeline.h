#pragma once

#include "CoreMinimal.h"
#include "GDALDataset.h"
#include "ProcessingPipeline.h"
#include "PipelineResult.h"

class OGRLineString;

struct FRoadImportParams
{
	FString FilePath;
	FString LayerName{TEXT("lines")};
	FString AttributeFilter{TEXT("highway IS NOT NULL AND highway <> 'no'")};
	// Required projected CRS. Use the same CRS and origin as the landscape.
	FString TargetCRS;
	// In target CRS units, before conversion to centimeters.
	FVector2D Origin{};
	// North-up rasters normally map increasing northing to decreasing Unreal Y.
	bool bInvertY = true;
	double ElevationCm = 0.0;
};

struct FRoadSplinePath
{
    int64 FeatureId = -1;
    TMap<FString, FString> Attributes;
    // Local centimeter offsets in the landscape CRS; closed paths omit the repeated endpoint.
    TArray<FVector> Points;
    bool bClosedLoop = false;
    // Parallel to Points. Zero means an artificial clipping endpoint or unavailable identity.
    TArray<int64> NodeIds;
    // Populated when multiple source ways form one RoadBuilder road.
    TArray<int64> SourceWayIds;
};

// Synchronous, single-caller pipeline. Owns the open dataset until rerun or destruction.
class ROADGENERATION_API FRoadPipeline : public FProcessingPipeline
{
public:
	virtual ~FRoadPipeline() override;
	virtual TOptional<FPipelineError> Configure(const UDataAsset& Preset) override;
	virtual FResult Run(const FBlockContext& Context) override;

	FGDALDataset Dataset{};
	TOptional<TArray<FRoadSplinePath>> Output{};

	FRoadImportParams Params{};

private:
	// Retain temporary XML while GDAL may still read it lazily.
	FString PreparedOSMPath{};
	TMap<int64, TArray<int64>> SourceWayNodeIds;

	void ClosePreparedDataset();
	TOptional<FPipelineError> PrepareOSM(FString& DatasetPath);
    bool ReadLine(const OGRLineString& Line, double UnitsToCm, FRoadSplinePath& OutData) const;
};
