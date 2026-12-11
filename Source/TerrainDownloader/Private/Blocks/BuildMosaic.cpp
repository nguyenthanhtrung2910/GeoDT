#include "Blocks/BuildMosaic.h"
#include "Misc/ScopeExit.h"

THIRD_PARTY_INCLUDES_START
#include "gdal.h"
#include "gdal_utils.h"
#include "cpl_error.h"
THIRD_PARTY_INCLUDES_END

FBuildMosaic::FBuildMosaic(FBuildMosaicParams InParams) : Params(MoveTemp(InParams)) {}

TImagePipelineResult<FBuildMosaic::FOutput> FBuildMosaic::Execute(FInput& Input, const FBlockContext& Context) const
{
	using FResult = TImagePipelineResult<FOutput>;
	if (Context.Cancellation.IsCancellationRequested()) return FResult::Cancelled();
	if (Input.IsEmpty())
		return FResult::Failure({.Code = TEXT("EmptyMosaic"), .Message = TEXT("At least one opened tile is required.")});

	TArray<GDALDatasetH> Sources;
	Sources.Reserve(Input.Num());
	for (const FRasterDataset& Tile : Input)
	{
		// GDAL read APIs require a mutable C handle; this source is only read.
		GDALDatasetH Source = const_cast<GDALDataset*>(Tile.GetDataset());
		if (Context.Cancellation.IsCancellationRequested()) return FResult::Cancelled();
		double Transform[6];
		if (!Source || !GDALGetSpatialRef(Source)
			|| GDALGetRasterCount(Source) < 1 || GDALGetGeoTransform(Source, Transform) != CE_None)
			return FResult::Failure({
				.Code = TEXT("InvalidMosaicTile"),
				.Message = TEXT("Every tile needs an opened, georeferenced dataset.")
			});
		// Missing AREA_OR_POINT has GDAL's default Area interpretation.
		const char* Layout = GDALGetMetadataItem(Source, "AREA_OR_POINT", nullptr);
		if (!Sources.IsEmpty())
		{
			if (const char* FirstLayout = GDALGetMetadataItem(Sources[0], "AREA_OR_POINT", nullptr); FCStringAnsi::Strcmp(Layout ? Layout : "Area", FirstLayout ? FirstLayout : "Area") != 0)
				return FResult::Failure({
					.Code = TEXT("MosaicPixelLayoutMismatch"),
					.Message = TEXT("Mosaic inputs must have the same AREA_OR_POINT interpretation.")
				});
		}
		if (Params.NoDataPolicy == EMosaicNoDataPolicy::NaN)
		{
			for (int32 Band = 1; Band <= GDALGetRasterCount(Source); ++Band)
			{
				if (const GDALDataType Type = GDALGetRasterDataType(GDALGetRasterBand(Source, Band)); Type !=
					GDT_Float32 && Type != GDT_Float64)
					return FResult::Failure({
						.Code = TEXT("InvalidMosaicNoDataPolicy"),
						.Message = TEXT("NaN NoData requires Float32 or Float64 bands; use PreserveSource for imagery.")
					});
			}
		}
		Sources.Add(Source);

	}

	// Strict mode rejects incompatible sources instead of silently omitting tiles.
	// Geotransforms place each source; last input wins valid overlaps. PreserveSource
	// lets GDAL inherit source NoData/masks, so valid black image pixels stay valid.
	TArray<char*> Arguments{const_cast<char*>("-strict"), const_cast<char*>("-resolution"), const_cast<char*>("same")};
	if (Params.NoDataPolicy == EMosaicNoDataPolicy::NaN)
	{
		Arguments.Add(const_cast<char*>("-vrtnodata"));
		Arguments.Add(const_cast<char*>("nan"));
	}
	Arguments.Add(nullptr);
	GDALBuildVRTOptions* Options = GDALBuildVRTOptionsNew(Arguments.GetData(), nullptr);
	if (!Options)
		return FResult::Failure({
			.Code = TEXT("MosaicOptionsFailed"), .Message = TEXT("Cannot initialize virtual mosaic options.")
		});
	ON_SCOPE_EXIT { GDALBuildVRTOptionsFree(Options); };
	auto Cancellation = Context.Cancellation;
	GDALBuildVRTOptionsSetProgress(Options, [](double, const char*, void* UserData) -> int
	{
		return !static_cast<FCancellationToken*>(UserData)->IsCancellationRequested();
	}, &Cancellation);
	int UsageError = FALSE;
	CPLErrorReset();
	const GDALDatasetH Built = GDALBuildVRT("", Sources.Num(), Sources.GetData(), nullptr, Options, &UsageError);
	const FString BuildError{UTF8_TO_TCHAR(CPLGetLastErrorMsg())};
	FMosaicDataset Mosaic = FMosaicDataset{static_cast<GDALDataset*>(Built)};
	if (Context.Cancellation.IsCancellationRequested()) return FResult::Cancelled();
	if (!Mosaic.GetDataset() || UsageError)
		return FResult::Failure({
			.Code = TEXT("MosaicBuildFailed"),
			.Message = BuildError.IsEmpty()
				? TEXT("Cannot build the VRT; GDAL provided no error details.")
				: FString::Printf(TEXT("Cannot build the VRT: %s"), *BuildError)
		});
	if (!Mosaic.CopyAreaOrPoint(Input[0]))
		return FResult::Failure({
			.Code = TEXT("MosaicMetadataFailed"), .Message = TEXT("Cannot preserve the source AREA_OR_POINT metadata.")
		});
	// Commit ownership to the mosaic only after the build succeeds.
	Mosaic.SourceTiles = MoveTemp(Input);
	Context.Progress.Report(1.0, TEXT("Built virtual raster mosaic"));
	return FResult::Success(MoveTemp(Mosaic));
}
