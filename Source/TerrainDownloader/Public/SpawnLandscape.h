#pragma once

#include "Pipeline/BlockContext.h"
#include "Pipeline/BlockIOs.h"

class ALandscape;
class UWorld;

struct FSpawnLandscapeResult
{
	TWeakObjectPtr<ALandscape> Landscape{};
	FIntPoint Resolution = FIntPoint::ZeroValue;
	// Original elevation range in meters, before UInt16 encoding.
	double MinElevationMeters = 0.0;
	double MaxElevationMeters = 0.0;
};

// Editor/game-thread stage: import UInt16 samples and scale from source CRS units and elevation range.
class TERRAINDOWNLOADER_API FSpawnLandscape
{
public:
	using FInput = FHeightMapResult;
	using FOutput = FSpawnLandscapeResult;

	explicit FSpawnLandscape(UWorld* World, bool bEnabled = true, bool bTrimPadding = false);
	TImagePipelineResult<FOutput> Execute(const FInput& Input, const FBlockContext& Context) const;

private:
	TWeakObjectPtr<UWorld> TargetWorld;
	bool bEnabled;
	bool bTrimPadding;
};
