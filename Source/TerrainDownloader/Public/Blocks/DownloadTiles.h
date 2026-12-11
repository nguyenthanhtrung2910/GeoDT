#pragma once

#include "Pipeline/BlockContext.h"
#include "Pipeline/BlockParams.h"

// Download planned tiles into bounded in-memory buffers with retries and cancellation.
class TERRAINDOWNLOADER_API FDownloadTiles
{
public:
	using FInput = TArray<FTileDescriptor>;
	using FOutput = TArray<FTileBytes>;

	explicit FDownloadTiles(FDownloadParams Settings);

	TFuture<TImagePipelineResult<FOutput>> Execute(const FInput& Input, const FBlockContext& Context) const;

private:
	FDownloadParams Settings;
};
