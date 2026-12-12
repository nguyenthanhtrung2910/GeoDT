#pragma once
#include "Pipeline/BlockContext.h"
#include "Pipeline/BlockIOs.h"

// Decode LERC/JPEG/PNG bytes into each tile's writable MEM raster. No georeferencing.
class TERRAINDOWNLOADER_API FOpenTiles
{
public:
    using FInput = TArray<FTile>;
    using FOutput = void;
    TImagePipelineResult<FOutput> Execute(FInput& Input, const FBlockContext& Context) const;
	
private:
    static TOptional<FImagePipelineError> PopulateRasterDataset(FRasterDataset& Raster, const FTile& Tile,
                                                                const FBlockContext& Context);
};
