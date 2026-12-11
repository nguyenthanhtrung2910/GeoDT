#include "Blocks/PlanTiles.h"

#include <limits>
#include <cmath>

namespace
{
// pi * the EPSG:3857 sphere radius, in that CRS's meters.
constexpr double WorldHalf = 20037508.342789244;
}

FPlanTiles::FPlanTiles(FTileParams Params) : Params(MoveTemp(Params)) {}

TImagePipelineResult<FPlanTiles::FOutput> FPlanTiles::Execute(const FBlockContext& Context) const
{
    using FResult = TImagePipelineResult<FOutput>;
    if (Context.Cancellation.IsCancellationRequested()) return FResult::Cancelled();
    const FString ServiceUrl = Params.ServiceUrl.TrimStartAndEnd();
    if (ServiceUrl.IsEmpty() || Params.Level < 0 || Params.Level > 30)
        return FResult::Failure({
            .Code = TEXT("InvalidTileSettings"), 
            .Message = TEXT("A URL template and zoom 0..30 are required.")
        });

    FGeoBounds Converted{Params.Bounds};
    if (auto Error = Converted.ConvertToCRS(TEXT("EPSG:3857")); Error.IsSet())
        return FResult::Failure(Error.GetValue());
    auto RangeResult = CalculateTileRange(Converted, Params.Level);
    if (RangeResult.GetStatus() != EImagePipelineResultStatus::Success)
        return FResult::Failure(RangeResult.GetError());
    const auto [MinColumn, MaxColumn, MinRow, MaxRow] = RangeResult.TakeOutput();
    const int64 Count = (static_cast<int64>(MaxColumn) - MinColumn + 1) * (static_cast<int64>(MaxRow) - MinRow + 1);
    if (Count > MAX_int32)
        return FResult::Failure({
            .Code = TEXT("TooManyTiles"),
            .Message = TEXT("Tile range exceeds the array's capacity; reduce the area or zoom.")
        });

    FOutput TileDescriptors;
    TileDescriptors.Reserve(static_cast<int32>(Count));
    for (int32 Row = MinRow; Row <= MaxRow; ++Row)
    {
        for (int32 Column = MinColumn; Column <= MaxColumn; ++Column)
        {
            if (Context.Cancellation.IsCancellationRequested()) return FResult::Cancelled();
            auto& [Id, Url] = TileDescriptors.Emplace_GetRef();
            Id = {.Level = Params.Level, .Column = Column, .Row = Row};
            Url = ServiceUrl
                .Replace(TEXT("{z}"), *FString::FromInt(Params.Level), ESearchCase::CaseSensitive)
                .Replace(TEXT("{x}"), *FString::FromInt(Column), ESearchCase::CaseSensitive)
                .Replace(TEXT("{y}"), *FString::FromInt(Row), ESearchCase::CaseSensitive);
        }
    }
    Context.Progress.Report(1.0, TEXT("Created tile IDs and URLs"));
    return FResult::Success(MoveTemp(TileDescriptors));
}

TImagePipelineResult<FTileRange> FPlanTiles::CalculateTileRange(const FGeoBounds& Bounds, const int32 Zoom)
{
    using FResult = TImagePipelineResult<FTileRange>;
    if (!Bounds.IsValid() || Zoom < 0 || Zoom > 30)
        return FResult::Failure({
            .Code = TEXT("InvalidTileRequest"), .Message = TEXT("Valid EPSG:3857 bounds and zoom 0..30 are required.")
        });

    const double MinX = FMath::Max(Bounds.MinX, -WorldHalf);
    const double MinY = FMath::Max(Bounds.MinY, -WorldHalf);
    const double MaxX = FMath::Min(Bounds.MaxX, WorldHalf);
    const double MaxY = FMath::Min(Bounds.MaxY, WorldHalf);
    if (MinX >= MaxX || MinY >= MaxY)
        return FResult::Failure({
            .Code = TEXT("OutsideCoverage"), .Message = TEXT("Bounds do not intersect the Slippy world square.")
        });

    const int32 Count = 1 << Zoom;
    // These are the Slippy formulas after the longitude/latitude projection step.
    auto TilePosition = [Count](const double Coordinate)
    {
        const double Position = ((Coordinate + WorldHalf) / (2 * WorldHalf)) * Count;
        const double Nearest = std::round(Position);
        // Remove floating-point noise around exact tile boundaries.
        return FMath::Abs(Position - Nearest) <= 8 * std::numeric_limits<double>::epsilon() * Count
            ? Nearest : Position;
    };
    auto First = [Count](const double Position)
    {
        return static_cast<int32>(FMath::Clamp(std::floor(Position), 0.0, static_cast<double>(Count - 1)));
    };
    auto Last = [Count](const double Position)
    {
        return static_cast<int32>(FMath::Clamp(std::ceil(Position) - 1, 0.0, static_cast<double>(Count - 1)));
    };
    FTileRange Range{.MinColumn = First(TilePosition(MinX)), .MaxColumn = Last(TilePosition(MaxX)),
        .MinRow = First(TilePosition(-MaxY)), .MaxRow = Last(TilePosition(-MinY))};
    // A sub-pixel-width area can collapse to one boundary at floating-point precision.
    Range.MaxColumn = FMath::Max(Range.MinColumn, Range.MaxColumn);
    Range.MaxRow = FMath::Max(Range.MinRow, Range.MaxRow);
    return FResult::Success(Range);
}