#include "Pipeline/ImagePipeline.h"
#include "Misc/Guid.h"
#include "Misc/ScopeExit.h"
THIRD_PARTY_INCLUDES_START
#include "gdal.h"
#include "cpl_vsi.h"
THIRD_PARTY_INCLUDES_END

FImagePipeline::FResult FImagePipeline::OpenTiles(const FBlockContext& Context)
{
    // Opening stage: decode bytes into independent writable MEM datasets.
    for (int32 Index = 0; Index < Tiles.Num(); ++Index)
    {
        if (Context.Cancellation.IsCancellationRequested()) return FResult::Cancelled();
        auto Error = PopulateRasterDataset(Tiles[Index].Raster, Tiles[Index], Context);
        if (Context.Cancellation.IsCancellationRequested()) return FResult::Cancelled();
        if (Error.IsSet()) return FResult::Failure(Error.GetValue());
        Tiles[Index].DownloadedBytes.Empty();
        Context.Progress.Report(static_cast<double>(Index + 1) / Tiles.Num(), TEXT("Decoded tile"));
    }
    return Context.Cancellation.IsCancellationRequested() ? FResult::Cancelled() : FResult::Success();
}

TOptional<FImagePipelineError> FImagePipeline::PopulateRasterDataset(FRasterDataset& Raster, const FTile& Tile, const FBlockContext& Context)
{
    if (Tile.DownloadedBytes.IsEmpty() || Raster.GetDataset())
        return FImagePipelineError{.Code = TEXT("InvalidTileBytes"), .Message = TEXT("Tile requires bytes and no existing dataset.")};
    const FString Path = TEXT("/vsimem/TerrainTile_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
    const FTCHARToUTF8 PathUtf8{*Path};
    VSILFILE* File = VSIFileFromMemBuffer(PathUtf8.Get(), const_cast<GByte*>(Tile.DownloadedBytes.GetData()), Tile.DownloadedBytes.Num(), FALSE);
    if (!File) return FImagePipelineError{.Code = TEXT("MemoryFileFailed"), .Message = TEXT("Cannot expose tile bytes to GDAL.")};
    VSIFCloseL(File);
    ON_SCOPE_EXIT { VSIUnlink(PathUtf8.Get()); };
    // Source is declared after unlink cleanup so it closes before the memory file disappears.
    FRasterDataset Source{static_cast<GDALDataset*>(GDALOpenEx(PathUtf8.Get(), GDAL_OF_RASTER | GDAL_OF_READONLY, nullptr, nullptr, nullptr))};
    if (!Source.GetDataset()) return FImagePipelineError{.Code = TEXT("TileDecodeFailed"), .Message = TEXT("Cannot decode tile bytes.")};
    const GDALDriverH Driver = GDALGetDatasetDriver(Source.GetDataset());
    if (Driver && FCStringAnsi::Strcmp(GDALGetDriverShortName(Driver), "MRF") == 0)
    {
        Source.Close();
        const char* Options[]{"DATATYPE=Float32", nullptr};
        Source = FRasterDataset{static_cast<GDALDataset*>(GDALOpenEx(PathUtf8.Get(), GDAL_OF_RASTER | GDAL_OF_READONLY, nullptr, Options, nullptr))};
    }
    if (!Source.GetDataset()) return FImagePipelineError{.Code = TEXT("TileDecodeFailed"), .Message = TEXT("Cannot decode LERC elevations.")};
    auto Cancellation = Context.Cancellation;
    FRasterDataset Writable{static_cast<GDALDataset*>(GDALCreateCopy(GDALGetDriverByName("MEM"), "", Source.GetDataset(), FALSE, nullptr,
        [](double, const char*, void* Data) -> int { return !static_cast<FCancellationToken*>(Data)->IsCancellationRequested(); }, &Cancellation))};
    if (Context.Cancellation.IsCancellationRequested()) return {};
    if (!Writable.GetDataset()) return FImagePipelineError{.Code = TEXT("MemoryRasterFailed"), .Message = TEXT("Cannot copy decoded tile into MEM.")};
    Raster = MoveTemp(Writable);
    return {};
}
