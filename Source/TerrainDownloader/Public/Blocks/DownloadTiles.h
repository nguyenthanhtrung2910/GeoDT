#pragma once

#include "Pipeline/ImagePipelineBlock.h"
#include "Pipeline/BlockParams.h"

class FTileDownloads;

// Download planned tiles into bounded in-memory buffers with retries and cancellation.
class TERRAINDOWNLOADER_API FDownloadTiles : public IImagePipelineBlock
{
public:
	explicit FDownloadTiles(FImagePipeline& InPipeline, FDownloadParams InSettings = {});
	// Waits for HTTP completion; call from a worker to avoid blocking the editor.
	virtual TImagePipelineResult<void> Execute(const FBlockContext& Context) const override;

private:
    FDownloadParams Settings;
};
