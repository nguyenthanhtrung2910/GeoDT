#include "Pipeline/ImagePipeline.h"

FBlockContext MakePipelineBlockContext(const FBlockContext& Context, int32 Index, int32 Count)
{
    const auto Callback = FTerrainProgressCallback::CreateLambda(
        [Progress = Context.Progress, Index, Count](double Fraction, const FString& Message)
        {
            Progress.Report((Index + Fraction) / Count, Message);
        });
    return {.Cancellation = Context.Cancellation, .Progress = FStageProgressReporter{Callback, 0, 1}};
}
