#pragma once

#include "TerrainTypes.h"

struct FTileSettings
{
	// URL template: {z} = level, {x} = column, {y} = row. No path is appended.
	FString ServiceUrl;
	int32 Level = 0;
};

struct FDownloadSettings
{
	int32 MaxConcurrentRequests = 4;
	int32 MaxRetries = 3;
	double TimeoutSeconds = 30.0;
	int64 MaxResidentBytes = 256LL * 1024 * 1024;
};

struct FCropSettings
{
	// Requested input bounds and their CRS. Used only to select the source window;
	// cropped raster bounds retain the mosaic's CRS and coordinate units.
	FGeoBounds Bounds;
};

struct FPNGSettings
{
	// Always return height samples; optionally also serialize them to a PNG file.
	bool bSaveToFile = true;
	FString FilePath;
};
