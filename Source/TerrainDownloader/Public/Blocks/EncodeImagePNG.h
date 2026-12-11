#pragma once

#include "Pipeline/BlockContext.h"
#include "Pipeline/BlockParams.h"

// Save RGB/RGBA imagery without scaling or changing its Byte/UInt16 sample type.
class TERRAINDOWNLOADER_API FEncodeImagePNG
{
public:
	using FInput = FRasterDataset;
	using FOutput = FImageryResult;

	explicit FEncodeImagePNG(FImagePNGParams InSettings);
	TImagePipelineResult<FOutput> Execute(const FInput& Input, const FBlockContext& Context) const;

private:
	FImagePNGParams Settings;
};
