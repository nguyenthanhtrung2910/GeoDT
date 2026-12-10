#include "Blocks/OpenTiles.h"
#include "Misc/Guid.h"
#include "Misc/ScopeExit.h"
#include "Pipeline/ImagePipelineResult.h"

THIRD_PARTY_INCLUDES_START
#include "gdal.h"
#include "cpl_vsi.h"
THIRD_PARTY_INCLUDES_END

TImagePipelineResult<FOpenTiles::FOutput> FOpenTiles::Execute(FInput Input, const FBlockContext& Context)
{
    using FResult = TImagePipelineResult<FOutput>;
    if (Context.Cancellation.IsCancellationRequested()) return FResult::Cancelled();
    FOutput Output;
    Output.Reserve(Input.Num());
    for (int32 Index = 0; Index < Input.Num(); ++Index)
    {
        if (Context.Cancellation.IsCancellationRequested()) return FResult::Cancelled();
        FRasterDataset& Tile = Output.Emplace_GetRef();
        if (auto Error = FillBounds(Tile, Input[Index].Id); Error.IsSet()) 
            return FResult::Failure(Error.GetValue());
        auto DatasetError = FillDataset(Tile, Input[Index], Context);
        if (Context.Cancellation.IsCancellationRequested()) 
            return FResult::Cancelled();
        if (DatasetError.IsSet()) return FResult::Failure(DatasetError.GetValue());
        if (auto Error = Tile.AddGeoreference(); Error.IsSet()) 
            return FResult::Failure(Error.GetValue());
        Input[Index].DownloadedBytes.Empty();
        Context.Progress.Report(static_cast<double>(Index + 1) / Input.Num(), TEXT("Decoded and georeferenced tile"));
    }
    return FResult::Success(MoveTemp(Output));
}

TOptional<FImagePipelineError> FOpenTiles::FillDataset(FRasterDataset& Tile, FTileBytes& Bytes, const FBlockContext& Context)
{
    if (Bytes.DownloadedBytes.IsEmpty() || Tile.GetDataset())
        return FImagePipelineError{
            .Code = TEXT("InvalidTileBytes"), .Message = TEXT("Tile requires downloaded bytes and no existing dataset.")
        };
    const GDALDriverH MemoryDriver = GDALGetDriverByName("MEM");
    if (!MemoryDriver)
        return FImagePipelineError{
            .Code = TEXT("MissingMEMDriver"), .Message = TEXT("GDAL MEM driver is unavailable.")
        };

    const FString Path = TEXT("/vsimem/GeoDTTile_") + FGuid::NewGuid().ToString() + TEXT(".lerc");
    const FTCHARToUTF8 PathUtf8(*Path);
    // Borrow the Unreal-owned array only while decoding the source.
    VSILFILE* File = VSIFileFromMemBuffer(PathUtf8.Get(), Bytes.DownloadedBytes.GetData(),
        Bytes.DownloadedBytes.Num(), FALSE);
    if (!File)
        return FImagePipelineError{
            .Code = TEXT("MemoryFileFailed"), .Message = TEXT("Cannot register the tile buffer in /vsimem/.")
        };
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
        return FImagePipelineError{
            .Code = TEXT("TileDecodeFailed"),
            .Message = TEXT("Tile is not readable LERC data; verify the GDAL MRF/LERC support.")
        };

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
        return FImagePipelineError{
            .Code = TEXT("MemoryRasterFailed"), .Message = TEXT("Cannot copy the decoded tile into a MEM dataset.")
        };
    // The MEM dataset owns decoded pixels independently of the source file and bytes.
    Tile.SetDataset(static_cast<GDALDataset*>(Writable));
    return {};
}

TOptional<FImagePipelineError> FOpenTiles::FillBounds(FRasterDataset& Tile, const FElevationTileId& Id)
{
    if (Id.Level < 0 || Id.Level > 30 || Id.Column < 0 || Id.Row < 0
        || Id.Column >= (static_cast<int64>(1) << Id.Level) || Id.Row >= (static_cast<int64>(1) << Id.Level))
        return FImagePipelineError{
            .Code = TEXT("InvalidTileId"), .Message = TEXT("Tile ID is outside the standard Slippy grid.")
        };
    // Standard Slippy world half-width, in EPSG:3857's coordinate units (meters).
    constexpr double WorldHalf = 20037508.342789244;
    const double Span = (2 * WorldHalf) / static_cast<double>(static_cast<int64>(1) << Id.Level);
    Tile.Bounds = {
        .CoordinateReferenceSystem = TEXT("EPSG:3857"),
        .MinX = -WorldHalf + Id.Column * Span,
        .MinY = WorldHalf - (static_cast<int64>(Id.Row) + 1) * Span,
        .MaxX = -WorldHalf + (static_cast<int64>(Id.Column) + 1) * Span,
        .MaxY = WorldHalf - Id.Row * Span
    };
    return {};
}

