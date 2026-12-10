#pragma once

#include "CoreMinimal.h"
#include "Async/Future.h"
#include "Pipeline/ImagePipelineResult.h"

struct FTerrainCancellationState;
struct FTerrainProgressState;
DECLARE_DELEGATE_TwoParams(FTerrainProgressCallback, double, const FString&);

class TERRAINDOWNLOADER_API FCancellationToken
{
public:
	bool IsCancellationRequested() const;

private:
	TSharedPtr<FTerrainCancellationState, ESPMode::ThreadSafe> State;
	friend class FTerrainCancellationSource;
};

class TERRAINDOWNLOADER_API FTerrainCancellationSource
{
public:
	FTerrainCancellationSource();
	FCancellationToken GetToken() const;
	void Cancel() const;

private:
	TSharedPtr<FTerrainCancellationState, ESPMode::ThreadSafe> State;
};

class TERRAINDOWNLOADER_API FStageProgressReporter
{
public:
	FStageProgressReporter() = default;
	FStageProgressReporter(FTerrainProgressCallback Callback, int32 StageIndex, int32 StageCount);
	void Report(double Fraction, const FString& Message) const;

private:
	TSharedPtr<FTerrainProgressState, ESPMode::ThreadSafe> State;
};

// Execution controls only: stage inputs and settings never live in this context.
// Async stages retain a copy while their work is pending.
struct FStageContext
{
	FCancellationToken Cancellation;
	FStageProgressReporter Progress;
};

enum class EStageExecutor : uint8
{
	Worker,
	GameThread
};

struct FTerrainExecutionOptions
{
	// Progress callbacks are dispatched to the game thread.
	FTerrainProgressCallback OnProgress;
};

template <typename TOutput>
class TTerrainPipelineRun
{
public:
	void Cancel() { check(State); State->Cancellation.Cancel(); }

	// Take once. Ready after active work and resource cleanup finish, even on cancellation.
	TFuture<TImagePipelineResult<TOutput>> TakeCompletion()
	{
		check(State && State->Completion.IsValid());
		return MoveTemp(State->Completion);
	}

private:
	struct FState
	{
		FTerrainCancellationSource Cancellation;
		TPromise<TImagePipelineResult<TOutput>> Promise;
		TFuture<TImagePipelineResult<TOutput>> Completion = Promise.GetFuture();
	};
	explicit TTerrainPipelineRun(TSharedRef<FState, ESPMode::ThreadSafe> InState) : State(InState) {}
	template <typename, typename, typename...> friend class TImagePipeline;
	// Pending work also retains state; dropping the handle neither blocks nor invalidates it.
	TSharedPtr<FState, ESPMode::ThreadSafe> State;
};
