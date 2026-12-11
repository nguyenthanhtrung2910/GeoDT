#pragma once

#include "Pipeline/BlockContext.h"
#include "Pipeline/BlockParams.h"

// Copy a rectangular crop with GDALTranslate, retaining the mosaic's CRS and resolution.
class TERRAINDOWNLOADER_API FCropRaster
{
public:
	using FInput = FMosaicDataset;
	using FOutput = FRasterDataset;

	explicit FCropRaster(FCropParams Settings);

	TImagePipelineResult<FOutput> Execute(const FInput& Input, const FBlockContext& Context) const;

private:
	FCropParams Settings;
};
