#include "Building.h"
#include "BuildingGenerationPreset.h"
#include "WallComponent.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/SplineComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/DynamicMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Materials/Material.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "UDynamicMesh.h"
#include "Misc/AutomationTest.h"
#include "Tests/AutomationEditorCommon.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBuildingWallLayersTest, "GeoSim.Buildings.Wall.LayerComponents",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FBuildingWallLayersTest::RunTest(const FString& Parameters)
{
	UWorld* World{FAutomationEditorCommonUtils::CreateNewMap()};
	ABuilding* Building{World->SpawnActor<ABuilding>()};
	UStaticMesh* Cube{LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"))};
	if (!TestNotNull(TEXT("Layer fixture mesh"), Cube)) return false;
	if (!TestEqual(TEXT("Building starts with no preset layers"), Building->WallLayers.Num(), 0)) return false;
	Building->BuildingGenerationPreset = NewObject<UBuildingGenerationPreset>();
	UWallGenerationPreset* GroundPreset{NewObject<UWallGenerationPreset>(Building->BuildingGenerationPreset)};
	GroundPreset->Settings.WallMeshes = {Cube};
	GroundPreset->Settings.WallHeightCm = 300.0;
	GroundPreset->Settings.NumFloors = 2;
	GroundPreset->Settings.FloorMaterial = UMaterial::GetDefaultMaterial(MD_Surface);
	GroundPreset->Settings.RoofMaterial = UMaterial::GetDefaultMaterial(MD_Surface);
	GroundPreset->Settings.RoofOffsetCm = -25.0;
	UWallGenerationPreset* UpperPreset{NewObject<UWallGenerationPreset>(Building->BuildingGenerationPreset)};
	UpperPreset->Settings.WallMeshes = {Cube};
	UpperPreset->Settings.WallHeightCm = 250.0;
	UpperPreset->Settings.CornerMesh = Cube;
	Building->BuildingGenerationPreset->WallLayers = {
		FBuildingWallLayerPreset{.InlinePreset = GroundPreset},
		FBuildingWallLayerPreset{.InlinePreset = UpperPreset}
	};
	Building->BuildingHeightCm = 10000.0;
	Building->SetActorLocation(FVector{3000, 4000, 100});
	Building->SetActorRotation(FRotator{0, 30, 0});
	Building->GenerateWallLayers();
	TestEqual(TEXT("Total height comes from layers, ignoring the previous building height"), Building->BuildingHeightCm, 850.0);
	if (!TestEqual(TEXT("Preset creates two components"), Building->WallLayers.Num(), 2)) return false;
	const UWallComponent* Ground{Building->WallLayers[0]};
	const UWallComponent* Upper{Building->WallLayers[1]};
	TestTrue(*Building->WallLayerStatus, Ground->bGenerationSucceeded && Upper->bGenerationSucceeded);
	if (!TestNotNull(TEXT("Ground floor mesh"), Ground->FloorMesh.Get())
		|| !TestNotNull(TEXT("Ground roof mesh"), Ground->RoofMesh.Get())) return false;
	TestTrue(TEXT("Floor uses preset material"), Ground->FloorMesh->GetMaterial(0) == GroundPreset->Settings.FloorMaterial);
	TestTrue(TEXT("Roof uses preset material"), Ground->RoofMesh->GetMaterial(0) == GroundPreset->Settings.RoofMaterial);
	Ground->FloorMesh->GetDynamicMesh()->ProcessMesh([&](const UE::Geometry::FDynamicMesh3& Mesh)
	{
		TestEqual(TEXT("Square floor triangulates into two faces"), Mesh.TriangleCount(), 2);
		for (int32 Vertex : Mesh.VertexIndicesItr()) TestTrue(TEXT("Floor is flat at layer base"), FMath::IsNearlyZero(Mesh.GetVertex(Vertex).Z));
		for (int32 Triangle : Mesh.TriangleIndicesItr()) TestTrue(TEXT("Floor faces upwards"), Mesh.GetTriNormal(Triangle).Z > 0.99);
	});
	Ground->RoofMesh->GetDynamicMesh()->ProcessMesh([&](const UE::Geometry::FDynamicMesh3& Mesh)
	{
		for (int32 Vertex : Mesh.VertexIndicesItr()) TestTrue(TEXT("Roof is flat with its configured offset"), FMath::IsNearlyEqual(Mesh.GetVertex(Vertex).Z, 575.0));
	});
	TestTrue(TEXT("Both layers share the actor spline"), Ground->Spline == Building->FootprintSpline && Upper->Spline == Building->FootprintSpline);
	TestTrue(TEXT("Stack starts at ground"), FMath::IsNearlyZero(Ground->BaseHeightOffsetCm));
	TestTrue(TEXT("Upper starts after two ground floors"), FMath::IsNearlyEqual(Upper->BaseHeightOffsetCm, 600.0));
	FTransform GroundPanel{};
	FTransform UpperPanel{};
	Ground->WallInstances->GetInstanceTransform(0, GroundPanel);
	Upper->WallInstances->GetInstanceTransform(0, UpperPanel);
	TestTrue(TEXT("Ground mesh bottom on footprint"), FMath::IsNearlyEqual(GroundPanel.GetLocation().Z, 150.0));
	TestTrue(TEXT("Upper mesh bottom starts at stack height"), FMath::IsNearlyEqual(UpperPanel.GetLocation().Z, 725.0));
	TestEqual(TEXT("Upper owns its four generated corners"), Upper->DeformedCornerComponents.Num(), 4);
	Building->GenerateWallLayers();
	TArray<UDynamicMeshComponent*> DynamicComponents{};
	Building->GetComponents(DynamicComponents);
	TestEqual(TEXT("Regeneration replaces corners and surfaces without accumulating components"), DynamicComponents.Num(), 9);
	Building->BuildingGenerationPreset->WallLayers.Swap(0, 1);
	Building->GenerateWallLayers();
	TestTrue(TEXT("Reordering the preset puts the corner layer first"), Building->WallLayers[0]->DeformedCornerComponents.Num() == 4);
	TestTrue(TEXT("Reordering restacks the second layer"), FMath::IsNearlyEqual(Building->WallLayers[1]->BaseHeightOffsetCm, 250.0));
	GroundPreset->Settings.WallHeightCm = 400.0;
	Building->BuildingGenerationPreset->WallLayers.Swap(0, 1);
	Building->GenerateWallLayers();
	TestTrue(TEXT("Changing preset height moves following layer"), FMath::IsNearlyEqual(Building->WallLayers[1]->BaseHeightOffsetCm, 800.0));
	TestEqual(TEXT("Changing a layer updates total building height"), Building->BuildingHeightCm, 1050.0);
	Building->BuildingGenerationPreset->WallLayers.Pop();
	Building->GenerateWallLayers();
	Building->GetComponents(DynamicComponents);
	TestEqual(TEXT("Removing a layer destroys its generated corners and surfaces"), DynamicComponents.Num(), 3);
	TestEqual(TEXT("Remaining layer retained"), Building->WallLayers.Num(), 1);
	TestTrue(TEXT("Remaining layer still generates"), Building->WallLayers[0]->bGenerationSucceeded);
	TestEqual(TEXT("Shared footprint untouched"), Building->FootprintSpline->GetNumberOfSplinePoints(), 4);
	USplineComponent* Courtyard{NewObject<USplineComponent>(Building)};
	Courtyard->SetupAttachment(Building->GetRootComponent());
	Building->AddInstanceComponent(Courtyard);
	Courtyard->RegisterComponent();
	Courtyard->ClearSplinePoints(false);
	for (const FVector& Point : {FVector{200, 200, 0}, FVector{400, 200, 0}, FVector{400, 400, 0}, FVector{200, 400, 0}})
		Courtyard->AddSplinePoint(Point, ESplineCoordinateSpace::Local, false);
	for (int32 Index = 0; Index < 4; ++Index) Courtyard->SetSplinePointType(Index, ESplinePointType::Linear, false);
	Courtyard->SetClosedLoop(true);
	Building->CourtyardSplines.Add(Courtyard);
	Building->GenerateWallLayers();
	if (!TestNotNull(TEXT("Floor with courtyard"), Building->WallLayers[0]->FloorMesh.Get())) return false;
	Building->WallLayers[0]->FloorMesh->GetDynamicMesh()->ProcessMesh([&](const UE::Geometry::FDynamicMesh3& Mesh)
	{
		double Area{};
		for (int32 Triangle : Mesh.TriangleIndicesItr()) Area += Mesh.GetTriArea(Triangle);
		TestTrue(TEXT("Flat floor excludes the courtyard area"), FMath::IsNearlyEqual(Area, 960000.0));
	});
	GroundPreset->Settings.bGenerateFloor = false;
	GroundPreset->Settings.bGenerateRoof = false;
	Building->GenerateWallLayers();
	TestNull(TEXT("Disabling floor removes previous mesh"), Building->WallLayers[0]->FloorMesh.Get());
	TestNull(TEXT("Disabling roof removes previous mesh"), Building->WallLayers[0]->RoofMesh.Get());
	Building->BuildingGenerationPreset = nullptr;
	Building->GenerateWallLayers();
	TestEqual(TEXT("Clearing the preset removes generated layers"), Building->WallLayers.Num(), 0);
	return true;
}
#endif
