#include "Pipeline/ImagePipeline.h"
#include "ImagePipelinePreset.h"
#include "Misc/Paths.h"

FImagePipeline::FImagePipeline() = default;
FImagePipeline::~FImagePipeline() = default;

FImagePipeline::FResult FImagePipeline::Run(const FBlockContext& Context)
{
	// Fixed stage order: every stage produces the data required by the next one.
	using FStage = FResult (FImagePipeline::*)(const FBlockContext&);
	const FStage Stages[]{
		&FImagePipeline::PlanTiles, &FImagePipeline::DownloadTiles,
		&FImagePipeline::OpenTiles, &FImagePipeline::GeoreferenceTiles, &FImagePipeline::BuildMosaic,
		&FImagePipeline::CropRaster,
		Parameters.bImagery ? &FImagePipeline::EncodeImagePNG : &FImagePipeline::EncodeHeightmapPNG
	};
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(Stages); ++Index)
	{
		if (Context.Cancellation.IsCancellationRequested()) return FResult::Cancelled();
		if (auto Result = (this->*Stages[Index])(MakePipelineBlockContext(Context, Index, UE_ARRAY_COUNT(Stages)));
			Result.GetStatus() != EImagePipelineResultStatus::Success)
			return Result;
	}
	return Context.Cancellation.IsCancellationRequested() ? FResult::Cancelled() : FResult::Success();
}

FBlockContext MakePipelineBlockContext(const FBlockContext& Context, int32 Index, int32 Count)
{
	const auto Callback = FTerrainProgressCallback::CreateLambda(
		[Progress = Context.Progress, Index, Count](double Fraction, const FString& Message)
		{
			Progress.Report((Index + Fraction) / Count, Message);
		});
	return {.Cancellation = Context.Cancellation, .Progress = FStageProgressReporter{Callback, 0, 1}};
}

void FImagePipeline::AsyncRun(const FBlockContext& Context, TFunction<void(FResult&)> Completion)
{
	check(IsInGameThread());
	const auto Pipeline = AsShared();
	Async(EAsyncExecution::ThreadPool, [Pipeline, Context, Completion = MoveTemp(Completion)]() mutable
	{
		auto Result = Pipeline->Run(Context);
		Async(EAsyncExecution::TaskGraphMainTick,
		      [Pipeline, Result = MoveTemp(Result), Cancellation = Context.Cancellation, Completion =
			      MoveTemp(Completion)]() mutable
		      {
			      check(IsInGameThread());
			      if (Cancellation.IsCancellationRequested() && Result.GetStatus() ==
				      EImagePipelineResultStatus::Success)
				      Result = FResult::Cancelled();
			      if (Completion) Completion(Result);
		      });
	});
}

void FImagePipeline::Configure(const UImagePipelinePreset& Preset, const bool bImagery)
{
	const auto ResolvePath = [](const FString& Path)
	{
		return FPaths::IsRelative(Path) ? FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / Path) : Path;
	};
	const FGeoBounds Bounds{Preset.GetBounds()};
	Parameters = FImagePipelineParams{
		.Tiles = {.Level = bImagery ? Preset.ImageryZoomLevel : Preset.ZoomLevel, .Bounds = Bounds},
		.Download = {
			.ServiceUrl = bImagery ? Preset.ImageryTileUrlTemplate : Preset.TileUrlTemplate,
			.MaxConcurrentRequests = Preset.MaxConcurrentRequests, .MaxRetries = Preset.MaxRetries,
			.TimeoutSeconds = Preset.TimeoutSeconds,
			.MaxResidentBytes = static_cast<int64>(Preset.MaxDownloadedMiB) * 1024 * 1024
		},
		.Georeference = {.PixelLayout = bImagery ? ETilePixelLayout::ImagePixels : ETilePixelLayout::SharedEdgeSamples},
		.Mosaic = {.NoDataPolicy = bImagery ? EMosaicNoDataPolicy::PreserveSource : EMosaicNoDataPolicy::NaN},
		.Crop = {.Bounds = Bounds},
		.PNG = {
			.bSaveToFile = bImagery || Preset.bSavePNGToFile,
			.FilePath = ResolvePath(bImagery ? Preset.ImageryOutputFilePath : Preset.OutputFilePath)
		},
		.bImagery = bImagery
	};
}
