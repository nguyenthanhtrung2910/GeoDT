#pragma once
#include "PipelineContext.h"
#include "PipelineResult.h"

class UDataAsset;

// Owns no application data. Derived pipelines define their state and synchronous stages.
class DATAPROCESSING_API FProcessingPipeline : public TSharedFromThis<FProcessingPipeline, ESPMode::ThreadSafe>
{
public:
    using FResult = TPipelineResult<void>;
    FProcessingPipeline() = default;
    virtual ~FProcessingPipeline() = default;
    FProcessingPipeline(const FProcessingPipeline&) = delete;
    FProcessingPipeline& operator=(const FProcessingPipeline&) = delete;
    FProcessingPipeline(FProcessingPipeline&&) = delete;
    FProcessingPipeline& operator=(FProcessingPipeline&&) = delete;

    // Copies parameters; implementations must reject incompatible asset types.
    virtual TOptional<FPipelineError> Configure(const UDataAsset& Preset) = 0;

    virtual FResult Run(const FBlockContext& Context) = 0;
    // Requires shared ownership. Run executes on the thread pool; completion is next game-thread tick.
    void AsyncRun(const FBlockContext& Context, TFunction<void(FResult&)> Completion);
};
