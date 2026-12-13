#pragma once

#include "CoreMinimal.h"
#include "GDALDataset.h"
#include "Pipeline/ImagePipelineResult.h"

// Axis-aligned rectangle in the supplied CRS (for example, an EPSG identifier or WKT).
// Use X/Y order: longitude/latitude for geographic CRSs, easting/northing for projected CRSs.
// Center and half-extents use the corresponding CRS axis units, not necessarily meters.

// No longitude wrapping, reprojection, or unit conversion is performed here.
struct FGeoBounds
{
	FString CoordinateReferenceSystem;
	double MinX = 0.0;
	double MinY = 0.0;
	double MaxX = 0.0;
	double MaxY = 0.0;

	TERRAINDOWNLOADER_API bool IsValid() const;
	// Converts this envelope to the target CRS's native units. Failure leaves every attribute unchanged.
	// Curved edges are sampled; bounds that wrap across the antimeridian must be split separately.
	TERRAINDOWNLOADER_API TOptional<FImagePipelineError> ConvertToCRS(const FString& TargetCRS);
};

// Axis-aligned bounds in the supplied CRS, using the same X/Y order and units as FGeoArea.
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

class GDALDataset;

// Move-only owner shared by decoded tiles, mosaics and cropped rasters.

struct TERRAINDOWNLOADER_API FRasterDataset : public FGDALDataset
{
	FRasterDataset() = default;

	explicit FRasterDataset(GDALDataset* Dataset) : FGDALDataset{Dataset}
	{
	}

	virtual ~FRasterDataset() override = default;
	FRasterDataset(const FRasterDataset&) = delete;
	FRasterDataset& operator=(const FRasterDataset&) = delete;
	FRasterDataset(FRasterDataset&& Other) noexcept = default;
	FRasterDataset& operator=(FRasterDataset&& Other) noexcept = default;

	TImagePipelineResult<FGeoBounds> GetBounds() const;
	bool CopyAreaOrPoint(const FRasterDataset& Source) const;

	bool SetPointSamples();
};

struct FElevationTileId
{
	int32 Level = 0;
	int32 Column = 0;
	int32 Row = 0;
};

// The same caller-owned tile travels through planning, downloading and opening.
struct FTile
{
	FElevationTileId Id{};
	TArray<uint8> DownloadedBytes{};
	FRasterDataset Raster{};
};

struct FImageryResult
{
	// Outer pixel edges, in the source dataset's CRS and units.
	FString FilePath{};
	FGeoBounds Bounds{};
	FIntPoint Resolution{};
};

struct FHeightMapResult
{
	// Uncompressed UInt16 samples in row-major order, starting at the top-left.
	// Valid heights use 1..65535; zero is missing data. Ready for a Landscape stage.
	TArray<uint16> HeightData{};
	// Inherited from the cropped source raster, not from the user's requested bounds.
	FGeoBounds Bounds{};
	FIntPoint Resolution{};
	// Original elevation range in meters, before UInt16 encoding.
	double MinElevationMeters{};
	double MaxElevationMeters{};
};
