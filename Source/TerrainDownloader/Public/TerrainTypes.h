#pragma once

#include "CoreMinimal.h"

struct FGeoBounds;

// Axis-aligned rectangle in the supplied CRS (for example, an EPSG identifier or WKT).
// Use X/Y order: longitude/latitude for geographic CRSs, easting/northing for projected CRSs.
// Center and half-extents use the corresponding CRS axis units, not necessarily meters.
struct FGeoArea
{
	FString CoordinateReferenceSystem;
	double CenterX = 0.0;
	double CenterY = 0.0;

	// Distances from center to each edge; full width/height are twice these values.
	double HalfExtentX = 0.0;
	double HalfExtentY = 0.0;

	TERRAINDOWNLOADER_API bool IsValid() const;
	// Geometry conversion only; the caller handles input validation.
	TERRAINDOWNLOADER_API FGeoBounds ToBounds() const;
};

// Axis-aligned bounds in the supplied CRS, using the same X/Y order and units as FGeoArea.
// No longitude wrapping, reprojection, or unit conversion is performed here.
struct FGeoBounds
{
	FString CoordinateReferenceSystem;
	double MinX = 0.0;
	double MinY = 0.0;
	double MaxX = 0.0;
	double MaxY = 0.0;

	TERRAINDOWNLOADER_API bool IsValid() const;
};

struct FElevationTileId
{
	int32 Level = 0;
	int32 Column = 0;
	int32 Row = 0;
};

class GDALDataset;

// Common move-only ownership for a georeferenced GDAL dataset.
struct TERRAINDOWNLOADER_API FRasterDataset
{
	FRasterDataset() = default;
	virtual ~FRasterDataset();
	FRasterDataset(const FRasterDataset&) = delete;
	FRasterDataset& operator=(const FRasterDataset&) = delete;
	FRasterDataset(FRasterDataset&& Other) noexcept;
	FRasterDataset& operator=(FRasterDataset&& Other) noexcept;

	// Source raster CRS and its coordinate units, independent of the requested input CRS.
	FGeoBounds Bounds;
	GDALDataset* Dataset = nullptr;

protected:
	// Derived destructors call this before destroying dependent source resources.
	void CloseDataset();
};

struct TERRAINDOWNLOADER_API FTile : FRasterDataset
{
	FTile() = default;
	virtual ~FTile() override;
	FTile(const FTile&) = delete;
	FTile& operator=(const FTile&) = delete;
	FTile(FTile&& Other) noexcept = default;
	FTile& operator=(FTile&& Other) noexcept;

	FElevationTileId Id;
	FString Url;
	TArray<uint8> DownloadedBytes;
};

struct TERRAINDOWNLOADER_API FMosaic : FRasterDataset
{
	FMosaic() = default;
	virtual ~FMosaic() override;
	FMosaic(const FMosaic&) = delete;
	FMosaic& operator=(const FMosaic&) = delete;
	FMosaic(FMosaic&& Other) noexcept = default;
	FMosaic& operator=(FMosaic&& Other) noexcept;

	// Virtual mosaics can reference the source tiles' datasets.
	TArray<FTile> SourceTiles;
};

struct TERRAINDOWNLOADER_API FCroppedMosaic : FRasterDataset
{
	FCroppedMosaic() = default;
	virtual ~FCroppedMosaic() override;
	FCroppedMosaic(const FCroppedMosaic&) = delete;
	FCroppedMosaic& operator=(const FCroppedMosaic&) = delete;
	FCroppedMosaic(FCroppedMosaic&& Other) noexcept = default;
	FCroppedMosaic& operator=(FCroppedMosaic&& Other) noexcept;

	int32 Width = 0;
	int32 Height = 0;
};

struct FHeightEncoding
{
	// Valid elevation range calculated from the crop; PNG zero is reserved for missing data.
	double MinElevationMeters = 0.0;
	double MaxElevationMeters = 0.0;
};

struct FPNGResult
{
	// Uncompressed UInt16 samples in row-major order, starting at the top-left.
	// Valid heights use 1..65535; zero is missing data. Ready for a Landscape stage.
	TArray<uint16> HeightData;
	// Empty when file serialization was disabled.
	FString FilePath;
	// Inherited from the cropped source raster, not from the user's requested bounds.
	FGeoBounds Bounds;
	int32 Width = 0;
	int32 Height = 0;
	FHeightEncoding Encoding;
};
