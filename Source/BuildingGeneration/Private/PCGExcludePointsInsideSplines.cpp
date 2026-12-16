#include "PCGExcludePointsInsideSplines.h"

#include "Algo/Sort.h"
#include "Data/PCGBasePointData.h"
#include "Data/PCGSplineData.h"
#include "PCGContext.h"

struct FPCGFootprintPolygon
{
	TArray<FVector2D> Vertices;
	FBox2D Bounds = FBox2D(ForceInit);

	bool Initialize(const UPCGSplineData& Spline, const double Tolerance)
	{
		if (!Spline.SplineStruct.IsClosedLoop()) return false;
		TArray<FVector> Polyline;
		if (!Spline.SplineStruct.ConvertSplineToPolyLine(ESplineCoordinateSpace::World, FMath::Square(Tolerance),
		                                                 Polyline)) return false;
		for (const FVector& Position : Polyline)
		{
			if (!FMath::IsFinite(Position.X) || !FMath::IsFinite(Position.Y)) return false;
			const FVector2D XY(Position.X, Position.Y);
			if (Vertices.IsEmpty() || !Vertices.Last().Equals(XY, UE_DOUBLE_SMALL_NUMBER)) Vertices.Add(XY);
		}
		if (Vertices.Num() > 1 && Vertices.Last().Equals(Vertices[0], UE_DOUBLE_SMALL_NUMBER)) Vertices.Pop();
		if (Vertices.Num() < 3) return false;
		double TwiceArea = 0;
		const FVector2D Origin = Vertices[0];
		for (int32 Index = 0; Index < Vertices.Num(); ++Index)
		{
			Bounds += Vertices[Index];
			TwiceArea += FVector2D::CrossProduct(Vertices[Index] - Origin,
			                                     Vertices[(Index + 1) % Vertices.Num()] - Origin);
		}
		Bounds = Bounds.ExpandBy(0.01);
		return FMath::Abs(TwiceArea) > UE_DOUBLE_SMALL_NUMBER;
	}

	bool Contains(const FVector2D& Point) const
	{
		if (!Bounds.IsInsideOrOn(Point)) return false;
		bool bInside = false;
		for (int32 Index = 0, Previous = Vertices.Num() - 1; Index < Vertices.Num(); Previous = Index++)
		{
			const FVector2D A = Vertices[Previous];
			const FVector2D B = Vertices[Index];
			const FVector2D Edge = B - A;
			const double LengthSquared = Edge.SizeSquared();
			const double Alpha = LengthSquared > 0
				                     ? FMath::Clamp(FVector2D::DotProduct(Point - A, Edge) / LengthSquared, 0.0, 1.0)
				                     : 0;
			// Treat edges and vertices as excluded too, within 0.01 cm.
			if ((Point - (A + Alpha * Edge)).SizeSquared() <= 0.0001) return true;
			if ((A.Y > Point.Y) != (B.Y > Point.Y) && Point.X < A.X + (Point.Y - A.Y) * Edge.X / Edge.Y) bInside = !
				bInside;
		}
		return bInside;
	}
};

/** Bounds hierarchy avoids testing every footprint for every vegetation point. */
struct FPCGFootprintIndex
{
	struct FNode
	{
		FBox2D Bounds = FBox2D(ForceInit);
		int32 Start = 0;
		int32 Count = 0;
		int32 Left = INDEX_NONE;
		int32 Right = INDEX_NONE;
	};

	TArray<FPCGFootprintPolygon> Polygons;
	TArray<FNode> Nodes;

	int32 Build(const int32 Start, const int32 Count)
	{
		const int32 NodeIndex = Nodes.AddDefaulted();
		Nodes[NodeIndex].Start = Start;
		Nodes[NodeIndex].Count = Count;
		for (int32 Index = Start; Index < Start + Count; ++Index) Nodes[NodeIndex].Bounds += Polygons[Index].Bounds;
		if (Count > 8)
		{
			const FVector2D Size = Nodes[NodeIndex].Bounds.GetSize();
			const int32 Axis = Size.X >= Size.Y ? 0 : 1;
			Algo::Sort(MakeArrayView(Polygons).Slice(Start, Count),
			           [Axis](const FPCGFootprintPolygon& A, const FPCGFootprintPolygon& B)
			           {
				           return A.Bounds.GetCenter()[Axis] < B.Bounds.GetCenter()[Axis];
			           });
			const int32 Left = Build(Start, Count / 2);
			const int32 Right = Build(Start + Count / 2, Count - Count / 2);
			Nodes[NodeIndex].Left = Left;
			Nodes[NodeIndex].Right = Right;
		}
		return NodeIndex;
	}

	bool Contains(const FVector2D& Point, int32 NodeIndex = 0) const
	{
		const FNode& Node = Nodes[NodeIndex];
		if (!Node.Bounds.IsInsideOrOn(Point)) return false;
		if (Node.Left != INDEX_NONE) return Contains(Point, Node.Left) || Contains(Point, Node.Right);
		for (int32 Index = Node.Start; Index < Node.Start + Node.Count; ++Index)
			if (Polygons[Index].Contains(Point)) return true;
		return false;
	}
};

TArray<FPCGPinProperties> UPCGExcludePointsInsideSplinesSettings::InputPinProperties() const
{
	TArray<FPCGPinProperties> Pins;
	Pins.Emplace(TEXT("Points"), EPCGDataType::Point);
	Pins.Last().PinStatus = EPCGPinStatus::Required;
	Pins.Emplace(TEXT("Splines"), EPCGDataType::Spline);
	return Pins;
}

FPCGElementPtr UPCGExcludePointsInsideSplinesSettings::CreateElement() const
{
	return MakeShared<FPCGExcludePointsInsideSplinesElement>();
}

bool FPCGExcludePointsInsideSplinesElement::ExecuteInternal(FPCGContext* Context) const
{
	const UPCGExcludePointsInsideSplinesSettings* Settings = Context->GetInputSettings<
		UPCGExcludePointsInsideSplinesSettings>();
	if (!Settings) return true;
	const double Tolerance = FMath::IsFinite(Settings->CurveTolerance)
		                         ? FMath::Max(0.1, Settings->CurveTolerance)
		                         : 1.0;
	FPCGFootprintIndex Footprints;
	int32 InvalidSplines = 0;
	for (const FPCGTaggedData& Input : Context->InputData.GetInputsByPin(TEXT("Splines")))
	{
		const UPCGSplineData* Spline = Cast<UPCGSplineData>(Input.Data);
		FPCGFootprintPolygon Polygon;
		if (!Spline || !Polygon.Initialize(*Spline, Tolerance))
		{
			++InvalidSplines;
			continue;
		}
		Footprints.Polygons.Add(MoveTemp(Polygon));
	}
	if (InvalidSplines > 0)
		UE_LOG(LogPCG, Warning,
	       TEXT("Exclude Points Inside Splines: ignored %d open, degenerate, or invalid spline inputs."),
	       InvalidSplines);
	if (!Footprints.Polygons.IsEmpty()) Footprints.Build(0, Footprints.Polygons.Num());
	for (const FPCGTaggedData& Input : Context->InputData.GetInputsByPin(TEXT("Points")))
	{
		const UPCGBasePointData* Points = Cast<UPCGBasePointData>(Input.Data);
		if (!Points)
		{
			UE_LOG(LogPCG, Error, TEXT("Exclude Points Inside Splines: Points input must contain point data."));
			continue;
		}
		FPCGTaggedData& Output = Context->OutputData.TaggedData.Add_GetRef(Input);
		Output.Pin = PCGPinConstants::DefaultOutputLabel;
		if (Footprints.Polygons.IsEmpty()) continue;
		TArray<int32> KeepIndices;
		KeepIndices.Reserve(Points->GetNumPoints());
		const auto Transforms = Points->GetConstTransformValueRange();
		for (int32 Index = 0; Index < Points->GetNumPoints(); ++Index)
		{
			const FVector Position = Transforms[Index].GetLocation();
			if (!Footprints.Contains(FVector2D(Position.X, Position.Y))) KeepIndices.Add(Index);
		}
		if (KeepIndices.Num() == Points->GetNumPoints()) continue;
		UPCGBasePointData* Filtered = FPCGContext::NewPointData_AnyThread(Context);
		FPCGInitializeFromDataParams Init(Points);
		Init.bInheritSpatialData = false;
		Filtered->InitializeFromDataWithParams(Init);
		Filtered->SetPointsFrom(Points, KeepIndices);
		Output.Data = Filtered;
	}
	return true;
}
