#include "Stages/OpenTiles.h"
#include "Misc/Guid.h"
#include "Misc/ScopeExit.h"

THIRD_PARTY_INCLUDES_START
#include "gdal.h"
#include "cpl_vsi.h"
#include "ogr_spatialref.h"
THIRD_PARTY_INCLUDES_END

TTerrainResult<FOpenTiles::FOutput> FOpenTiles::Execute(FInput Input, const FStageContext& Context)
{
    using FResult = TTerrainResult<FOutput>;
    if (Context.Cancellation.IsCancellationRequested()) return FResult::Cancelled();
    for (int32 Index = 0; Index < Input.Num(); ++Index)
    {
        if (Context.Cancellation.IsCancellationRequested()) return FResult::Cancelled();
        FTile& Tile = Input[Index];
        if (auto Error = FillBounds(Tile); Error.IsSet()) return FResult::Failure(Error.GetValue());
        auto DatasetError = FillDataset(Tile, Context);
        if (Context.Cancellation.IsCancellationRequested()) return FResult::Cancelled();
        if (DatasetError.IsSet()) return FResult::Failure(DatasetError.GetValue());
        if (auto Error = AddGeoreference(Tile); Error.IsSet()) return FResult::Failure(Error.GetValue());
        Context.Progress.Report(static_cast<double>(Index + 1) / Input.Num(), TEXT("Decoded and georeferenced tile"));
    }
    return FResult::Success(MoveTemp(Input));
}

TOptional<FTerrainError> FOpenTiles::FillDataset(FTile& Tile, const FStageContext& Context)
{
    if (Tile.DownloadedBytes.IsEmpty() || Tile.Dataset)
        return FTerrainError{.Code = TEXT("InvalidTileBytes"), .Message = TEXT("Tile requires downloaded bytes and no existing dataset.")};
    const GDALDriverH MemoryDriver = GDALGetDriverByName("MEM");
    if (!MemoryDriver)
        return FTerrainError{.Code = TEXT("MissingMEMDriver"), .Message = TEXT("GDAL MEM driver is unavailable.")};

    const FString Path = TEXT("/vsimem/GeoDTTile_") + FGuid::NewGuid().ToString() + TEXT(".lerc");
    const FTCHARToUTF8 PathUtf8(*Path);
    // Borrow the Unreal-owned array only while decoding the source.
    VSILFILE* File = VSIFileFromMemBuffer(PathUtf8.Get(), Tile.DownloadedBytes.GetData(),
        Tile.DownloadedBytes.Num(), FALSE);
    if (!File)
        return FTerrainError{.Code = TEXT("MemoryFileFailed"), .Message = TEXT("Cannot register the tile buffer in /vsimem/.")};
    VSIFCloseL(File);
    GDALDatasetH Source = nullptr;
    ON_SCOPE_EXIT
    {
        if (Source) GDALClose(Source);
        VSIUnlink(PathUtf8.Get());
    };
    const char* Drivers[] = {"MRF", nullptr};
    // LERC1 otherwise defaults to Byte. LERC2 carries its own pixel type.
    const char* Options[] = {"DATATYPE=Float32", nullptr};
    Source = GDALOpenEx(PathUtf8.Get(), GDAL_OF_RASTER | GDAL_OF_READONLY, Drivers, Options, nullptr);
    if (!Source)
        return FTerrainError{.Code = TEXT("TileDecodeFailed"), .Message = TEXT("Tile is not readable LERC data; verify the GDAL MRF/LERC support.")};

    auto Cancellation = Context.Cancellation;
    const GDALDatasetH Writable = GDALCreateCopy(MemoryDriver, "", Source, FALSE, nullptr,
        [](double, const char*, void* UserData) -> int
        {
            return !static_cast<FCancellationToken*>(UserData)->IsCancellationRequested();
        }, &Cancellation);
    if (Context.Cancellation.IsCancellationRequested())
    {
        if (Writable) GDALClose(Writable);
        return {}; // Execute observes cancellation before using the dataset.
    }
    if (!Writable)
        return FTerrainError{.Code = TEXT("MemoryRasterFailed"), .Message = TEXT("Cannot copy the decoded tile into a MEM dataset.")};
    // The MEM dataset owns decoded pixels independently of the source file and bytes.
    Tile.Dataset = static_cast<GDALDataset*>(Writable);
    return {};
}

TOptional<FTerrainError> FOpenTiles::FillBounds(FTile& Tile)
{
    if (Tile.Id.Level < 0 || Tile.Id.Level > 30 || Tile.Id.Column < 0 || Tile.Id.Row < 0
        || Tile.Id.Column >= (static_cast<int64>(1) << Tile.Id.Level) || Tile.Id.Row >= (static_cast<int64>(1) << Tile.Id.Level))
        return FTerrainError{.Code = TEXT("InvalidTileId"), .Message = TEXT("Tile ID is outside the standard Slippy grid.")};
    // Standard Slippy world half-width, in EPSG:3857's coordinate units (meters).
    constexpr double WorldHalf = 20037508.342789244;
    const double Span = (2 * WorldHalf) / static_cast<double>(static_cast<int64>(1) << Tile.Id.Level);
    Tile.Bounds = {
        .CoordinateReferenceSystem = TEXT("EPSG:3857"),
        .MinX = -WorldHalf + Tile.Id.Column * Span,
        .MinY = WorldHalf - (static_cast<int64>(Tile.Id.Row) + 1) * Span,
        .MaxX = -WorldHalf + (static_cast<int64>(Tile.Id.Column) + 1) * Span,
        .MaxY = WorldHalf - Tile.Id.Row * Span
    };
    return {};
}

TOptional<FTerrainError> FOpenTiles::AddGeoreference(FTile& Tile)
{
    if (!Tile.Dataset || !Tile.Bounds.IsValid())
        return FTerrainError{.Code = TEXT("InvalidTileState"), .Message = TEXT("Georeferencing requires a dataset and valid bounds.")};
    const int32 Width = GDALGetRasterXSize(Tile.Dataset);
    const int32 Height = GDALGetRasterYSize(Tile.Dataset);
    if (Width < 2 || Height < 2)
        return FTerrainError{.Code = TEXT("InvalidElevationGrid"), .Message = TEXT("Elevation tiles require at least two samples per axis.")};

    OGRSpatialReference SpatialReference;
    if (SpatialReference.SetFromUserInput(TCHAR_TO_UTF8(*Tile.Bounds.CoordinateReferenceSystem)) != OGRERR_NONE)
        return FTerrainError{.Code = TEXT("InvalidCRS"), .Message = TEXT("Cannot initialize the tile CRS.")};
    SpatialReference.SetAxisMappingStrategy(OAMS_TRADITIONAL_GIS_ORDER);
    // Edge samples are shared. GDAL's transform addresses pixel corners, so extend
    // half a sample beyond the footprint to place pixel centers on the boundaries.
    const double ResolutionX = (Tile.Bounds.MaxX - Tile.Bounds.MinX) / (Width - 1);
    const double ResolutionY = (Tile.Bounds.MaxY - Tile.Bounds.MinY) / (Height - 1);
    const double Transform[6] = {Tile.Bounds.MinX - ResolutionX / 2, ResolutionX, 0,
        Tile.Bounds.MaxY + ResolutionY / 2, 0, -ResolutionY};
    if (GDALSetSpatialRef(Tile.Dataset, &SpatialReference) != CE_None
        || GDALSetGeoTransform(Tile.Dataset, Transform) != CE_None
        || GDALSetMetadataItem(Tile.Dataset, "AREA_OR_POINT", "Point", nullptr) != CE_None)
        return FTerrainError{.Code = TEXT("GeoreferenceFailed"), .Message = TEXT("Cannot assign the tile CRS and geotransform.")};
    return {};
}
