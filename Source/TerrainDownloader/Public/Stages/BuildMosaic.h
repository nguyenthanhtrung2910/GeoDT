#pragma once

#include "Pipeline/TerrainExecution.h"
#include "TerrainSettings.h"

// Build a virtual mosaic that retains its source datasets rather than copying all pixels.
class TERRAINDOWNLOADER_API FBuildMosaic
{
public:
	using FInput = TArray<FTile>;
	using FOutput = FMosaic;

	static TTerrainResult<FOutput> Execute(FInput Input, const FStageContext& Context);
};
