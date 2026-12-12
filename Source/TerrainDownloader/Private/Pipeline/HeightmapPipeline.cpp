#include "Pipeline/HeightmapPipeline.h"

FHeightmapPipeline::FHeightmapPipeline(const FTileParams& TileParams, FDownloadParams DownloadParams,
                                       FPNGParams PNGParams, const FGeoreferenceParams GeoParams, const FBuildMosaicParams MosaicParams)
	: Plan{TileParams}
	  , Download{MoveTemp(DownloadParams)}
	  , Georeference{GeoParams}
	  , Mosaic{MosaicParams}
	  , Crop{{.Bounds = TileParams.Bounds}}
	  , Encode{MoveTemp(PNGParams)}
{
}

FHeightmapPipeline::FResult FHeightmapPipeline::Run(const FBlockContext& Context) const
{
	auto BlockContext = [&Context](const int32 Index) { return MakePipelineBlockContext(Context, Index, 7); };
	if (Context.Cancellation.IsCancellationRequested()) 
		return FResult::Cancelled();
	auto Planned = Plan.Execute(BlockContext(0));
	if (Planned.GetStatus() == EImagePipelineResultStatus::Failure) 
		return FResult::Failure(Planned.GetError());
	if (Planned.GetStatus() == EImagePipelineResultStatus::Cancelled || Context.Cancellation.IsCancellationRequested())
		return FResult::Cancelled();
	auto Tiles = Planned.TakeOutput();
	auto Future = Download.Execute(Tiles, BlockContext(1));
	if (!Future.IsValid())
		return FResult::Failure({
			.Code = TEXT("InvalidFuture"), .Message = TEXT("Download block returned an invalid future.")
		});
	auto Downloaded = Future.Consume();
	if (Downloaded.GetStatus() == EImagePipelineResultStatus::Failure) 
		return FResult::Failure(Downloaded.GetError());
	if (Downloaded.GetStatus() == EImagePipelineResultStatus::Cancelled || Context.Cancellation.
		IsCancellationRequested())
		return FResult::Cancelled();
	auto Opened = Open.Execute(Tiles, BlockContext(2));
	if (Opened.GetStatus() == EImagePipelineResultStatus::Failure) 
		return FResult::Failure(Opened.GetError());
	if (Opened.GetStatus() == EImagePipelineResultStatus::Cancelled || Context.Cancellation.IsCancellationRequested())
		return FResult::Cancelled();
	auto Georeferenced = Georeference.Execute(Tiles, BlockContext(3));
	if (Georeferenced.GetStatus() == EImagePipelineResultStatus::Failure)
		return FResult::Failure(
			Georeferenced.GetError());
	if (Georeferenced.GetStatus() == EImagePipelineResultStatus::Cancelled || Context.Cancellation.
		IsCancellationRequested())
		return FResult::Cancelled();
	// Declare the VRT after Tiles so it always closes before its borrowed sources.
	auto Mosaicked = Mosaic.Execute(Tiles, BlockContext(4));
	if (Mosaicked.GetStatus() == EImagePipelineResultStatus::Failure) return FResult::Failure(Mosaicked.GetError());
	if (Mosaicked.GetStatus() == EImagePipelineResultStatus::Cancelled || Context.Cancellation.
		IsCancellationRequested())
		return FResult::Cancelled();
	auto MosaicDataset = Mosaicked.TakeOutput();
	auto Cropped = Crop.Execute(MosaicDataset, BlockContext(5));
	MosaicDataset.Close();
	Tiles.Empty();
	if (Cropped.GetStatus() == EImagePipelineResultStatus::Failure) 
		return FResult::Failure(Cropped.GetError());
	if (Cropped.GetStatus() == EImagePipelineResultStatus::Cancelled || Context.Cancellation.IsCancellationRequested())
		return FResult::Cancelled();
	auto Raster = Cropped.TakeOutput();
	auto Encoded = Encode.Execute(Raster, BlockContext(6));
	if (Context.Cancellation.IsCancellationRequested() && Encoded.GetStatus() == EImagePipelineResultStatus::Success)
		return FResult::Cancelled();
	return Encoded;
}
