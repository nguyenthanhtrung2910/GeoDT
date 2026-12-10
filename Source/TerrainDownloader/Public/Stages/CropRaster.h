#pragma once

#include "Pipeline/TerrainExecution.h"
#include "TerrainSettings.h"

// Copy a rectangular crop with GDALTranslate, retaining the mosaic's CRS and resolution.
class TERRAINDOWNLOADER_API FCropRaster
{
public:
	using FInput = FMosaic;
	using FOutput = FCroppedMosaic;

	explicit FCropRaster(FCropSettings Settings);

	TTerrainResult<FOutput> Execute(const FInput& Input, const FStageContext& Context) const;

private:
	FCropSettings Settings;
};
