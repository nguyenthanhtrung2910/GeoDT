#pragma once

#include "Pipeline/BlockContext.h"
#include "Pipeline/BlockParams.h"

// Build a virtual mosaic that retains its source datasets rather than copying all pixels.
class TERRAINDOWNLOADER_API FBuildMosaic
{
public:
	using FInput = TArray<FRasterDataset>;
	using FOutput = FMosaicDataset;

	// On success the mosaic retains the source tiles and Input becomes empty.
	// Failure or cancellation leaves Input owning its original datasets.
	explicit FBuildMosaic(FBuildMosaicParams InParams = {});
	TImagePipelineResult<FOutput> Execute(FInput& Input, const FBlockContext& Context) const;
private:
	FBuildMosaicParams Params;
};
