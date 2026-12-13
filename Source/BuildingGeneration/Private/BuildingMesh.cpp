#include "Building.h"

#include "Algo/Reverse.h"
#include "ChangeTransactor.h"
#include "Changes/MeshReplacementChange.h"
#include "Components/DynamicMeshComponent.h"
#include "Components/SplineComponent.h"
#include "CompGeom/Delaunay2.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "DynamicMesh/MeshNormals.h"
#include "ScopedTransaction.h"
#include "Materials/Material.h"
#include "UDynamicMesh.h"

void ABuilding::GenerateBuildingMesh()
{
	using namespace UE::Geometry;
	check(IsInGameThread());
	if (!IsValid(BuildingMesh) || !FMath::IsFinite(BuildingHeightCm) || BuildingHeightCm <= 0.0
		|| !FMath::IsFinite(FoundationOffsetCm) || FoundationOffsetCm < 0.0)
	{
		MeshStatus = TEXT("Use a positive finite height and a nonnegative finite foundation offset.");
		return;
	}
	TArray<TArray<FVector>> Rings{};
	TArray<FPolygon2d> Polygons{};
	double HighestPoint{-TNumericLimits<double>::Max()};
	const FTransform WorldToMesh{BuildingMesh->GetComponentTransform().Inverse()};
	auto ReadSpline = [&](const USplineComponent* Spline, bool bHole)
	{
		if (!IsValid(Spline) || !Spline->IsClosedLoop() || Spline->GetNumberOfSplinePoints() < 3)
			return false;
		TArray<FVector> Points{};
		FPolygon2d Polygon{};
		for (int32 Index = 0; Index < Spline->GetNumberOfSplinePoints(); ++Index)
		{
			if (Spline->GetSplinePointType(Index) != ESplinePointType::Linear)
				return false;
			const FVector Point{
				WorldToMesh.TransformPosition(Spline->GetLocationAtSplinePoint(Index, ESplineCoordinateSpace::World))
			};
			if (Point.ContainsNaN())
				return false;
			const FVector2d XY{Point.X, Point.Y};
			for (const FVector& Previous : Points)
				if (FVector2d::DistSquared(XY, FVector2d{Previous.X, Previous.Y}) < 0.0001)
					return false;
			Points.Add(Point);
			Polygon.AppendVertex(XY);
			HighestPoint = FMath::Max(HighestPoint, Point.Z);
		}
		if (Polygon.Area() < 0.0001)
			return false;
		for (int32 A = 0; A < Points.Num(); ++A)
			for (int32 B = A + 1; B < Points.Num(); ++B)
				if (B != A + 1 && !(A == 0 && B == Points.Num() - 1)
					&& Polygon.Segment(A).Intersects(Polygon.Segment(B)))
					return false;
		// Exterior CCW, courtyard CW: material lies to the left of each wall edge.
		if (Polygon.IsClockwise() != bHole)
		{
			Polygon.Reverse();
			Algo::Reverse(Points);
		}
		Polygons.Add(MoveTemp(Polygon));
		Rings.Add(MoveTemp(Points));
		return true;
	};
	if (!ReadSpline(FootprintSpline, false))
	{
		MeshStatus = TEXT("Exterior must be a closed, simple linear spline with distinct finite XY corners.");
		return;
	}
	for (USplineComponent* Spline : CourtyardSplines)
	{
		if (!ReadSpline(Spline, true))
		{
			MeshStatus = TEXT("A courtyard has invalid spline geometry. Previous mesh was kept.");
			return;
		}
	}
	FGeneralPolygon2d Footprint{Polygons[0]};
	for (int32 Index = 1; Index < Polygons.Num(); ++Index)
	{
		for (int32 Other = 1; Other < Index; ++Other)
			if (Polygons[Index].Overlaps(Polygons[Other]))
			{
				MeshStatus = TEXT("Courtyards overlap or contain one another. Previous mesh was kept.");
				return;
			}
		if (!Footprint.AddHole(Polygons[Index]))
		{
			MeshStatus = TEXT("Courtyards must lie strictly inside the exterior. Previous mesh was kept.");
			return;
		}
	}
	FDelaunay2 Triangulator{};
	TArray<FIndex3i> RoofTriangles{};
	TArray<FVector2d> RoofPoints{};
	if (!Triangulator.Triangulate(Footprint, &RoofTriangles, &RoofPoints) || RoofTriangles.IsEmpty())
	{
		MeshStatus = TEXT("Roof triangulation failed. Previous mesh was kept.");
		return;
	}
	const double RoofZ{HighestPoint + FoundationOffsetCm + BuildingHeightCm};
	if (!FMath::IsFinite(RoofZ))
	{
		MeshStatus = TEXT("Roof height is outside the supported numeric range.");
		return;
	}
	FDynamicMesh3 Mesh{};
	Mesh.EnableTriangleGroups();
	TArray<int32> RoofVertexIds{};
	for (const FVector2d& Point : RoofPoints)
		RoofVertexIds.Add(Mesh.AppendVertex(FVector3d{Point.X, Point.Y, RoofZ}));
	for (FIndex3i Triangle : RoofTriangles)
	{
		const FVector2d AB{RoofPoints[Triangle.B] - RoofPoints[Triangle.A]};
		const FVector2d AC{RoofPoints[Triangle.C] - RoofPoints[Triangle.A]};
		// GeometryCore computes face normals as (C - A) cross (B - A).
		if (AB.X * AC.Y - AB.Y * AC.X > 0.0)
			Swap(Triangle.B, Triangle.C);
		if (Mesh.AppendTriangle(RoofVertexIds[Triangle.A], RoofVertexIds[Triangle.B], RoofVertexIds[Triangle.C], 1) < 0)
		{
			MeshStatus = TEXT("Could not construct roof topology. Previous mesh was kept.");
			return;
		}
	}
	int32 Offset = 0;
	for (const TArray<FVector>& Ring : Rings)
	{
		TArray<int32> BottomIds{};
		for (const FVector& Point : Ring)
			BottomIds.Add(Mesh.AppendVertex(Point));
		for (int32 Index = 0; Index < Ring.Num(); ++Index)
		{
			if (const int32 Next{(Index + 1) % Ring.Num()}; Mesh.AppendTriangle(
					BottomIds[Index], RoofVertexIds[Offset + Next], BottomIds[Next], 0) < 0
				|| Mesh.AppendTriangle(BottomIds[Index], RoofVertexIds[Offset + Index], RoofVertexIds[Offset + Next],
				                       0) < 0)
			{
				MeshStatus = TEXT("Could not construct wall topology. Previous mesh was kept.");
				return;
			}
		}
		Offset += Ring.Num();
	}
	Mesh.EnableAttributes();
	FMeshNormals::InitializeOverlayToPerTriangleNormals(Mesh.Attributes()->PrimaryNormals());
	const FScopedTransaction Transaction{
		NSLOCTEXT("BuildingGeneration", "GenerateBuildingMesh", "Generate building mesh")
	};
	Modify();
	BuildingMesh->Modify();
	// Repair components saved before a material slot was configured, preserving assignments.
	if (BuildingMesh->GetNumMaterials() == 0)
		BuildingMesh->ConfigureMaterialSet({UMaterial::GetDefaultMaterial(MD_Surface)});
	// Dynamic mesh geometry requires an explicit mesh change for Undo/Redo.
	TSharedPtr<const FDynamicMesh3, ESPMode::ThreadSafe> Before;
	BuildingMesh->GetDynamicMesh()->ProcessMesh([&](const FDynamicMesh3& Previous)
	{
		Before = MakeShared<FDynamicMesh3, ESPMode::ThreadSafe>(Previous);
	});
	const TSharedPtr<const FDynamicMesh3, ESPMode::ThreadSafe> After{
		MakeShared<FDynamicMesh3, ESPMode::ThreadSafe>(MoveTemp(Mesh))
	};
	TUniquePtr<FMeshReplacementChange> Change{MakeUnique<FMeshReplacementChange>(Before, After)};
	BuildingMesh->ApplyChange(Change.Get(), false);
	if (GUndo)
		GUndo->StoreUndo(BuildingMesh, MoveTemp(Change));
	MarkPackageDirty();
	MeshStatus = FString::Printf(TEXT("Generated %d wall and %d roof triangles."),
	                             RoofPoints.Num() * 2, RoofTriangles.Num());
}
