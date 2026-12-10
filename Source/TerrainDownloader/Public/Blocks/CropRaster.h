#pragma once

#include "Pipeline/ImagePipelineExecution.h"
#include "BlockParams.h"

// Copy a rectangular crop with GDALTranslate, retaining the mosaic's CRS and resolution.
class TERRAINDOWNLOADER_API FCropRaster
{
public:
	using FInput = FMosaicDataset;
	using FOutput = FRasterDataset;

	explicit FCropRaster(FCropParams Settings);

	TImagePipelineResult<FOutput> Execute(const FInput& Input, const FStageContext& Context) const;

private:
	FCropParams Settings;
};
