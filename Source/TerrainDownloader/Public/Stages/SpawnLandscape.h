#pragma once

#include "Pipeline/TerrainExecution.h"
#include "TerrainTypes.h"

class ALandscape;
class UWorld;

struct FSpawnLandscapeResult
{
	TWeakObjectPtr<ALandscape> Landscape{};
	FIntPoint Resolution = FIntPoint::ZeroValue;
	FHeightEncoding Encoding;
};

// Editor/game-thread stage: import UInt16 samples and scale from source CRS units and elevation range.
class TERRAINDOWNLOADER_API FSpawnLandscape
{
public:
	using FInput = FPNGResult;
	using FOutput = FSpawnLandscapeResult;

	explicit FSpawnLandscape(UWorld* World, bool bEnabled = true, bool bTrimPadding = false);
	TTerrainResult<FOutput> Execute(FInput Input, const FStageContext& Context) const;

private:
	TWeakObjectPtr<UWorld> TargetWorld;
	bool bEnabled;
	bool bTrimPadding;
};
