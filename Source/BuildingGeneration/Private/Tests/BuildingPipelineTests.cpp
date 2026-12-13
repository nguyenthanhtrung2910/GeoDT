#include "BuildingPipeline.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"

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
	FString Inline{Fixture};
	const int32 FirstNode{Inline.Find(TEXT("<node"))};
	Inline.RemoveAt(FirstNode, Inline.Find(TEXT("<way")) - FirstNode);
	Inline.ReplaceInline(TEXT("<nd ref=\"1\"/>"), TEXT("<nd ref=\"40\" lat=\"1\" lon=\"1\"/>"));
	Inline.ReplaceInline(TEXT("<nd ref=\"2\"/>"), TEXT("<nd ref=\"10\" lat=\"1\" lon=\"1.001\"/>"));
	Inline.ReplaceInline(TEXT("<nd ref=\"3\"/>"), TEXT("<nd ref=\"30\" lat=\"1.001\" lon=\"1.001\"/>"));
	Inline.ReplaceInline(TEXT("<nd ref=\"4\"/>"), TEXT("<nd ref=\"20\" lat=\"1.001\" lon=\"1\"/>"));
	if (!FFileHelper::SaveStringToFile(Inline, *Path)) return false;
	const FBuildingPipelineResult Converted{Pipeline.Run()};
	if (!TestTrue(TEXT("Inline OSM imports"), Converted.IsSuccess()))
	{
		AddError(Converted.Error->Message);
		return false;
	}
	if (!TestEqual(TEXT("Inline footprint count"), Converted.Footprints.Num(), 1)) return false;
	TestTrue(TEXT("Inline geometry matches standard OSM"), Converted.Footprints[0].Exterior.Points == Footprint.Exterior.Points);
	TestEqual(TEXT("Inline rerun works"), Pipeline.Run().Footprints.Num(), 1);
	FString Unchanged{};
	FFileHelper::LoadFileToString(Unchanged, *Path);
	TestEqual(TEXT("Source unchanged"), Unchanged, Inline);
	FFileHelper::SaveStringToFile(Inline.Replace(TEXT(" lat=\"1\" lon=\"1\""), TEXT("")), *Path);
	const FBuildingPipelineResult Missing{Pipeline.Run()};
	TestTrue(TEXT("Missing coordinates reported"), Missing.Error.IsSet() && Missing.Error->Code == TEXT("MissingOSMNode"));
	FFileHelper::SaveStringToFile(Fixture, *Path);
	TestEqual(TEXT("Standard OSM works after inline import"), Pipeline.Run().Footprints.Num(), 1);
	Pipeline.Params.TargetCRS = TEXT("EPSG:4326");
	const FBuildingPipelineResult Invalid{Pipeline.Run()};
	TestFalse(TEXT("Geographic output CRS rejected"), Invalid.IsSuccess());
	TestTrue(TEXT("Failure contains no partial output"), Invalid.Footprints.IsEmpty());
	FString ActualPath{};
	if (FParse::Value(FCommandLine::Get(), TEXT("BuildingOSMTestFile="), ActualPath))
	{
		Pipeline.Params.FilePath = ActualPath;
		Pipeline.Params.TargetCRS = TEXT("EPSG:3857");
		const FBuildingPipelineResult Actual{Pipeline.Run()};
		TestTrue(TEXT("Requested OSM imports"), Actual.IsSuccess());
		TestTrue(TEXT("Requested OSM has footprints"), !Actual.Footprints.IsEmpty());
		if (Actual.Error.IsSet()) AddError(Actual.Error->Message);
		AddInfo(FString::Printf(TEXT("Requested OSM imported %d footprints."), Actual.Footprints.Num()));
	}
	return true;
}

#endif
