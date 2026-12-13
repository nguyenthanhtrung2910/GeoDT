#pragma once

#include "Pipeline/ImagePipelineBlock.h"
#include "Pipeline/BlockParams.h"

// Copy a rectangular crop with GDALTranslate, retaining the mosaic's CRS and resolution.
class TERRAINDOWNLOADER_API FCropRaster : public IImagePipelineBlock
{
public:
	explicit FCropRaster(FImagePipeline& InPipeline, FCropParams InSettings = {});
	virtual TImagePipelineResult<void> Execute(const FBlockContext& Context) const override;

private:
    FCropParams Settings;
};
