#pragma once

#include "Pipeline/BlockContext.h"
#include "Pipeline/BlockParams.h"

// Auto-detect LERC, JPEG or PNG and copy into writable MEM datasets georeferenced from tile IDs.
class TERRAINDOWNLOADER_API FOpenTiles
{
public:
	using FInput = TArray<FTileBytes>;
	using FOutput = TArray<FRasterDataset>;

	explicit FOpenTiles(FOpenTilesParams InParams = {});
	TImagePipelineResult<FOutput> Execute(const FInput& Input, const FBlockContext& Context) const;

private:
	FOpenTilesParams Params;

	// An unset optional means success; otherwise it contains the operation's error.
	static TOptional<FImagePipelineError> FillDataset(FRasterDataset& Tile, const FTileBytes& Bytes, const FBlockContext& Context);
	static TOptional<FImagePipelineError> FillBounds(FGeoBounds& Bounds, const FElevationTileId& Id, double& Span);
};
