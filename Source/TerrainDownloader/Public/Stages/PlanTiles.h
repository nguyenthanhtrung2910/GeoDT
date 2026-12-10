#pragma once

#include "Pipeline/TerrainExecution.h"
#include "TerrainSettings.h"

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
	using FInput = FGeoBounds;
	using FOutput = TArray<FTile>;

	// Standard Slippy services use EPSG:3857. Returns a converted copy of the input.
	static TTerrainResult<FGeoBounds> ConvertBoundsToServiceCRS(const FGeoBounds& Bounds);

	// EPSG:3857 bounds; zoom determines a 2^Zoom by 2^Zoom grid, independent of pixel size.
	// Clips to the Web Mercator world square. Zoom 0..30 fits our int32 tile IDs.
	static TTerrainResult<FTileRange> CalculateTileRange(const FGeoBounds& ConvertedBounds, int32 Zoom);

	explicit FPlanTiles(FTileSettings Settings);

	TTerrainResult<FOutput> Execute(const FInput& Input, const FStageContext& Context) const;

private:
	FTileSettings Settings;
};
