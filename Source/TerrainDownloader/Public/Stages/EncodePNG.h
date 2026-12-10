#pragma once

#include "Pipeline/TerrainExecution.h"
#include "TerrainSettings.h"

// Write UInt16 PNG using the cropped raster's valid elevation range; zero is missing data.
class TERRAINDOWNLOADER_API FEncodePNG
{
public:
	using FInput = FCroppedMosaic;
	using FOutput = FPNGResult;

	explicit FEncodePNG(FPNGSettings Settings);

	TTerrainResult<FOutput> Execute(const FInput& Input, const FStageContext& Context) const;

private:
	FPNGSettings Settings;
};
