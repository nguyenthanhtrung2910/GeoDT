#pragma once
#include "Pipeline/BlockContext.h"
#include "Async/Async.h"
#include "Pipeline/ImagePipelineResult.h"

template<typename TOutput>
class TImagePipeline : public TSharedFromThis<TImagePipeline<TOutput>, ESPMode::ThreadSafe>
{
public:
    using FResult = TImagePipelineResult<TOutput>;
    virtual ~TImagePipeline() = default;
    virtual FResult Run(const FBlockContext& Context) const = 0;

    // AsyncRun requires a pipeline created with MakeShared<..., ESPMode::ThreadSafe>.
    // The job retains it until Run finishes; completion runs on the next game-thread tick.
    void AsyncRun(const FBlockContext& Context, TFunction<void(FResult&)> Completion) const
    {
        const auto Pipeline = this->AsShared();
        check(IsInGameThread());
        Async(EAsyncExecution::ThreadPool, [Pipeline, Context, Completion = MoveTemp(Completion)]() mutable
        {
            auto Result = Context.Cancellation.IsCancellationRequested()
                ? TImagePipelineResult<TOutput>::Cancelled() : Pipeline->Run(Context);
            Async(EAsyncExecution::TaskGraphMainTick,
                [Result = MoveTemp(Result), Cancellation = Context.Cancellation, Completion = MoveTemp(Completion)]() mutable
                {
                    check(IsInGameThread());
                    if (Cancellation.IsCancellationRequested() && Result.GetStatus() == EImagePipelineResultStatus::Success)
                        Result = TImagePipelineResult<TOutput>::Cancelled();
                    if (Completion) Completion(Result);
                });
        });
    }

};

// Map a block's progress into its portion of the pipeline's progress.
TERRAINDOWNLOADER_API FBlockContext MakePipelineBlockContext(const FBlockContext& Context, int32 Index, int32 Count);
