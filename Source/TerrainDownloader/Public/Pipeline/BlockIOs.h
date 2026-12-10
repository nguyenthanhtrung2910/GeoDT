#pragma once

#include "CoreMinimal.h"
#include "Pipeline/ImagePipelineResult.h"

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

// Planning carries only the request identity and download URL.
struct FTileDescriptor
{
	FElevationTileId Id;
	FString Url;
};

// Decoding needs the bytes and tile identity, but no longer needs the URL.
struct FTileBytes
{
	FElevationTileId Id;
	TArray<uint8> DownloadedBytes;
};

// Move-only owner shared by decoded tiles, mosaics and cropped rasters.
struct TERRAINDOWNLOADER_API FRasterDataset
{
	FRasterDataset() = default;
	virtual ~FRasterDataset();
	FRasterDataset(const FRasterDataset&) = delete;
	FRasterDataset& operator=(const FRasterDataset&) = delete;
	FRasterDataset(FRasterDataset&& Other) noexcept;
	FRasterDataset& operator=(FRasterDataset&& Other) noexcept;
	
	void SetDataset(GDALDataset* InDataset);
	const GDALDataset* GetDataset() const { return OwnedDataset; }
	TOptional<FImagePipelineError> AddGeoreference();
	bool SetPointSamples();
	
	FGeoBounds Bounds;

protected:
	void CloseDataset();
	
private:
	GDALDataset* OwnedDataset = nullptr;
};

struct TERRAINDOWNLOADER_API FMosaicDataset : FRasterDataset
{
	FMosaicDataset() = default;
	virtual ~FMosaicDataset() override;
	FMosaicDataset(const FMosaicDataset&) = delete;
	FMosaicDataset& operator=(const FMosaicDataset&) = delete;
	FMosaicDataset(FMosaicDataset&& Other) noexcept = default;
	FMosaicDataset& operator=(FMosaicDataset&& Other) noexcept;
	
	// Retain the source datasets referenced by the VRT.
	TArray<FRasterDataset> SourceTiles;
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
	// Inherited from the cropped source raster, not from the user's requested bounds.
	FGeoBounds Bounds;
	int32 Width = 0;
	int32 Height = 0;
	FHeightEncoding Encoding;
};
