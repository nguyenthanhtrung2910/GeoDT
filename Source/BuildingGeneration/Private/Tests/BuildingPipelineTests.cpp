#include "BuildingPipeline.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBuildingPipelineImportTest, "GeoSim.Buildings.Pipeline.ImportOSM",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FBuildingPipelineImportTest::RunTest(const FString& Parameters)
{
	const FString Path{FPaths::CreateTempFilename(*FPaths::ProjectSavedDir(), TEXT("BuildingPipeline"), TEXT(".osm"))};
	ON_SCOPE_EXIT { IFileManager::Get().Delete(*Path); };
	const FString Fixture{TEXT(
		"<osm version=\"0.6\">"
		"<node id=\"1\" lat=\"1\" lon=\"1\"/>"
		"<node id=\"2\" lat=\"1\" lon=\"1.001\"/>"
		"<node id=\"3\" lat=\"1.001\" lon=\"1.001\"/>"
		"<node id=\"4\" lat=\"1.001\" lon=\"1\"/>"
		"<way id=\"10\"><nd ref=\"1\"/><nd ref=\"2\"/><nd ref=\"3\"/>"
		"<nd ref=\"4\"/><nd ref=\"1\"/><tag k=\"building\" v=\"yes\"/></way></osm>")};
	if (!TestTrue(TEXT("Write OSM fixture"), FFileHelper::SaveStringToFile(Fixture, *Path)))
		return false;

	FBuildingPipeline Pipeline{};
	Pipeline.Params = FBuildingImportParams{
		.FilePath = Path, .TargetCRS = TEXT("EPSG:3857"),
		.Origin = FVector2D{111319.490793, 111325.142866}, .ElevationCm = 25.0};
	const FBuildingPipelineResult Result{Pipeline.Run()};
	if (!TestTrue(TEXT("Import succeeds"), Result.IsSuccess()))
	{
		AddError(Result.Error->Message);
		return false;
	}
	if (!TestEqual(TEXT("One footprint"), Result.Footprints.Num(), 1))
		return false;
	const FBuildingSplineFootprint& Footprint{Result.Footprints[0]};
	if (!TestEqual(TEXT("Duplicate closing point removed"), Footprint.Exterior.Points.Num(), 4))
		return false;
	TestTrue(TEXT("Projected meters converted to centimeters"),
		FMath::IsNearlyEqual(Footprint.Exterior.Points[1].X, 11131.949079, 0.01));
	TestTrue(TEXT("North maps to negative Y"), Footprint.Exterior.Points[2].Y < -11131.0);
	TestEqual(TEXT("Configured elevation"), Footprint.Exterior.Points[0].Z, 25.0);
	const FString* Building{Footprint.Attributes.Find(TEXT("building"))};
	TestTrue(TEXT("Building attribute retained"), Building && *Building == TEXT("yes"));
	TestTrue(TEXT("Rerun succeeds without accumulating footprints"), Pipeline.Run().Footprints.Num() == 1);
	TestTrue(TEXT("Explicit dataset close succeeds"), Pipeline.Dataset.Close());
	TestEqual(TEXT("Output survives dataset closure"), Footprint.Exterior.Points.Num(), 4);
	Pipeline.Params.TargetCRS = TEXT("EPSG:4326");
	const FBuildingPipelineResult Invalid{Pipeline.Run()};
	TestFalse(TEXT("Geographic output CRS rejected"), Invalid.IsSuccess());
	TestTrue(TEXT("Failure contains no partial output"), Invalid.Footprints.IsEmpty());
	return true;
}

#endif
