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
	// Requested crop extent and CRS; coordinates are in this CRS's native units.
	FGeoBounds Bounds;
};

struct FPNGSettings
{
	FString FilePath;
};
