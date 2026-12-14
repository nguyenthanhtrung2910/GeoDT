#pragma once

#include "Pipeline/BlockIOs.h"
#include "BlockParams.generated.h"

struct FTileParams
{
	int32 Level = 0;
	FGeoBounds Bounds;
};

struct FDownloadParams
{
	// URL template: {z} = level, {x} = column, {y} = row. No path is appended.
	FString ServiceUrl;

	int32 MaxConcurrentRequests = 4;
	int32 MaxRetries = 3;
	double TimeoutSeconds = 30.0;
	int64 MaxResidentBytes = 256LL * 1024 * 1024;
};

UENUM()
enum class ETilePixelLayout : uint8
{
	// First and last sample centers lie on the tile boundaries.
	SharedEdgeSamples,
	// Tile boundaries are the outer edges of the image pixels.
	ImagePixels
};

struct FGeoreferenceParams
{
	ETilePixelLayout PixelLayout = ETilePixelLayout::SharedEdgeSamples;
};

UENUM()
enum class EMosaicNoDataPolicy : uint8
{
	// Retain source NoData/masks without adding an output NoData value.
	PreserveSource,
	// Floating-point elevation mosaics use NaN for uncovered pixels.
	NaN
};

struct FBuildMosaicParams
{
	EMosaicNoDataPolicy NoDataPolicy = EMosaicNoDataPolicy::NaN;
};

struct FCropParams
{
	// Requested bounds use their own CRS and native units; GDAL converts the crop window.
	FGeoBounds Bounds;
};

struct FPNGParams
{
	// Heightmap encoding always returns samples and saves only when enabled.
	// Imagery encoding ignores this flag and always saves to FilePath.
	bool bSaveToFile = true;
	FString FilePath;
};

// Parameters for every fixed stage, copied from the preset by Configure().
struct FImagePipelineParams
{
    FTileParams Tiles;
    FDownloadParams Download;
    FGeoreferenceParams Georeference;
    FBuildMosaicParams Mosaic;
    FCropParams Crop;
    FPNGParams PNG;
    bool bImagery = false;
};
