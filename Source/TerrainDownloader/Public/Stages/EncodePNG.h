#pragma once

#include "Pipeline/TerrainExecution.h"
#include "TerrainSettings.h"

// Produce UInt16 heights and optionally save PNG; use the crop's range and zero for NoData.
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
