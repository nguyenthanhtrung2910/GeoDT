#pragma once

#include "Pipeline/ImagePipelineBlock.h"
#include "Pipeline/BlockParams.h"

// Inclusive limits within the standard Slippy grid. Tile availability is separate.
struct FTileRange
{
	int32 MinColumn = 0;
	int32 MaxColumn = 0;
	int32 MinRow = 0;
	int32 MaxRow = 0;
};

// Plan tiles on the standard Web Mercator Slippy grid.
class TERRAINDOWNLOADER_API FPlanTiles : public IImagePipelineBlock
{
public:
	using FOutput = TArray<FTile>;
	explicit FPlanTiles(FImagePipeline& InPipeline, FTileParams InParams = {});
	// EPSG:3857 bounds; zoom determines a 2^Zoom by 2^Zoom grid, independent of pixel size.
	// Clips to the Web Mercator world square. Zoom 0..30 fits our int32 tile IDs.
	virtual TImagePipelineResult<void> Execute(const FBlockContext& Context) const override;
	
private:
    FTileParams Params;
	static TImagePipelineResult<FTileRange> CalculateTileRange(const FGeoBounds& ConvertedBounds, int32 Zoom);
	
};
