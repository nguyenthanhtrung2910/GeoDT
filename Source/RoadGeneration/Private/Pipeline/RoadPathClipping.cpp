#include "Pipeline/RoadPathClipping.h"
#include "Pipeline/RoadPipeline.h"

bool ClipRoadSegment(const FVector& Start, const FVector& End, const FBox2D& Bounds,
    FVector& ClippedStart, FVector& ClippedEnd)
{
    double Enter = 0.0;
    double Leave = 1.0;
    const FVector Delta{End - Start};
    for (int32 Axis = 0; Axis < 2; ++Axis)
    {
        if (FMath::Abs(Delta[Axis]) <= UE_DOUBLE_SMALL_NUMBER)
        {
            if (Start[Axis] < Bounds.Min[Axis] || Start[Axis] > Bounds.Max[Axis]) return false;
            continue;
        }
        const double A{(Bounds.Min[Axis] - Start[Axis]) / Delta[Axis]};
        const double B{(Bounds.Max[Axis] - Start[Axis]) / Delta[Axis]};
        Enter = FMath::Max(Enter, FMath::Min(A, B));
        Leave = FMath::Min(Leave, FMath::Max(A, B));
        if (Enter >= Leave) return false;
    }
    ClippedStart = Start + Delta * Enter;
    ClippedEnd = Start + Delta * Leave;
    return !ClippedStart.Equals(ClippedEnd, UE_DOUBLE_SMALL_NUMBER);
}

TArray<FRoadSplinePath> ClipRoadPath(const FRoadSplinePath& Path, const FBox2D& Bounds)
{
    TArray<FRoadSplinePath> Result{};
    if (!Bounds.bIsValid || Path.Points.Num() < 2) return Result;
    // Preserve original nodes and loop representation when no clipping is needed.
    bool bAllInside = true;
    for (const FVector& Point : Path.Points)
        bAllInside &= Bounds.IsInsideOrOn(FVector2D{Point.X, Point.Y});
    if (bAllInside)
    {
        Result.Add(Path);
        return Result;
    }
    const int32 Count{Path.Points.Num()};
    const int32 Segments{Count - (Path.bClosedLoop ? 0 : 1)};
    bool bConnected = false;
    for (int32 Index = 0; Index < Segments; ++Index)
    {
        FVector Start{}, End{};
        if (!ClipRoadSegment(Path.Points[Index], Path.Points[(Index + 1) % Count], Bounds, Start, End))
        {
            bConnected = false;
            continue;
        }
        if (!bConnected || !Result.Last().Points.Last().Equals(Start, 1.e-6))
        {
            Result.Add(FRoadSplinePath{.FeatureId = Path.FeatureId, .Attributes = Path.Attributes});
            Result.Last().Points.Add(Start);
            Result.Last().NodeIds.Add(Path.NodeIds.Num() == Count && Start.Equals(Path.Points[Index], 1.e-6)
                ? Path.NodeIds[Index] : 0);
        }
        if (!Result.Last().Points.Last().Equals(End, 1.e-6))
        {
            Result.Last().Points.Add(End);
            Result.Last().NodeIds.Add(Path.NodeIds.Num() == Count && End.Equals(Path.Points[(Index + 1) % Count], 1.e-6)
                ? Path.NodeIds[(Index + 1) % Count] : 0);
        }
        bConnected = true;
    }
    // A clipped closed way can wrap across the original first node.
    if (Path.bClosedLoop && Result.Num() > 1
        && Result.Last().Points.Last().Equals(Result[0].Points[0], 1.e-6))
    {
        TArray<FVector> Merged{Result.Last().Points};
        Merged.Append(Result[0].Points.GetData() + 1, Result[0].Points.Num() - 1);
        TArray<int64> MergedIds{Result.Last().NodeIds};
        MergedIds.Append(Result[0].NodeIds.GetData() + 1, Result[0].NodeIds.Num() - 1);
        Result[0].Points = MoveTemp(Merged);
        Result[0].NodeIds = MoveTemp(MergedIds);
        Result.Pop();
    }
    return Result;
}
