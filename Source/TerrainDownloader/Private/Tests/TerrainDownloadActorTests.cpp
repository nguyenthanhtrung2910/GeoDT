#include "TerrainDownloadActor.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "UObject/UnrealType.h"

namespace
{
class FWaitForTerrainActorCancellation : public IAutomationLatentCommand
{
public:
	FWaitForTerrainActorCancellation(UWorld* InWorld, ATerrainDownloadActor* InActor, FAutomationTestBase* InTest)
		: World(InWorld), Actor(InActor), Test(InTest), Deadline(FPlatformTime::Seconds() + 10) {}

	virtual bool Update() override
	{
		if (Actor->bIsRunning && FPlatformTime::Seconds() < Deadline) return false;
		Test->TestFalse(TEXT("Pipeline finishes cancellation without blocking the editor"), Actor->bIsRunning);
		Test->TestEqual(TEXT("Actor reports cancellation"), Actor->Status, FString(TEXT("Cancelled")));
		Test->TestFalse(TEXT("No Landscape produced"), Actor->SpawnedLandscape.IsValid());
		World->DestroyWorld(false);
		return true;
	}

private:
	UWorld* World;
	ATerrainDownloadActor* Actor;
	FAutomationTestBase* Test;
	double Deadline;
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTerrainDownloadActorTest, "GeoSim.Terrain.DownloadActor",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTerrainDownloadActorTest::RunTest(const FString&)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestNotNull(TEXT("Test world"), World)) return false;
	ATerrainDownloadActor* Actor = World->SpawnActor<ATerrainDownloadActor>();
	if (!TestNotNull(TEXT("Terrain actor spawns"), Actor))
	{
		World->DestroyWorld(false);
		return false;
	}
	const UFunction* Button = Actor->FindFunction(GET_FUNCTION_NAME_CHECKED(ATerrainDownloadActor, DownloadPNG));
	TestTrue(TEXT("Download button is exposed in editor"), Button && Button->GetBoolMetaData(TEXT("CallInEditor")));
	TestTrue(TEXT("Existing actors default to bounds input"), Actor->AreaInput == ETerrainAreaInput::Bounds);
	// Area mode must ignore the inactive bounds fields and use native CRS units.
	Actor->AreaInput = ETerrainAreaInput::Area;
	Actor->CoordinateReferenceSystem = TEXT("EPSG:2227");
	Actor->Center = FVector2D(6300002, 2100002);
	Actor->HalfExtent = FVector2D(1, 1);
	Actor->Minimum = Actor->Maximum = FVector2D::ZeroVector;
	// Cancel before the game thread can start HTTP requests; no network fixture is needed.
	Actor->DownloadPNG();
	TestTrue(TEXT("Starts asynchronously"), Actor->bIsRunning);
	Actor->DownloadPNG();
	TestTrue(TEXT("Repeated button press keeps the current run"), Actor->bIsRunning);
	Actor->CancelDownload();
	ADD_LATENT_AUTOMATION_COMMAND(FWaitForTerrainActorCancellation(World, Actor, this));
	return true;
}
#endif
