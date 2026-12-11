#pragma once

#include "Pipeline/BlockIOs.h"

struct FTileParams
{
	// URL template: {z} = level, {x} = column, {y} = row. No path is appended.
	FString ServiceUrl;
	int32 Level = 0;
	FGeoBounds Bounds;
};

struct FDownloadParams
{
	int32 MaxConcurrentRequests = 4;
	int32 MaxRetries = 3;
	double TimeoutSeconds = 30.0;
	int64 MaxResidentBytes = 256LL * 1024 * 1024;
};

struct FCropParams
{
	// Requested bounds use their own CRS and native units; GDAL converts the crop window.
	FGeoBounds Bounds;
};

struct FPNGParams
{
	// Always return height samples; optionally also serialize them to a PNG file.
	bool bSaveToFile = true;
	FString FilePath;
};
