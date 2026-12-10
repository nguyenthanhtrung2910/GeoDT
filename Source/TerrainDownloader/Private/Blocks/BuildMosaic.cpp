#include "Blocks/BuildMosaic.h"
#include "Misc/ScopeExit.h"

THIRD_PARTY_INCLUDES_START
#include "gdal.h"
#include "gdal_utils.h"
THIRD_PARTY_INCLUDES_END

TImagePipelineResult<FBuildMosaic::FOutput> FBuildMosaic::Execute(FInput Input, const FBlockContext& Context)
{
	using FResult = TImagePipelineResult<FOutput>;
	if (Context.Cancellation.IsCancellationRequested()) return FResult::Cancelled();
	if (Input.IsEmpty())
		return FResult::Failure({.Code = TEXT("EmptyMosaic"), .Message = TEXT("At least one opened tile is required.")});

	FMosaicDataset Mosaic;
	Mosaic.SourceTiles = MoveTemp(Input);
	TArray<GDALDatasetH> Sources;
	Sources.Reserve(Mosaic.SourceTiles.Num());
	for (const FRasterDataset& Tile : Mosaic.SourceTiles)
	{
		// GDAL read APIs require a mutable C handle; this source is only read.
		GDALDatasetH Source = const_cast<GDALDataset*>(Tile.GetDataset());
		if (Context.Cancellation.IsCancellationRequested()) return FResult::Cancelled();
		double Transform[6];
		if (!Source || !Tile.Bounds.IsValid() || !GDALGetSpatialRef(Source)
			|| GDALGetRasterCount(Source) < 1 || GDALGetGeoTransform(Source, Transform) != CE_None)
			return FResult::Failure({
				.Code = TEXT("InvalidMosaicTile"),
				.Message = TEXT("Every tile needs an opened, georeferenced dataset and valid bounds.")
			});
		Sources.Add(Source);
		if (Sources.Num() == 1) Mosaic.Bounds = Tile.Bounds;
		else
		{
			// Logical tile footprints, excluding the raster's half-sample outer margins.
			Mosaic.Bounds.MinX = FMath::Min(Mosaic.Bounds.MinX, Tile.Bounds.MinX);
			Mosaic.Bounds.MinY = FMath::Min(Mosaic.Bounds.MinY, Tile.Bounds.MinY);
			Mosaic.Bounds.MaxX = FMath::Max(Mosaic.Bounds.MaxX, Tile.Bounds.MaxX);
			Mosaic.Bounds.MaxY = FMath::Max(Mosaic.Bounds.MaxY, Tile.Bounds.MaxY);
		}
	}

	// Strict mode rejects incompatible sources instead of silently omitting tiles.
	// Geotransforms place the shared edge samples on the same pixel, not duplicate columns.
	// Gaps are nodata, rather than valid zero-height terrain. Last input wins valid overlaps.
	char* Arguments[] = {const_cast<char*>("-strict"), const_cast<char*>("-resolution"),
		const_cast<char*>("same"), const_cast<char*>("-vrtnodata"), const_cast<char*>("nan"), nullptr};
	GDALBuildVRTOptions* Options = GDALBuildVRTOptionsNew(Arguments, nullptr);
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
	// Empty destination keeps the VRT anonymous/in memory. Sources are dataset handles, not files.
	Mosaic.SetDataset(static_cast<GDALDataset*>(GDALBuildVRT("", Sources.Num(), Sources.GetData(), nullptr, Options,
	                                                        &UsageError)));
	if (Context.Cancellation.IsCancellationRequested()) return FResult::Cancelled();
	if (!Mosaic.GetDataset() || UsageError)
		return FResult::Failure({
			.Code = TEXT("MosaicBuildFailed"),
			.Message = TEXT("Cannot build the VRT; check source CRS, bands, and resolutions.")
		});
	if (!Mosaic.SetPointSamples())
		return FResult::Failure({
			.Code = TEXT("MosaicMetadataFailed"), .Message = TEXT("Cannot mark the mosaic as elevation point samples.")
		});
	Context.Progress.Report(1.0, TEXT("Built virtual terrain mosaic"));
	return FResult::Success(MoveTemp(Mosaic));
}
