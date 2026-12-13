#pragma once

#include "Pipeline/ImagePipelineBlock.h"
#include "Pipeline/BlockParams.h"

// Save RGB/RGBA imagery without scaling or changing its Byte/UInt16 sample type.
class TERRAINDOWNLOADER_API FEncodeImagePNG : public IImagePipelineBlock
{
public:
	explicit FEncodeImagePNG(FImagePipeline& InPipeline, FImagePNGParams InSettings = {});
	virtual TImagePipelineResult<void> Execute(const FBlockContext& Context) const override;

private:
    FImagePNGParams Settings;
};
