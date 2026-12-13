#pragma once
#include "Pipeline/ImagePipelineBlock.h"
#include "Pipeline/BlockIOs.h"

// Decode LERC/JPEG/PNG bytes into each tile's writable MEM raster. No georeferencing.
class TERRAINDOWNLOADER_API FOpenTiles : public IImagePipelineBlock
{
public:
    explicit FOpenTiles(FImagePipeline& InPipeline);
    virtual TImagePipelineResult<void> Execute(const FBlockContext& Context) const override;
	
private:
    static TOptional<FImagePipelineError> PopulateRasterDataset(FRasterDataset& Raster, const FTile& Tile,
                                                                const FBlockContext& Context);
};
