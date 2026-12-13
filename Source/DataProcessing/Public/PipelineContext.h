#pragma once

#include "CoreMinimal.h"
#include "Async/Future.h"

struct FCancellationState;
struct FProgressState;
DECLARE_DELEGATE_TwoParams(FProgressCallback, double, const FString&);

class DATAPROCESSING_API FCancellationToken
{
public:
	bool IsCancellationRequested() const;

private:
	TSharedPtr<FCancellationState, ESPMode::ThreadSafe> State;
	friend class FCancellationSource;
};

class DATAPROCESSING_API FCancellationSource
{
public:
	FCancellationSource();
	FCancellationToken GetToken() const;
	void Cancel() const;

private:
	TSharedPtr<FCancellationState, ESPMode::ThreadSafe> State;
};

class DATAPROCESSING_API FStageProgressReporter
{
public:
	FStageProgressReporter() = default;
	FStageProgressReporter(FProgressCallback Callback, int32 StageIndex, int32 StageCount);
	void Report(double Fraction, const FString& Message) const;

private:
	TSharedPtr<FProgressState, ESPMode::ThreadSafe> State;
};

// Shared block controls. The caller chooses execution order and how to wait.
struct FBlockContext
{
	FCancellationToken Cancellation;
	FStageProgressReporter Progress;
};

// Map a stage's progress into its portion of the pipeline's progress.
DATAPROCESSING_API FBlockContext MakePipelineBlockContext(const FBlockContext& Context, int32 Index, int32 Count);
