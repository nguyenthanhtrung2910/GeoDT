#pragma once

#include "CoreMinimal.h"
#include "Misc/Optional.h"

enum class EImagePipelineResultStatus : uint8
{
	Success,
	Failure,
	Cancelled
};

struct FImagePipelineError
{
	FName Code;
	FString Message;
};

// Only success owns an output. Accessors and factories will enforce that invariant.
template <typename TValue>
class TImagePipelineResult
{
public:
	static TImagePipelineResult Success(TValue Value)
	{
		TImagePipelineResult Result;
		Result.Status = EImagePipelineResultStatus::Success;
		Result.Output.Emplace(MoveTemp(Value));
		return Result;
	}

	static TImagePipelineResult Failure(FImagePipelineError InError)
	{
		TImagePipelineResult Result;
		Result.Status = EImagePipelineResultStatus::Failure;
		Result.Error.Emplace(MoveTemp(InError));
		return Result;
	}

	static TImagePipelineResult Cancelled() { return TImagePipelineResult(); }

	EImagePipelineResultStatus GetStatus() const { return Status; }

	TValue TakeOutput()
	{
		check(Status == EImagePipelineResultStatus::Success && Output.IsSet());
		TValue Value = MoveTemp(Output.GetValue());
		Output.Reset();
		return Value;
	}

	const FImagePipelineError& GetError() const
	{
		check(Status == EImagePipelineResultStatus::Failure && Error.IsSet());
		return Error.GetValue();
	}

private:
	TImagePipelineResult() = default;
	EImagePipelineResultStatus Status = EImagePipelineResultStatus::Cancelled;
	TOptional<TValue> Output;
	TOptional<FImagePipelineError> Error;
};

// Completion for blocks that modify caller-owned data instead of producing an output.
template <>
class TImagePipelineResult<void>
{
public:
	static TImagePipelineResult Success()
	{
		TImagePipelineResult Result{};
		Result.Status = EImagePipelineResultStatus::Success;
		return Result;
	}

	static TImagePipelineResult Failure(FImagePipelineError InError)
	{
		TImagePipelineResult Result{};
		Result.Status = EImagePipelineResultStatus::Failure;
		Result.Error.Emplace(MoveTemp(InError));
		return Result;
	}

	static TImagePipelineResult Cancelled() { return TImagePipelineResult{}; }
	EImagePipelineResultStatus GetStatus() const { return Status; }

	const FImagePipelineError& GetError() const
	{
		check(Status == EImagePipelineResultStatus::Failure);
		return Error.GetValue();
	}

private:
	EImagePipelineResultStatus Status = EImagePipelineResultStatus::Cancelled;
	TOptional<FImagePipelineError> Error;
};
