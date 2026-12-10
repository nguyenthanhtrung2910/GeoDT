#pragma once

#include "Blocks/BlockContext.h"
#include "Blocks/BlockParams.h"

// Build a virtual mosaic that retains its source datasets rather than copying all pixels.
class TERRAINDOWNLOADER_API FBuildMosaic
{
public:
	using FInput = TArray<FRasterDataset>;
	using FOutput = FMosaicDataset;

	static TImagePipelineResult<FOutput> Execute(FInput Input, const FBlockContext& Context);
};
