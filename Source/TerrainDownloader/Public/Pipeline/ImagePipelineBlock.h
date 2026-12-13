#pragma once

#include "Pipeline/BlockContext.h"
#include "Pipeline/ImagePipelineResult.h"

class FImagePipeline;

// Blocks borrow their owning pipeline and read/write its named data.
class TERRAINDOWNLOADER_API IImagePipelineBlock
{
public:
    explicit IImagePipelineBlock(FImagePipeline& InPipeline) : Pipeline{InPipeline} {}
    virtual ~IImagePipelineBlock() = default;
    virtual TImagePipelineResult<void> Execute(const FBlockContext& Context) const = 0;

    const FImagePipeline& GetPipeline() const { return Pipeline; }

protected:
    FImagePipeline& Pipeline;
};
