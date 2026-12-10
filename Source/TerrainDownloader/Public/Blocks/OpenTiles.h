#pragma once

#include "Blocks/BlockContext.h"
#include "Blocks/BlockParams.h"

// Decode LERC bytes into writable MEM datasets and georeference the elevation sample grids from tile IDs.
class TERRAINDOWNLOADER_API FOpenTiles
{
public:
	using FInput = TArray<FTileBytes>;
	using FOutput = TArray<FRasterDataset>;

	static TImagePipelineResult<FOutput> Execute(FInput Input, const FBlockContext& Context);

private:
	// An unset optional means success; otherwise it contains the operation's error.
	static TOptional<FImagePipelineError> FillDataset(FRasterDataset& Tile, FTileBytes& Bytes, const FBlockContext& Context);
	static TOptional<FImagePipelineError> FillBounds(FRasterDataset& Tile, const FElevationTileId& Id);
};
