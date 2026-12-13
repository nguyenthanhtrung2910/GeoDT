#pragma once

#include "Pipeline/ImagePipelineBlock.h"
#include "Pipeline/BlockParams.h"

// Build a virtual mosaic borrowing source datasets without copying or transferring ownership.
class TERRAINDOWNLOADER_API FBuildMosaic : public IImagePipelineBlock
{
public:
	// The pipeline keeps source tiles alive until its mosaic closes.
	explicit FBuildMosaic(FImagePipeline& InPipeline, FBuildMosaicParams InParams = {});
	virtual TImagePipelineResult<void> Execute(const FBlockContext& Context) const override;

private:
	FBuildMosaicParams Params;
};
