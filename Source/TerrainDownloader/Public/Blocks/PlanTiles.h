#pragma once

#include "Pipeline/BlockContext.h"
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
class TERRAINDOWNLOADER_API FPlanTiles
{
public:
	using FOutput = TArray<FTileDescriptor>;

	explicit FPlanTiles(FTileParams Params);
	
	// EPSG:3857 bounds; zoom determines a 2^Zoom by 2^Zoom grid, independent of pixel size.
	// Clips to the Web Mercator world square. Zoom 0..30 fits our int32 tile IDs.
	static TImagePipelineResult<FTileRange> CalculateTileRange(const FGeoBounds& ConvertedBounds, int32 Zoom);

	TImagePipelineResult<FOutput> Execute(const FBlockContext& Context) const;

private:
	FTileParams Params;
};
