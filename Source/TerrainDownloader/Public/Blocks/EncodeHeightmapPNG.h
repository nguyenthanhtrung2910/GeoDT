#pragma once

#include "Pipeline/ImagePipelineBlock.h"
#include "Pipeline/BlockParams.h"

// Produce UInt16 heights and optionally save PNG; use the crop's range and zero for NoData.
class TERRAINDOWNLOADER_API FEncodeHeightmapPNG : public IImagePipelineBlock
{
public:
	explicit FEncodeHeightmapPNG(FImagePipeline& InPipeline, FPNGParams InSettings = {});
	virtual TImagePipelineResult<void> Execute(const FBlockContext& Context) const override;

private:
    FPNGParams Settings;
};
