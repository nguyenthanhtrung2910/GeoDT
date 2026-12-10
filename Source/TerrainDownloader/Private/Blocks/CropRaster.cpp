#include "Blocks/CropRaster.h"

#include "Blocks/BlockParams.h"
#include "Misc/ScopeExit.h"

THIRD_PARTY_INCLUDES_START
#include "gdal.h"
#include "gdal_utils.h"
#include "cpl_string.h"
#include "ogr_spatialref.h"
THIRD_PARTY_INCLUDES_END

FCropRaster::FCropRaster(FCropParams InSettings) : Settings(MoveTemp(InSettings)) {}

TImagePipelineResult<FCropRaster::FOutput> FCropRaster::Execute(const FInput& Input, const FBlockContext& Context) const
{
	using FResult = TImagePipelineResult<FOutput>;
	// GDALTranslate and inspection APIs only read this source handle.
	GDALDatasetH Source = const_cast<GDALDataset*>(Input.GetDataset());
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
	OGRSpatialReference MosaicCRS(*OGRSpatialReference::FromHandle(GDALGetSpatialRef(Source)));
	BoundsCRS.SetAxisMappingStrategy(OAMS_TRADITIONAL_GIS_ORDER);
	MosaicCRS.SetAxisMappingStrategy(OAMS_TRADITIONAL_GIS_ORDER);
	if (!BoundsCRS.IsSame(&MosaicCRS))
		return FResult::Failure({
			.Code = TEXT("CropCRSMismatch"), .Message = TEXT("Crop bounds CRS must match the mosaic dataset CRS.")
		});

	auto Number = [](const double Value) { return FString::Printf(TEXT("%.17g"), Value); };
	// projwin uses upper-left X/Y followed by lower-right X/Y, in the supplied CRS.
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
	FRasterDataset Crop;
	const GDALDatasetH Cropped = GDALTranslate("", Source, Options, &UsageError);
	Crop.SetDataset(static_cast<GDALDataset*>(Cropped));
	if (Context.Cancellation.IsCancellationRequested()) return FResult::Cancelled();
	if (!Cropped || UsageError)
		return FResult::Failure({
			.Code = TEXT("CropFailed"), .Message = TEXT("Cannot crop the requested rectangle into a MEM dataset.")
		});
	const int32 Width = GDALGetRasterXSize(Cropped);
	const int32 Height = GDALGetRasterYSize(Cropped);
	double Transform[6];
	if (GDALGetGeoTransform(Cropped, Transform) != CE_None)
		return FResult::Failure({
			.Code = TEXT("CropGeoreferenceFailed"), .Message = TEXT("Cannot read the cropped dataset georeferencing.")
		});
	// Raster bounds always stay in the source CRS. Settings.Bounds is only the
	// requested window; its CRS never becomes the output raster's CRS.
	Crop.Bounds = Input.Bounds;
	Crop.Bounds.MinX = Transform[0];
	Crop.Bounds.MinY = Transform[3] + Height * Transform[5];
	Crop.Bounds.MaxX = Transform[0] + Width * Transform[1];
	Crop.Bounds.MaxY = Transform[3];
	Context.Progress.Report(1.0, TEXT("Cropped mosaic into memory"));
	return FResult::Success(MoveTemp(Crop));
}
