#pragma once

#include "Pipeline/ImagePipelineExecution.h"
#include "BlockParams.h"

// Produce UInt16 heights and optionally save PNG; use the crop's range and zero for NoData.
class TERRAINDOWNLOADER_API FEncodePNG
{
public:
	using FInput = FRasterDataset;
	using FOutput = FPNGResult;

	explicit FEncodePNG(FPNGParams Settings);

	TImagePipelineResult<FOutput> Execute(const FInput& Input, const FStageContext& Context) const;

private:
	FPNGParams Settings;
};
