#include "Pipeline/ImagePipeline.h"
#include "ImagePipelinePreset.h"
#include "Misc/Paths.h"
#include "Blocks/PlanTiles.h"
#include "Blocks/DownloadTiles.h"
#include "Blocks/OpenTiles.h"
#include "Blocks/GeoreferenceTiles.h"
#include "Blocks/BuildMosaic.h"
#include "Blocks/CropRaster.h"
#include "Blocks/EncodeHeightmapPNG.h"
#include "Blocks/EncodeImagePNG.h"
#include "Pipeline/ImagePipelineBlock.h"

FImagePipeline::FImagePipeline() = default;
FImagePipeline::~FImagePipeline() = default;

void FImagePipeline::Add(TUniquePtr<IImagePipelineBlock> Block)
{
	check(Block && &Block->GetPipeline() == this);
	Blocks.Add(MoveTemp(Block));
}

TImagePipelineResult<void> FImagePipeline::Run(const FBlockContext& Context)
{
	using FResult = TImagePipelineResult<void>;
	for (int32 Index = 0; Index < Blocks.Num(); ++Index)
	{
		if (Context.Cancellation.IsCancellationRequested()) return FResult::Cancelled();
		auto Result = Blocks[Index]->Execute(MakePipelineBlockContext(Context, Index, Blocks.Num()));
		if (Result.GetStatus() == EImagePipelineResultStatus::Failure) return FResult::Failure(Result.GetError());
		if (Result.GetStatus() == EImagePipelineResultStatus::Cancelled) return FResult::Cancelled();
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
	Add(MakeUnique<FPlanTiles>(*this,
	                           FTileParams{
		                           .Level = bImagery ? Preset.ImageryZoomLevel : Preset.ZoomLevel, .Bounds = Bounds
	                           }));
	Add(MakeUnique<FDownloadTiles>(*this, FDownloadParams{
		                               .ServiceUrl = bImagery ? Preset.ImageryTileUrlTemplate : Preset.TileUrlTemplate,
		                               .MaxConcurrentRequests = Preset.MaxConcurrentRequests,
		                               .MaxRetries = Preset.MaxRetries,
		                               .TimeoutSeconds = Preset.TimeoutSeconds,
		                               .MaxResidentBytes = static_cast<int64>(Preset.MaxDownloadedMiB) * 1024 * 1024
	                               }));
	Add(MakeUnique<FOpenTiles>(*this));
	Add(MakeUnique<FGeoreferenceTiles>(*this, FGeoreferenceParams{
		                                   .PixelLayout = bImagery
			                                                  ? ETilePixelLayout::ImagePixels
			                                                  : ETilePixelLayout::SharedEdgeSamples
	                                   }));
	Add(MakeUnique<FBuildMosaic>(*this, FBuildMosaicParams{
		                             .NoDataPolicy = bImagery
			                                             ? EMosaicNoDataPolicy::PreserveSource
			                                             : EMosaicNoDataPolicy::NaN
	                             }));
	Add(MakeUnique<FCropRaster>(*this, FCropParams{.Bounds = Bounds}));
	if (bImagery)
		Add(MakeUnique<FEncodeImagePNG>(*this, FImagePNGParams{.FilePath = ResolvePath(Preset.ImageryOutputFilePath)}));
	else
		Add(MakeUnique<FEncodeHeightmapPNG>(*this,
		                                    FPNGParams{
			                                    .bSaveToFile = Preset.bSavePNGToFile,
			                                    .FilePath = ResolvePath(Preset.OutputFilePath)
		                                    }));
}
