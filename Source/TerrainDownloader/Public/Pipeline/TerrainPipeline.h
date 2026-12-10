#pragma once

#include "Pipeline/TerrainExecution.h"
#include "Async/Async.h"
#include "Async/InheritedContext.h"
#include <tuple>
#include <type_traits>

// Types remain explicit throughout the chain; only scheduling is shared.
template <typename TInput, typename TOutput, typename... TStages>
class TTerrainPipeline
{
    template <typename, typename, typename...> friend class TTerrainPipeline;
    using FStages = std::tuple<TStages...>;
    using FRun = TTerrainPipelineRun<TOutput>;
    using FRunState = typename FRun::FState;

    struct FExecution : TSharedFromThis<FExecution, ESPMode::ThreadSafe>
    {
        TOptional<FStages> Stages;
        TArray<EStageExecutor> Executors;
        FTerrainExecutionOptions Options;
        TSharedRef<FRunState, ESPMode::ThreadSafe> Run;

        FExecution(FStages InStages, TArray<EStageExecutor> InExecutors,
            FTerrainExecutionOptions InOptions, TSharedRef<FRunState, ESPMode::ThreadSafe> InRun)
            : Stages(MoveTemp(InStages)), Executors(MoveTemp(InExecutors)),
              Options(MoveTemp(InOptions)), Run(InRun) {}

        void Finish(TTerrainResult<TOutput> Result)
        {
            // Release owned blocks before notifying callers. Successful output owns its dependencies.
            Stages.Reset();
            Run->Promise.SetValue(MoveTemp(Result));
        }

        template <size_t Index, typename TValue>
        void Advance(TTerrainResult<TValue> Result)
        {
            // Preserve a stage error even when cancellation races with its completion.
            if (Result.GetStatus() == ETerrainResultStatus::Failure)
            {
                Finish(TTerrainResult<TOutput>::Failure(Result.GetError()));
            }
            else if (Result.GetStatus() == ETerrainResultStatus::Cancelled
                || Run->Cancellation.GetToken().IsCancellationRequested())
            {
                Finish(TTerrainResult<TOutput>::Cancelled());
            }
            else
            {
                Schedule<Index>(Result.TakeOutput());
            }
        }

        template <size_t Index, typename TValue>
        void Schedule(TValue Value)
        {
            if (Run->Cancellation.GetToken().IsCancellationRequested())
            {
                Finish(TTerrainResult<TOutput>::Cancelled());
                return;
            }

            if constexpr (Index == sizeof...(TStages))
            {
                Finish(TTerrainResult<TOutput>::Success(MoveTemp(Value)));
            }
            else
            {
                auto Self = this->AsShared();
                // Raw thread-pool work does not inherit TaskGraph context automatically.
                UE::FInheritedContextBase InheritedContext;
                InheritedContext.CaptureInheritedContext();
                auto Work = [Self, Value = MoveTemp(Value), InheritedContext = MoveTemp(InheritedContext)]() mutable
                {
                    const auto InheritedScope = InheritedContext.RestoreInheritedContext();
                    if (Self->Run->Cancellation.GetToken().IsCancellationRequested())
                    {
                        Self->Finish(TTerrainResult<TOutput>::Cancelled());
                        return;
                    }

                    using FStage = std::tuple_element_t<Index, FStages>;
                    using FStageOutput = typename FStage::FOutput;
                    const FStageContext Context{
                        Self->Run->Cancellation.GetToken(),
                        FStageProgressReporter(Self->Options.OnProgress, Index, sizeof...(TStages))
                    };
                    auto Result = std::get<Index>(Self->Stages.GetValue()).Execute(MoveTemp(Value), Context);
                    using FReturn = decltype(Result);
                    if constexpr (std::is_same_v<FReturn, TTerrainResult<FStageOutput>>)
                    {
                        Self->template Advance<Index + 1>(MoveTemp(Result));
                    }
                    else
                    {
                        static_assert(std::is_same_v<FReturn, TFuture<TTerrainResult<FStageOutput>>>,
                            "Execute must return TTerrainResult<FOutput> or TFuture<TTerrainResult<FOutput>>");
                        if (!Result.IsValid())
                        {
                            Self->Finish(TTerrainResult<TOutput>::Failure(
                                {TEXT("InvalidFuture"), TEXT("Stage returned an invalid future.")}));
                            return;
                        }
                        // Next runs only after readiness, possibly inline. Never wait on a worker.
                        // A stage may fulfill its promise on a thread without inherited context.
                        UE::FInheritedContextBase CompletionContext;
                        CompletionContext.CaptureInheritedContext();
                        Result.Next([Self, CompletionContext = MoveTemp(CompletionContext)](TTerrainResult<FStageOutput> Completed) mutable
                        {
                            const auto CompletionScope = CompletionContext.RestoreInheritedContext();
                            Self->template Advance<Index + 1>(MoveTemp(Completed));
                        });
                    }
                };

                if (Executors[Index] == EStageExecutor::GameThread)
                {
                    AsyncTask(ENamedThreads::GameThread, MoveTemp(Work));
                }
                else
                {
                    Async(EAsyncExecution::ThreadPool, MoveTemp(Work));
                }
            }
        }
    };

public:
    // Build through MakeTerrainPipeline and Then; moving the chain transfers its stage objects.
    TTerrainPipeline() = default;
    TTerrainPipeline(const TTerrainPipeline&) = delete;
    TTerrainPipeline& operator=(const TTerrainPipeline&) = delete;
    TTerrainPipeline(TTerrainPipeline&& Other)
        : Stages(MoveTemp(Other.Stages)), Executors(MoveTemp(Other.Executors)), bConsumed(Other.bConsumed)
    {
        Other.bConsumed = true;
    }
    TTerrainPipeline& operator=(TTerrainPipeline&&) = delete;

    template <typename TNextStage>
    auto Then(TNextStage Stage, EStageExecutor Executor = EStageExecutor::Worker) &&
        -> TTerrainPipeline<TInput, typename TNextStage::FOutput, TStages..., TNextStage>
    {
        static_assert(std::is_same_v<TOutput, typename TNextStage::FInput>,
            "The previous stage output must match the next stage input");
        checkf(!bConsumed, TEXT("A pipeline can only be consumed once."));
        bConsumed = true;
        Executors.Add(Executor);
        return TTerrainPipeline<TInput, typename TNextStage::FOutput, TStages..., TNextStage>(
            std::tuple_cat(MoveTemp(Stages), std::make_tuple(MoveTemp(Stage))), MoveTemp(Executors));
    }

    TTerrainPipelineRun<TOutput> Start(TInput Input, FTerrainExecutionOptions Options = {}) &&
    {
        checkf(!bConsumed, TEXT("A pipeline can only be consumed once."));
        bConsumed = true;
        auto State = MakeShared<FRunState, ESPMode::ThreadSafe>();
        auto Execution = MakeShared<FExecution, ESPMode::ThreadSafe>(
            MoveTemp(Stages), MoveTemp(Executors), MoveTemp(Options), State);
        Execution->template Schedule<0>(MoveTemp(Input));
        return FRun(State);
    }

private:
    TTerrainPipeline(FStages InStages, TArray<EStageExecutor> InExecutors)
        : Stages(MoveTemp(InStages)), Executors(MoveTemp(InExecutors)) {}

    FStages Stages;
    TArray<EStageExecutor> Executors;
    bool bConsumed = false;
};

template <typename TInput>
TTerrainPipeline<TInput, TInput> MakeTerrainPipeline()
{
    return TTerrainPipeline<TInput, TInput>();
}
