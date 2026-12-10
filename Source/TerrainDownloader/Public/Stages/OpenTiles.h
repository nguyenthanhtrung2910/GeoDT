#pragma once

#include "Pipeline/TerrainExecution.h"
#include "TerrainSettings.h"

// Decode LERC bytes into writable MEM datasets and georeference the elevation sample grids from tile IDs.
class TERRAINDOWNLOADER_API FOpenTiles
{
public:
	using FInput = TArray<FTile>;
	using FOutput = TArray<FTile>;

	static TTerrainResult<FOutput> Execute(FInput Input, const FStageContext& Context);

private:
	// An unset optional means success; otherwise it contains the operation's error.
	static TOptional<FTerrainError> FillDataset(FTile& Tile, const FStageContext& Context);
	static TOptional<FTerrainError> FillBounds(FTile& Tile);
	static TOptional<FTerrainError> AddGeoreference(FTile& Tile);
};
