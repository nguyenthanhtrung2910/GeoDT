#include "Blocks/GeoreferenceTiles.h"
#include "Pipeline/ImagePipeline.h"

THIRD_PARTY_INCLUDES_START
#include "gdal.h"
#include "ogr_spatialref.h"
THIRD_PARTY_INCLUDES_END

FGeoreferenceTiles::FGeoreferenceTiles(FImagePipeline& InPipeline, FGeoreferenceParams InParams)
    : IImagePipelineBlock{InPipeline}, Params{MoveTemp(InParams)} {}

TImagePipelineResult<void> FGeoreferenceTiles::Execute(const FBlockContext& Context) const
{
    using FResult = TImagePipelineResult<void>;
    auto& Input = Pipeline.Tiles;
    if (Context.Cancellation.IsCancellationRequested()) return FResult::Cancelled();
    for (int32 Index = 0; Index < Input.Num(); ++Index)
    {
        if (Context.Cancellation.IsCancellationRequested()) return FResult::Cancelled();
        FGeoBounds Bounds{};
        double Span{};
        if (auto Error = CalculateBoundsAndSpan(Bounds, Span, Input[Index].Id); Error.IsSet()) 
            return FResult::Failure(Error.GetValue());
        if (auto Error = AddGeoreference(Input[Index].Raster, Bounds, FVector2D{Span, Span}); Error.
            IsSet()) 
            return FResult::Failure(Error.GetValue());
        Context.Progress.Report(static_cast<double>(Index + 1) / Input.Num(), TEXT("Georeferenced tile"));
    }
    return FResult::Success();
}

TOptional<FImagePipelineError> FGeoreferenceTiles::CalculateBoundsAndSpan(FGeoBounds& Bounds, double& Span, const FElevationTileId& Id)
{
    if (Id.Level < 0 || Id.Level > 30 || Id.Column < 0 || Id.Row < 0
        || Id.Column >= (static_cast<int64>(1) << Id.Level) || Id.Row >= (static_cast<int64>(1) << Id.Level))
        return FImagePipelineError{
            .Code = TEXT("InvalidTileId"), .Message = TEXT("Tile ID is outside the standard Slippy grid.")
        };
    // Standard Slippy world half-width, in EPSG:3857's coordinate units (meters).
    constexpr double WorldHalf = 20037508.342789244;
    Span = (2 * WorldHalf) / static_cast<double>(static_cast<int64>(1) << Id.Level);
    Bounds = {
        .CoordinateReferenceSystem = TEXT("EPSG:3857"),
        .MinX = -WorldHalf + Id.Column * Span,
        .MinY = WorldHalf - (static_cast<int64>(Id.Row) + 1) * Span,
        .MaxX = -WorldHalf + (static_cast<int64>(Id.Column) + 1) * Span,
        .MaxY = WorldHalf - Id.Row * Span
    };
    return {};
}


TOptional<FImagePipelineError> FGeoreferenceTiles::AddGeoreference(FRasterDataset& Raster, const FGeoBounds& Bounds,
    const FVector2D& Span) const
{
    GDALDataset* Dataset{Raster.GetDataset()};
    if (!Dataset || !Bounds.IsValid())
        return FImagePipelineError{
            .Code = TEXT("InvalidTileState"), .Message = TEXT("Georeferencing requires a dataset and valid bounds.")
        };
    const int32 Width = GDALGetRasterXSize(Dataset);
    const int32 Height = GDALGetRasterYSize(Dataset);
    const bool bSharedEdge = Params.PixelLayout == ETilePixelLayout::SharedEdgeSamples;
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
        return FImagePipelineError{
            .Code = TEXT("InvalidRasterSpan"), .Message = TEXT("Raster spans must be finite and positive in CRS units.")
        };
    const double ResolutionX = Span.X / (Width - (bSharedEdge ? 1 : 0));
    const double ResolutionY = Span.Y / (Height - (bSharedEdge ? 1 : 0));
    const double Transform[6] = {Bounds.MinX - (bSharedEdge ? ResolutionX / 2 : 0), ResolutionX, 0,
        Bounds.MaxY + (bSharedEdge ? ResolutionY / 2 : 0), 0, -ResolutionY};
    if (GDALSetSpatialRef(Dataset, &SpatialReference) != CE_None
        || GDALSetGeoTransform(Dataset, Transform) != CE_None
        || GDALSetMetadataItem(Dataset, "AREA_OR_POINT", bSharedEdge ? "Point" : "Area", nullptr) != CE_None)
        return FImagePipelineError{
            .Code = TEXT("GeoreferenceFailed"), .Message = TEXT("Cannot assign the tile CRS and geotransform.")
        };
    return {};
}

