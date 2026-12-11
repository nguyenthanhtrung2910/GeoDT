#include "Pipeline/BlockIOs.h"
#include <memory>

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

TOptional<FImagePipelineError> FGeoBounds::ConvertToCRS(const FString& TargetCRS)
{
	if (!IsValid())
		return FImagePipelineError{
			.Code = TEXT("InvalidBounds"), .Message = TEXT("Valid bounds with a source CRS are required.")
		};
	const FString TargetName = TargetCRS.TrimStartAndEnd();
	OGRSpatialReference Source, Target;
	if (TargetName.IsEmpty()
		|| Source.SetFromUserInput(TCHAR_TO_UTF8(*CoordinateReferenceSystem)) != OGRERR_NONE
		|| Target.SetFromUserInput(TCHAR_TO_UTF8(*TargetName)) != OGRERR_NONE)
		return FImagePipelineError{
			.Code = TEXT("InvalidCRS"), .Message = TEXT("Cannot parse the source or target CRS.")
		};
	if ((!Source.IsGeographic() && !Source.IsProjected()) || (!Target.IsGeographic() && !Target.IsProjected()))
		return FImagePipelineError{
			.Code = TEXT("UnsupportedCRS"), .Message = TEXT("Bounds require geographic or projected horizontal CRSs.")
		};
	
	Source.SetAxisMappingStrategy(OAMS_TRADITIONAL_GIS_ORDER);
	Target.SetAxisMappingStrategy(OAMS_TRADITIONAL_GIS_ORDER);
	double ConvertedMinX{MinX};
	double ConvertedMinY{MinY};
	double ConvertedMaxX{MaxX};
	double ConvertedMaxY{MaxY};
	if (!Source.IsSame(&Target))
	{
		const std::unique_ptr<OGRCoordinateTransformation, decltype(&OCTDestroyCoordinateTransformation)> Transform(
			OGRCreateCoordinateTransformation(&Source, &Target), &OCTDestroyCoordinateTransformation);
		// Sample along the edges because transforming only corners can miss curved extrema.
		if (!Transform || !Transform->TransformBounds(MinX, MinY, MaxX, MaxY,
		                                              &ConvertedMinX, &ConvertedMinY, &ConvertedMaxX, &ConvertedMaxY, 21))
			return FImagePipelineError{
				.Code = TEXT("TransformationFailed"),
				.Message = TEXT("Cannot express these bounds as one ordered rectangle in the target CRS.")
			};
	}
	// Commit coordinates and CRS only after transformation and validation succeed.
	MinX = ConvertedMinX;
	MinY = ConvertedMinY;
	MaxX = ConvertedMaxX;
	MaxY = ConvertedMaxY;
	CoordinateReferenceSystem = TargetName;
	return {};
}

FRasterDataset::~FRasterDataset()
{
	CloseDataset();
}

void FRasterDataset::CloseDataset()
{
	Close();
}

TOptional<FImagePipelineError> FRasterDataset::Close()
{
	GDALDataset* Dataset{OwnedDataset};
	OwnedDataset = nullptr;
	if (Dataset && GDALClose(Dataset) != CE_None)
		return FImagePipelineError{.Code = TEXT("DatasetCloseFailed"), .Message = TEXT("Cannot finalize the GDAL dataset.")};
	return {};
}

FRasterDataset::FRasterDataset(FRasterDataset&& Other) noexcept
	: OwnedDataset(Other.OwnedDataset)
{
	Other.OwnedDataset = nullptr;
}

FRasterDataset& FRasterDataset::operator=(FRasterDataset&& Other) noexcept
{
	if (this != &Other)
	{
		CloseDataset();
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

// ReSharper disable once CppMemberFunctionMayBeConst

bool FRasterDataset::SetPointSamples()
{
	return OwnedDataset && GDALSetMetadataItem(OwnedDataset, "AREA_OR_POINT", "Point", nullptr) == CE_None;
}

bool FRasterDataset::CopyAreaOrPoint(const FRasterDataset& Source)
{
	return OwnedDataset && Source.OwnedDataset && GDALSetMetadataItem(OwnedDataset,
		"AREA_OR_POINT", GDALGetMetadataItem(Source.OwnedDataset, "AREA_OR_POINT", nullptr), nullptr) == CE_None;
}

TOptional<FImagePipelineError> FRasterDataset::AddGeoreference(const FGeoBounds& Bounds, const ETilePixelLayout PixelLayout) const
{
	return AddGeoreference(Bounds, FVector2D{Bounds.MaxX - Bounds.MinX, Bounds.MaxY - Bounds.MinY}, PixelLayout);
}

TOptional<FImagePipelineError> FRasterDataset::AddGeoreference(const FGeoBounds& Bounds,
    const FVector2D& Span, const ETilePixelLayout PixelLayout) const
{
    if (!OwnedDataset || !Bounds.IsValid())
        return FImagePipelineError{
            .Code = TEXT("InvalidTileState"), .Message = TEXT("Georeferencing requires a dataset and valid bounds.")
        };
    const int32 Width = GDALGetRasterXSize(OwnedDataset);
    const int32 Height = GDALGetRasterYSize(OwnedDataset);
    const bool bSharedEdge = PixelLayout == ETilePixelLayout::SharedEdgeSamples;
    if (Width < (bSharedEdge ? 2 : 1) || Height < (bSharedEdge ? 2 : 1))
        return FImagePipelineError{
            .Code = TEXT("InvalidRasterSize"),
            .Message = TEXT("Shared-edge grids require two samples per axis; images require at least one pixel.")
        };

    OGRSpatialReference SpatialReference;
    if (SpatialReference.SetFromUserInput(TCHAR_TO_UTF8(*Bounds.CoordinateReferenceSystem)) != OGRERR_NONE)
        return FImagePipelineError{.Code = TEXT("InvalidCRS"), .Message = TEXT("Cannot initialize the tile CRS.")};
    SpatialReference.SetAxisMappingStrategy(OAMS_TRADITIONAL_GIS_ORDER);
    // Shared-edge sample centers include both boundaries, requiring a half-pixel
    // margin. Normal image pixels instead fill the tile footprint edge to edge.
    if (!FMath::IsFinite(Span.X) || !FMath::IsFinite(Span.Y) || Span.X <= 0 || Span.Y <= 0)
        return FImagePipelineError{.Code = TEXT("InvalidRasterSpan"), .Message = TEXT("Raster spans must be finite and positive in CRS units.")};
    const double ResolutionX = Span.X / (Width - (bSharedEdge ? 1 : 0));
    const double ResolutionY = Span.Y / (Height - (bSharedEdge ? 1 : 0));
    const double Transform[6] = {Bounds.MinX - (bSharedEdge ? ResolutionX / 2 : 0), ResolutionX, 0,
        Bounds.MaxY + (bSharedEdge ? ResolutionY / 2 : 0), 0, -ResolutionY};
    if (GDALSetSpatialRef(OwnedDataset, &SpatialReference) != CE_None
        || GDALSetGeoTransform(OwnedDataset, Transform) != CE_None
        || GDALSetMetadataItem(OwnedDataset, "AREA_OR_POINT", bSharedEdge ? "Point" : "Area", nullptr) != CE_None)
        return FImagePipelineError{
            .Code = TEXT("GeoreferenceFailed"), .Message = TEXT("Cannot assign the tile CRS and geotransform.")
        };
    return {};
}

TImagePipelineResult<FGeoBounds> FRasterDataset::GetBounds() const
{
    using FResult = TImagePipelineResult<FGeoBounds>;
    double Transform[6];
    if (!OwnedDataset || !GDALGetSpatialRef(OwnedDataset)
        || GDALGetGeoTransform(OwnedDataset, Transform) != CE_None)
        return FResult::Failure({
	        .Code = TEXT("MissingGeoreference"),
	        .Message = TEXT("Bounds require a dataset with a CRS and geotransform.")
        });
    const int32 Width = GDALGetRasterXSize(OwnedDataset);
    const int32 Height = GDALGetRasterYSize(OwnedDataset);
    if (Width <= 0 || Height <= 0)
        return FResult::Failure({
	        .Code = TEXT("InvalidRasterSize"), .Message = TEXT("Bounds require nonempty raster dimensions.")
        });
    FGeoBounds Result;
    Result.CoordinateReferenceSystem = UTF8_TO_TCHAR(GDALGetProjectionRef(OwnedDataset));
    // Include every corner so rotated and sheared geotransforms are handled too.
    const double PixelX[] = {0, static_cast<double>(Width), 0, static_cast<double>(Width)};
    const double PixelY[] = {0, 0, static_cast<double>(Height), static_cast<double>(Height)};
    for (int32 Index = 0; Index < 4; ++Index)
    {
        double X, Y;
        GDALApplyGeoTransform(Transform, PixelX[Index], PixelY[Index], &X, &Y);
        if (!FMath::IsFinite(X) || !FMath::IsFinite(Y))
            return FResult::Failure({
	            .Code = TEXT("InvalidRasterBounds"), .Message = TEXT("Raster corners must be finite.")
            });
        if (Index == 0) { Result.MinX = Result.MaxX = X; Result.MinY = Result.MaxY = Y; }
        else
        {
            Result.MinX = FMath::Min(Result.MinX, X);
            Result.MinY = FMath::Min(Result.MinY, Y);
            Result.MaxX = FMath::Max(Result.MaxX, X);
            Result.MaxY = FMath::Max(Result.MaxY, Y);
        }
    }
    if (!Result.IsValid())
        return FResult::Failure({
	        .Code = TEXT("InvalidRasterBounds"), .Message = TEXT("Raster bounds must form a valid rectangle.")
        });
    return FResult::Success(MoveTemp(Result));
}

FRasterDataset::FRasterDataset(GDALDataset* Dataset) : OwnedDataset{Dataset} {}

FMosaicDataset::FMosaicDataset(GDALDataset* Dataset, TArray<FRasterDataset> InSourceTiles)
    : FRasterDataset{Dataset}, SourceTiles{MoveTemp(InSourceTiles)} {}
