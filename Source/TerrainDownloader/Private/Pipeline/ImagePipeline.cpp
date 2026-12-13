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
			Result.GetStatus() != EPipelineResultStatus::Success)
			return Result;
	}
	return Context.Cancellation.IsCancellationRequested() ? FResult::Cancelled() : FResult::Success();
}

TOptional<FPipelineError> FImagePipeline::Configure(const UDataAsset& Asset)
{
    const auto* ImagePreset = Cast<UImagePipelinePreset>(&Asset);
    if (!ImagePreset)
        return FPipelineError{.Code = TEXT("InvalidPresetType"), .Message = TEXT("Expected an ImagePipelinePreset asset.")};
    const UImagePipelinePreset& Preset = *ImagePreset;
	const auto ResolvePath = [](const FString& Path)
	{
		return FPaths::IsRelative(Path) ? FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / Path) : Path;
	};
	const bool bImagery = Preset.OutputType == EImagePipelineOutputType::Imagery;
	const FGeoBounds Bounds{Preset.GetBounds()};
	Parameters = FImagePipelineParams{
		.Tiles = {.Level = Preset.ZoomLevel, .Bounds = Bounds},
		.Download = {
			.ServiceUrl = Preset.TileUrlTemplate,
			.MaxConcurrentRequests = Preset.MaxConcurrentRequests, .MaxRetries = Preset.MaxRetries,
			.TimeoutSeconds = Preset.TimeoutSeconds,
			.MaxResidentBytes = static_cast<int64>(Preset.MaxDownloadedMiB) * 1024 * 1024
		},
		.Georeference = {.PixelLayout = bImagery ? ETilePixelLayout::ImagePixels : ETilePixelLayout::SharedEdgeSamples},
		.Mosaic = {.NoDataPolicy = bImagery ? EMosaicNoDataPolicy::PreserveSource : EMosaicNoDataPolicy::NaN},
		.Crop = {.Bounds = Bounds},
		.PNG = {
			.bSaveToFile = bImagery || Preset.bSavePNGToFile,
			.FilePath = ResolvePath(Preset.OutputFilePath)
		},
		.bImagery = bImagery
	};
    return {};
}
