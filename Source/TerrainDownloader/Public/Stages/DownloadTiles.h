#pragma once

#include "Pipeline/TerrainExecution.h"
#include "TerrainSettings.h"

// Download planned tiles into bounded in-memory buffers with retries and cancellation.
class TERRAINDOWNLOADER_API FDownloadTiles
{
public:
	using FInput = TArray<FTile>;
	using FOutput = TArray<FTile>;

	explicit FDownloadTiles(FDownloadSettings Settings);

	TFuture<TTerrainResult<FOutput>> Execute(FInput Input, const FStageContext& Context) const;

private:
	FDownloadSettings Settings;
};
