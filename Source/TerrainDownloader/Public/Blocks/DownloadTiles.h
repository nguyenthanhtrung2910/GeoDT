#pragma once

#include "Pipeline/BlockContext.h"
#include "Pipeline/BlockParams.h"

class FTileDownloads;

// Download planned tiles into bounded in-memory buffers with retries and cancellation.
class TERRAINDOWNLOADER_API FDownloadTiles
{
public:
	using FInput = TArray<FTile>;
	using FOutput = void;
	explicit FDownloadTiles(FDownloadParams Settings);
	// Input must remain alive and unmodified until the future is ready, including after cancellation.
	TFuture<TImagePipelineResult<FOutput>> Execute(FInput& Input, const FBlockContext& Context) const;

private:
	FDownloadParams Settings;
};
