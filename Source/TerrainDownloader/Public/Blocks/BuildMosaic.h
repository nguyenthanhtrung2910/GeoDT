#pragma once

#include "Pipeline/BlockContext.h"
#include "Pipeline/BlockParams.h"

// Build a virtual mosaic borrowing source datasets without copying or transferring ownership.
class TERRAINDOWNLOADER_API FBuildMosaic
{
public:
	using FInput = TArray<FTile>;
	using FOutput = FRasterDataset;

	// Caller must keep every source dataset alive until the returned VRT is closed.
	explicit FBuildMosaic(FBuildMosaicParams InParams = {});
	TImagePipelineResult<FOutput> Execute(const FInput& Input, const FBlockContext& Context) const;
private:
	FBuildMosaicParams Params;
};
