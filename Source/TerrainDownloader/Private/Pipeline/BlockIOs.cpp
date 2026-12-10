#include "Pipeline/BlockIOs.h"

THIRD_PARTY_INCLUDES_START
#include "gdal.h"
#include "ogr_spatialref.h"
THIRD_PARTY_INCLUDES_END

FGeoBounds FGeoArea::ToBounds() const
{
	return {.CoordinateReferenceSystem = CoordinateReferenceSystem,
		.MinX = CenterX - HalfExtentX, .MinY = CenterY - HalfExtentY,
		.MaxX = CenterX + HalfExtentX, .MaxY = CenterY + HalfExtentY};
}

FRasterDataset::~FRasterDataset()
{
	CloseDataset();
}

void FRasterDataset::CloseDataset()
{
	if (OwnedDataset) GDALClose(OwnedDataset);
	OwnedDataset = nullptr;
}

FRasterDataset::FRasterDataset(FRasterDataset&& Other) noexcept
	: Bounds(MoveTemp(Other.Bounds)), OwnedDataset(Other.OwnedDataset)
{
	Other.OwnedDataset = nullptr;
}

FRasterDataset& FRasterDataset::operator=(FRasterDataset&& Other) noexcept
{
	if (this != &Other)
	{
		CloseDataset();
		Bounds = MoveTemp(Other.Bounds);
		OwnedDataset = Other.OwnedDataset;
		Other.OwnedDataset = nullptr;
	}
	return *this;
}

FMosaicDataset::~FMosaicDataset()
{
	// Close our VRT before releasing the source tiles that it references.
	CloseDataset();
}

FMosaicDataset& FMosaicDataset::operator=(FMosaicDataset&& Other) noexcept
{
	if (this != &Other)
	{
		FRasterDataset::operator=(MoveTemp(Other));
		SourceTiles = MoveTemp(Other.SourceTiles);
	}
	return *this;
}

bool FGeoArea::IsValid() const
{
	return !CoordinateReferenceSystem.TrimStartAndEnd().IsEmpty()
		&& FMath::IsFinite(CenterX) && FMath::IsFinite(CenterY)
		&& FMath::IsFinite(HalfExtentX) && FMath::IsFinite(HalfExtentY)
		&& HalfExtentX > 0.0 && HalfExtentY > 0.0
		&& FMath::IsFinite(CenterX - HalfExtentX) && FMath::IsFinite(CenterX + HalfExtentX)
		&& FMath::IsFinite(CenterY - HalfExtentY) && FMath::IsFinite(CenterY + HalfExtentY)
		&& CenterX - HalfExtentX < CenterX + HalfExtentX
		&& CenterY - HalfExtentY < CenterY + HalfExtentY;
}

bool FGeoBounds::IsValid() const
{
	return !CoordinateReferenceSystem.TrimStartAndEnd().IsEmpty()
		&& FMath::IsFinite(MinX) && FMath::IsFinite(MinY)
		&& FMath::IsFinite(MaxX) && FMath::IsFinite(MaxY)
		&& MinX < MaxX && MinY < MaxY;
}

void FRasterDataset::SetDataset(GDALDataset* InDataset)
{
	if (OwnedDataset == InDataset) return;
	CloseDataset();
	OwnedDataset = InDataset;
}

// ReSharper disable once CppMemberFunctionMayBeConst
bool FRasterDataset::SetPointSamples()
{
	return OwnedDataset && GDALSetMetadataItem(OwnedDataset, "AREA_OR_POINT", "Point", nullptr) == CE_None;
}

TOptional<FImagePipelineError> FRasterDataset::AddGeoreference()
{
    if (!OwnedDataset || !Bounds.IsValid())
        return FImagePipelineError{
            .Code = TEXT("InvalidTileState"), .Message = TEXT("Georeferencing requires a dataset and valid bounds.")
        };
    const int32 Width = GDALGetRasterXSize(OwnedDataset);
    const int32 Height = GDALGetRasterYSize(OwnedDataset);
    if (Width < 2 || Height < 2)
        return FImagePipelineError{
            .Code = TEXT("InvalidElevationGrid"),
            .Message = TEXT("Elevation tiles require at least two samples per axis.")
        };

    OGRSpatialReference SpatialReference;
    if (SpatialReference.SetFromUserInput(TCHAR_TO_UTF8(*Bounds.CoordinateReferenceSystem)) != OGRERR_NONE)
        return FImagePipelineError{.Code = TEXT("InvalidCRS"), .Message = TEXT("Cannot initialize the tile CRS.")};
    SpatialReference.SetAxisMappingStrategy(OAMS_TRADITIONAL_GIS_ORDER);
    // Edge samples are shared. GDAL's transform addresses pixel corners, so extend
    // half a sample beyond the footprint to place pixel centers on the boundaries.
    const double ResolutionX = (Bounds.MaxX - Bounds.MinX) / (Width - 1);
    const double ResolutionY = (Bounds.MaxY - Bounds.MinY) / (Height - 1);
    const double Transform[6] = {Bounds.MinX - ResolutionX / 2, ResolutionX, 0,
        Bounds.MaxY + ResolutionY / 2, 0, -ResolutionY};
    if (GDALSetSpatialRef(OwnedDataset, &SpatialReference) != CE_None
        || GDALSetGeoTransform(OwnedDataset, Transform) != CE_None
        || !SetPointSamples())
        return FImagePipelineError{
            .Code = TEXT("GeoreferenceFailed"), .Message = TEXT("Cannot assign the tile CRS and geotransform.")
        };
    return {};
}
