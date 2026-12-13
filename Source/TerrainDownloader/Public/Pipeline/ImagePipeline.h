#pragma once
#include "Pipeline/BlockContext.h"
#include "Async/Async.h"
#include "Pipeline/ImagePipelineResult.h"
#include "Pipeline/BlockIOs.h"

class IImagePipelineBlock;
class UImagePipelinePreset;

// Owns named inputs, outputs and the blocks configured for a run.
class TERRAINDOWNLOADER_API FImagePipeline : public TSharedFromThis<FImagePipeline, ESPMode::ThreadSafe>
{
public:
    using FResult = TImagePipelineResult<void>;
    FImagePipeline();
    ~FImagePipeline();
    FImagePipeline(const FImagePipeline&) = delete;
    FImagePipeline& operator=(const FImagePipeline&) = delete;
    FImagePipeline(FImagePipeline&&) = delete;
    FImagePipeline& operator=(FImagePipeline&&) = delete;

    // Declaration order ensures cropped/mosaic datasets close before borrowed tiles.
    TArray<FTile> Tiles;
    FRasterDataset Mosaic;
    FRasterDataset Cropped;
    TOptional<FHeightMapResult> Heightmap;
    TOptional<FImageryResult> Imagery;

    void Configure(const UImagePipelinePreset& Preset, bool bImagery);
    void Add(TUniquePtr<IImagePipelineBlock> Block);
    FResult Run(const FBlockContext& Context);
    void AsyncRun(const FBlockContext& Context, TFunction<void(FResult&)> Completion);

private:
    // Blocks are destroyed first, while all data they reference is still alive.
    TArray<TUniquePtr<IImagePipelineBlock>> Blocks;
};

// Map a block's progress into its portion of the pipeline's progress.
TERRAINDOWNLOADER_API FBlockContext MakePipelineBlockContext(const FBlockContext& Context, int32 Index, int32 Count);
