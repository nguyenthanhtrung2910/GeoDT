#pragma once

#include "Pipeline/ImagePipelineExecution.h"
#include "BlockParams.h"

// Download planned tiles into bounded in-memory buffers with retries and cancellation.
class TERRAINDOWNLOADER_API FDownloadTiles
{
public:
	using FInput = TArray<FTileDescriptor>;
	using FOutput = TArray<FTileBytes>;

	explicit FDownloadTiles(FDownloadParams Settings);

	TFuture<TImagePipelineResult<FOutput>> Execute(FInput Input, const FStageContext& Context) const;

private:
	FDownloadParams Settings;
};
