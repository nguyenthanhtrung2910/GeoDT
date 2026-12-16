#include "Building.h"
#include "WallComponent.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/SplineComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/DynamicMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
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
	if (!TestEqual(TEXT("Building has an initial layer"), Building->WallLayers.Num(), 1)) return false;
	UWallComponent* Ground{Building->WallLayers[0]};
	Ground->WallMesh = Cube;
	Ground->WallHeightCm = 300.0;
	Ground->NumFloors = 2;
	Building->AddWallLayer();
	if (!TestEqual(TEXT("Add layer appends a component"), Building->WallLayers.Num(), 2)) return false;
	UWallComponent* Upper{Building->WallLayers[1]};
	Upper->WallMesh = Cube;
	Upper->WallHeightCm = 250.0;
	Upper->CornerMesh = Cube;
	Building->SetActorLocation(FVector{3000, 4000, 100});
	Building->SetActorRotation(FRotator{0, 30, 0});
	Building->GenerateWallLayers();
	TestTrue(*Building->WallLayerStatus, Ground->bGenerationSucceeded && Upper->bGenerationSucceeded);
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
	TestEqual(TEXT("Regeneration replaces upper corners without accumulating components"), DynamicComponents.Num(), 5);
	Building->WallLayers.Swap(0, 1);
	Building->GenerateWallLayers();
	TestTrue(TEXT("Reordering puts upper layer first"), FMath::IsNearlyZero(Upper->BaseHeightOffsetCm));
	TestTrue(TEXT("Reordering restacks previous ground"), FMath::IsNearlyEqual(Ground->BaseHeightOffsetCm, 250.0));
	Ground->WallHeightCm = 400.0;
	Building->WallLayers.Swap(0, 1);
	Building->GenerateWallLayers();
	TestTrue(TEXT("Changing layer height moves following layer"), FMath::IsNearlyEqual(Upper->BaseHeightOffsetCm, 800.0));
	Building->RemoveLastWallLayer();
	Building->GetComponents(DynamicComponents);
	TestEqual(TEXT("Removing a layer destroys its generated corners"), DynamicComponents.Num(), 1);
	TestEqual(TEXT("Remaining layer retained"), Building->WallLayers.Num(), 1);
	TestTrue(TEXT("Remaining layer still generates"), Ground->bGenerationSucceeded);
	TestEqual(TEXT("Shared footprint untouched"), Building->FootprintSpline->GetNumberOfSplinePoints(), 4);
	Building->WallLayers.Add(Ground);
	Building->GenerateWallLayers();
	TestTrue(TEXT("Duplicate layer rejected"), Building->WallLayerStatus.Contains(TEXT("unique")));
	TestEqual(TEXT("Invalid stack clears published geometry"), Ground->WallInstances->GetInstanceCount(), 0);
	return true;
}
#endif
