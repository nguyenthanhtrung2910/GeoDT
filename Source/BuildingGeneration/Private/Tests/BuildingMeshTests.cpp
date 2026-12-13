#include "Building.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Pipeline/BuildingPipeline.h"
#include "Components/DynamicMeshComponent.h"
#include "Components/SplineComponent.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "Editor.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Tests/AutomationEditorCommon.h"
#include "UDynamicMesh.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBuildingMeshTest, "GeoSim.Buildings.Mesh.Geometry",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FBuildingMeshTest::RunTest(const FString& Parameters)
{
	using namespace UE::Geometry;
	UWorld* World{FAutomationEditorCommonUtils::CreateNewMap()};
	ABuilding* Building{World->SpawnActor<ABuilding>()};
	Building->SetActorLocation(FVector{1000.0, 2000.0, 100.0});
	Building->FoundationOffsetCm = 50.0;
	FBuildingSplineFootprint Footprint{
		.Exterior = FBuildingSplineRing{.Points = {
			FVector{0, 0, 0}, FVector{600, 0, 10}, FVector{600, 300, 20},
			FVector{300, 300, 30}, FVector{300, 600, 0}, FVector{0, 600, 0}}},
		.Interiors = {FBuildingSplineRing{.Points = {
			FVector{50, 50, 0}, FVector{50, 150, 0}, FVector{150, 150, 0}, FVector{150, 50, 0}}}}};
	Building->SetFootprint(Footprint);
	TestEqual(TEXT("One assignable material slot"), Building->BuildingMesh->GetNumMaterials(), 1);
	TestNotNull(TEXT("Default surface material"), Building->BuildingMesh->GetMaterial(0));
	AddInfo(Building->MeshStatus);
	int32 OriginalCount = 0;
	double OriginalRoofZ = 0.0;
	Building->BuildingMesh->GetDynamicMesh()->ProcessMesh([&](const FDynamicMesh3& Mesh)
	{
		OriginalCount = Mesh.TriangleCount();
		TestTrue(TEXT("Valid manifold mesh connectivity"), Mesh.CheckValidity());
		int32 WallCount = 0;
		double RoofArea = 0.0;
		for (int32 TriangleId : Mesh.TriangleIndicesItr())
		{
			if (Mesh.GetTriangleGroup(TriangleId) == 0)
			{
				++WallCount;
				const FIndex3i Wall{Mesh.GetTriangle(TriangleId)};
				const FVector3d Center{(Mesh.GetVertex(Wall.A) + Mesh.GetVertex(Wall.B) + Mesh.GetVertex(Wall.C)) / 3.0};
				const FVector WorldCenter{Building->GetActorTransform().TransformPosition(Center)};
				auto CheckWall = [&](const FBuildingSplineRing& Ring)
				{
					for (int32 Index = 0; Index < Ring.Points.Num(); ++Index)
					{
						const FVector A{Ring.Points[Index]};
						const FVector B{Ring.Points[(Index + 1) % Ring.Points.Num()]};
						const FVector2D Edge{B.X - A.X, B.Y - A.Y};
						const FVector2D Delta{WorldCenter.X - A.X, WorldCenter.Y - A.Y};
						const double Along{FVector2D::DotProduct(Delta, Edge) / Edge.SizeSquared()};
						if (Along > 0.0 && Along < 1.0 && FMath::Abs(Edge.X * Delta.Y - Edge.Y * Delta.X) < 0.01)
						{
							const FVector3d Expected{Edge.Y, -Edge.X, 0.0};
							TestTrue(TEXT("Wall normal points outside shell or into courtyard"),
								FVector3d::DotProduct(Mesh.GetTriNormal(TriangleId), Expected) > 0.0);
							return true;
						}
					}
					return false;
				};
				bool bMatched{CheckWall(Footprint.Exterior)};
				for (const FBuildingSplineRing& Ring : Footprint.Interiors)
					bMatched |= CheckWall(Ring);
				TestTrue(TEXT("Wall matched a footprint edge"), bMatched);
				continue;
			}
			const FIndex3i Triangle{Mesh.GetTriangle(TriangleId)};
			const FVector3d A{Mesh.GetVertex(Triangle.A)};
			const FVector3d B{Mesh.GetVertex(Triangle.B)};
			const FVector3d C{Mesh.GetVertex(Triangle.C)};
			OriginalRoofZ = A.Z;
			TestTrue(TEXT("Roof is level at highest corner plus offset and height"),
				FMath::IsNearlyEqual(A.Z, 280.0) && FMath::IsNearlyEqual(B.Z, A.Z) && FMath::IsNearlyEqual(C.Z, A.Z));
			const FVector3d Cross{FVector3d::CrossProduct(B - A, C - A)};
			TestTrue(TEXT("Unreal roof normal faces upward"), Mesh.GetTriNormal(TriangleId).Z > 0.99);
			RoofArea += FMath::Abs(Cross.Z) * 0.5;
		}
		TestEqual(TEXT("Two triangles per exterior and courtyard edge"), WallCount, 20);
		TestTrue(TEXT("Concave roof area excludes courtyard"), FMath::IsNearlyEqual(RoofArea, 260000.0, 0.01));
		int32 BoundaryCount = 0;
		for (int32 EdgeId : Mesh.EdgeIndicesItr())
			if (Mesh.IsBoundaryEdge(EdgeId)) ++BoundaryCount;
		TestEqual(TEXT("Only bottom edges remain open"), BoundaryCount, 10);
	});
	TestTrue(TEXT("Generated geometry exists"), OriginalCount > 20);
	Building->BuildingHeightCm = 600.0;
	Building->GenerateBuildingMesh();
	GEditor->UndoTransaction();
	Building->BuildingMesh->GetDynamicMesh()->ProcessMesh([&](const FDynamicMesh3& Mesh)
	{
		TestEqual(TEXT("Undo preserves triangle count"), Mesh.TriangleCount(), OriginalCount);
		TestTrue(TEXT("Undo restores previous roof height"), FMath::IsNearlyEqual(Mesh.GetVertex(0).Z, OriginalRoofZ));
	});
	// Crossing polygon with nonzero signed area must fail without replacing the mesh.
	Building->FootprintSpline->SetLocationAtSplinePoint(1, FVector{-100, 500, 10}, ESplineCoordinateSpace::World);
	Building->GenerateBuildingMesh();
	TestFalse(TEXT("Invalid footprint rejected"), Building->MeshStatus.StartsWith(TEXT("Generated")));
	Building->BuildingMesh->GetDynamicMesh()->ProcessMesh([&](const FDynamicMesh3& Mesh)
	{
		TestEqual(TEXT("Invalid input preserves existing geometry"), Mesh.TriangleCount(), OriginalCount);
	});
	return true;
}

#endif
