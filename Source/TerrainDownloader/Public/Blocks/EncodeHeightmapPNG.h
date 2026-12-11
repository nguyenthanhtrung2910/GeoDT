#pragma once

#include "Pipeline/BlockContext.h"
#include "Pipeline/BlockParams.h"

// Produce UInt16 heights and optionally save PNG; use the crop's range and zero for NoData.
class TERRAINDOWNLOADER_API FEncodeHeightmapPNG
{
public:
	using FInput = FRasterDataset;
	using FOutput = FHeightMapResult;

	explicit FEncodeHeightmapPNG(FPNGParams Settings);

	TImagePipelineResult<FOutput> Execute(const FInput& Input, const FBlockContext& Context) const;

private:
	FPNGParams Settings;
};
