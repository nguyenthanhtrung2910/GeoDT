#include "Blocks/OpenTiles.h"
#include "Pipeline/ImagePipeline.h"
#include "Misc/Guid.h"
#include "Misc/ScopeExit.h"
#include "Pipeline/ImagePipelineResult.h"

THIRD_PARTY_INCLUDES_START
#include "gdal.h"
#include "cpl_vsi.h"
THIRD_PARTY_INCLUDES_END

FOpenTiles::FOpenTiles(FImagePipeline& InPipeline) : IImagePipelineBlock{InPipeline} {}

TImagePipelineResult<void> FOpenTiles::Execute(const FBlockContext& Context) const
{
    using FResult = TImagePipelineResult<void>;
    auto& Input = Pipeline.Tiles;
    if (Context.Cancellation.IsCancellationRequested()) return FResult::Cancelled();
    for (int32 Index = 0; Index < Input.Num(); ++Index)
    {
        if (Context.Cancellation.IsCancellationRequested()) return FResult::Cancelled();
        auto Error = PopulateRasterDataset(Input[Index].Raster, Input[Index], Context);
        if (Context.Cancellation.IsCancellationRequested()) return FResult::Cancelled();
        if (Error.IsSet()) return FResult::Failure(Error.GetValue());
        Input[Index].DownloadedBytes.Empty(); // The independent MEM dataset now owns the pixels.
        Context.Progress.Report(static_cast<double>(Index + 1) / Input.Num(), TEXT("Decoded tile"));
    }
    return FResult::Success();
}

TOptional<FImagePipelineError> FOpenTiles::PopulateRasterDataset(FRasterDataset& Tile, const FTile& Bytes, const FBlockContext& Context)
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

    const FString Path = TEXT("/vsimem/GeoDTTile_") + FGuid::NewGuid().ToString() + TEXT(".tile");
    const FTCHARToUTF8 PathUtf8(*Path);
    // Borrow the Unreal-owned array only while decoding the source.
    VSILFILE* File = VSIFileFromMemBuffer(PathUtf8.Get(), const_cast<uint8*>(Bytes.DownloadedBytes.GetData()),
        Bytes.DownloadedBytes.Num(), FALSE);
    if (!File)
        return FImagePipelineError{
            .Code = TEXT("MemoryFileFailed"), .Message = TEXT("Cannot register the tile buffer in /vsimem/.")
        };
    VSIFCloseL(File);
    // Declare cleanup before the dataset owners: reverse destruction order closes
    // Source before unlinking the memory file, on every return path.
    ON_SCOPE_EXIT { VSIUnlink(PathUtf8.Get()); };
    
    const char* Drivers[] = {"MRF", "JPEG", "PNG", nullptr};
    const GDALDriverH Driver = GDALIdentifyDriverEx(PathUtf8.Get(), GDAL_OF_RASTER, Drivers, nullptr);
    // MRF reads standalone LERC. LERC1 defaults to Byte unless overridden;
    // LERC2 carries its own pixel type. Image drivers retain their native types.
    const char* Options[] = {"DATATYPE=Float32", nullptr};
    const bool bLerc = Driver && FCStringAnsi::Strcmp(GDALGetDriverShortName(Driver), "MRF") == 0;
    const FRasterDataset Source{static_cast<GDALDataset*>(GDALOpenEx(
        PathUtf8.Get(), GDAL_OF_RASTER | GDAL_OF_READONLY, Drivers, bLerc ? Options : nullptr, nullptr))};
    if (!Source.GetDataset())
        return FImagePipelineError{
            .Code = TEXT("TileDecodeFailed"),
            .Message = TEXT("Cannot decode tile as LERC, JPEG or PNG; verify its bytes and GDAL driver support.")
        };

    auto Cancellation = Context.Cancellation;
    FRasterDataset Writable{static_cast<GDALDataset*>(GDALCreateCopy(
        MemoryDriver, "", const_cast<GDALDataset*>(Source.GetDataset()), FALSE, nullptr,
        [](double, const char*, void* UserData) -> int
        {
            return !static_cast<FCancellationToken*>(UserData)->IsCancellationRequested();
        }, &Cancellation))};
    if (Context.Cancellation.IsCancellationRequested())
        return {}; // Execute observes cancellation; local owners release both datasets.
    if (!Writable.GetDataset())
        return FImagePipelineError{
            .Code = TEXT("MemoryRasterFailed"), .Message = TEXT("Cannot copy the decoded tile into a MEM dataset.")
        };
    Tile = MoveTemp(Writable);
    return {};
}

