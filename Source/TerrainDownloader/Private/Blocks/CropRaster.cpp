#include "Blocks/CropRaster.h"
#include "Pipeline/ImagePipeline.h"

#include "Pipeline/BlockParams.h"
#include "Misc/ScopeExit.h"

THIRD_PARTY_INCLUDES_START
#include "gdal.h"
#include "gdal_utils.h"
#include "cpl_string.h"
#include "ogr_spatialref.h"
THIRD_PARTY_INCLUDES_END

FCropRaster::FCropRaster(FImagePipeline& InPipeline, FCropParams InSettings)
    : IImagePipelineBlock{InPipeline}, Settings{MoveTemp(InSettings)} {}

TImagePipelineResult<void> FCropRaster::Execute(const FBlockContext& Context) const
{
	using FResult = TImagePipelineResult<void>;
    auto& Input = Pipeline.Mosaic;
	// GDALTranslate and inspection APIs only read this source handle.
	const GDALDatasetH Source = Input.GetDataset();
	if (Context.Cancellation.IsCancellationRequested()) return FResult::Cancelled();
	if (!Source || !GDALGetSpatialRef(Source))
		return FResult::Failure({
			.Code = TEXT("InvalidMosaic"), .Message = TEXT("Cropping requires a georeferenced mosaic.")
		});
	if (!Settings.Bounds.IsValid())
		return FResult::Failure({
			.Code = TEXT("InvalidCropSettings"), .Message = TEXT("Valid crop bounds with a CRS are required.")
		});
	OGRSpatialReference BoundsCRS;
	if (BoundsCRS.SetFromUserInput(TCHAR_TO_UTF8(*Settings.Bounds.CoordinateReferenceSystem)) != OGRERR_NONE)
		return FResult::Failure({.Code = TEXT("InvalidCropCRS"), .Message = TEXT("Cannot parse the crop bounds CRS.")});

	auto Number = [](const double Value) { return FString::Printf(TEXT("%.17g"), Value); };
	// projwin uses upper-left X/Y followed by lower-right X/Y, in the supplied CRS.
	// projwin_srs lets GDAL transform the window into the source CRS.
	// No output size or target CRS: keep the original pixel grid and copy its rectangle.
	const TArray<FString> Arguments{
		TEXT("-of"), TEXT("MEM"),
		TEXT("-projwin"), Number(Settings.Bounds.MinX), Number(Settings.Bounds.MaxY),
		Number(Settings.Bounds.MaxX), Number(Settings.Bounds.MinY),
		TEXT("-projwin_srs"), Settings.Bounds.CoordinateReferenceSystem,
		TEXT("-eco") // Fail if the requested rectangle is completely outside the mosaic.
	};
	char** Argv = nullptr;
	for (const FString& Argument : Arguments) Argv = CSLAddString(Argv, TCHAR_TO_UTF8(*Argument));
	ON_SCOPE_EXIT { CSLDestroy(Argv); };
	GDALTranslateOptions* Options = GDALTranslateOptionsNew(Argv, nullptr);
	if (!Options)
		return FResult::Failure({.Code = TEXT("CropOptionsFailed"), .Message = TEXT("Cannot initialize crop options.")});
	ON_SCOPE_EXIT { GDALTranslateOptionsFree(Options); };
	auto Cancellation = Context.Cancellation;
	GDALTranslateOptionsSetProgress(Options, [](double, const char*, void* UserData) -> int
	{
		return !static_cast<FCancellationToken*>(UserData)->IsCancellationRequested();
	}, &Cancellation);
	int UsageError = FALSE;
	const GDALDatasetH Cropped = GDALTranslate("", Source, Options, &UsageError);
	FRasterDataset Crop = FRasterDataset{static_cast<GDALDataset*>(Cropped)};
	if (Context.Cancellation.IsCancellationRequested()) return FResult::Cancelled();
	if (!Cropped || UsageError)
		return FResult::Failure({
			.Code = TEXT("CropFailed"), .Message = TEXT("Cannot crop the requested rectangle into a MEM dataset.")
		});
	Context.Progress.Report(1.0, TEXT("Cropped mosaic into memory"));
	Pipeline.Cropped = MoveTemp(Crop);
    return FResult::Success();
}
