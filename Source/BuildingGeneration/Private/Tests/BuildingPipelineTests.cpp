#include "Pipeline/BuildingPipeline.h"
#include "BuildingPipelinePreset.h"
#include "ImagePipelinePreset.h"

#if WITH_DEV_AUTOMATION_TESTS

#include <type_traits>

static_assert(std::is_base_of_v<FGDALDataset, FVectorDataset>);
static_assert(!std::is_copy_constructible_v<FVectorDataset> && !std::is_copy_assignable_v<FVectorDataset>);
static_assert(std::is_nothrow_move_constructible_v<FVectorDataset> && std::is_nothrow_move_assignable_v<FVectorDataset>);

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
		"<nd ref=\"4\"/><nd ref=\"1\"/><tag k=\"building\" v=\"yes\"/><tag k=\"height\" v=\"12.5\"/><tag k=\"building:levels\" v=\"4\"/></way></osm>")};
	if (!TestTrue(TEXT("Write OSM fixture"), FFileHelper::SaveStringToFile(Fixture, *Path)))
		return false;

	FBuildingPipeline Pipeline{};
	TestFalse(TEXT("Output unset before first run"), Pipeline.Output.IsSet());
	Pipeline.Params = FBuildingImportParams{
		.FilePath = Path, .TargetCRS = TEXT("EPSG:3857"),
		.Origin = FVector2D{111319.490793, 111325.142866}, .ElevationCm = 25.0};
	const auto Completion{Pipeline.Run({})};
	if (!TestTrue(TEXT("Import succeeds"), Completion.GetStatus() == EPipelineResultStatus::Success))
	{
		AddError(Completion.GetError().Message);
		return false;
	}
	if (!TestTrue(TEXT("Success sets output"), Pipeline.Output.IsSet())) return false;
	const TArray<FBuildingSplineFootprint> Result{Pipeline.Output.GetValue()};
	if (!TestEqual(TEXT("One footprint"), Result.Num(), 1))
		return false;
	const FBuildingSplineFootprint& Footprint{Result[0]};
	if (!TestEqual(TEXT("Duplicate closing point removed"), Footprint.Exterior.Points.Num(), 4))
		return false;
	TestTrue(TEXT("Projected meters converted to centimeters"),
		FMath::IsNearlyEqual(Footprint.Exterior.Points[1].X, 11131.949079, 0.01));
	TestTrue(TEXT("North maps to negative Y"), Footprint.Exterior.Points[2].Y < -11131.0);
	TestEqual(TEXT("Configured elevation"), Footprint.Exterior.Points[0].Z, 25.0);
	const FString* Building{Footprint.Attributes.Find(TEXT("building"))};
	TestTrue(TEXT("Building attribute retained"), Building && *Building == TEXT("yes"));
	TestEqual(TEXT("OSM height extracted from other_tags"), Footprint.Attributes.FindRef(TEXT("height")), FString{TEXT("12.5")});
	TestEqual(TEXT("OSM levels extracted from other_tags"), Footprint.Attributes.FindRef(TEXT("building:levels")), FString{TEXT("4")});
	TestTrue(TEXT("Rerun succeeds"), Pipeline.Run({}).GetStatus() == EPipelineResultStatus::Success);
	TestEqual(TEXT("Rerun does not accumulate footprints"), Pipeline.Output.GetValue().Num(), 1);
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
	const auto Converted{Pipeline.Run({})};
	if (!TestTrue(TEXT("Inline OSM imports"), Converted.GetStatus() == EPipelineResultStatus::Success))
	{
		AddError(Converted.GetError().Message);
		return false;
	}
	if (!TestEqual(TEXT("Inline footprint count"), Pipeline.Output.GetValue().Num(), 1)) return false;
	TestTrue(TEXT("Inline geometry matches standard OSM"), Pipeline.Output.GetValue()[0].Exterior.Points == Footprint.Exterior.Points);
	TestTrue(TEXT("Inline rerun works"), Pipeline.Run({}).GetStatus() == EPipelineResultStatus::Success);
	TestEqual(TEXT("Inline rerun count"), Pipeline.Output.GetValue().Num(), 1);
	FString Unchanged{};
	FFileHelper::LoadFileToString(Unchanged, *Path);
	TestEqual(TEXT("Source unchanged"), Unchanged, Inline);
	FFileHelper::SaveStringToFile(Inline.Replace(TEXT(" lat=\"1\" lon=\"1\""), TEXT("")), *Path);
	const auto Missing{Pipeline.Run({})};
	TestTrue(TEXT("Missing coordinates reported"), Missing.GetStatus() == EPipelineResultStatus::Failure && Missing.GetError().Code == TEXT("MissingOSMNode"));
	TestFalse(TEXT("Missing node failure clears output"), Pipeline.Output.IsSet());
	FFileHelper::SaveStringToFile(Fixture, *Path);
	TestTrue(TEXT("Standard OSM works after inline import"), Pipeline.Run({}).GetStatus() == EPipelineResultStatus::Success);
	TestEqual(TEXT("Standard OSM count after inline import"), Pipeline.Output.GetValue().Num(), 1);
	const FString OriginalFilter{Pipeline.Params.AttributeFilter};
	Pipeline.Params.AttributeFilter = TEXT("building = 'no'");
	TestTrue(TEXT("Empty import succeeds"), Pipeline.Run({}).GetStatus() == EPipelineResultStatus::Success);
	if (!TestTrue(TEXT("Empty success sets output"), Pipeline.Output.IsSet())) return false;
	TestTrue(TEXT("Empty success contains an empty array"), Pipeline.Output.GetValue().IsEmpty());
	Pipeline.Params.AttributeFilter = OriginalFilter;
	Pipeline.Params.TargetCRS = TEXT("EPSG:4326");
	UBuildingPipelinePreset* Preset{NewObject<UBuildingPipelinePreset>()};
	Preset->OSMFile.FilePath = Path;
	Preset->bInvertY = false;
	Preset->ElevationCm = 42.0;
	FBuildingPipeline Configured{};
	Configured.Params.TargetCRS = TEXT("EPSG:3857");
	Configured.Params.Origin = Pipeline.Params.Origin;
	FProcessingPipeline& Processing{Configured};
	TestFalse(TEXT("Configure building preset"), Processing.Configure(*Preset).IsSet());
	TestEqual(TEXT("Configure preserves placement CRS"), Configured.Params.TargetCRS, FString{TEXT("EPSG:3857")});
	TestEqual(TEXT("Configure preserves placement origin"), Configured.Params.Origin, Pipeline.Params.Origin);
	TestFalse(TEXT("Preset controls Y direction"), Configured.Params.bInvertY);
	TestEqual(TEXT("Preset controls elevation"), Configured.Params.ElevationCm, 42.0);
	Preset->OSMFile.FilePath.Empty();
	TestTrue(TEXT("Synchronous base Run uses settings snapshot"), Processing.Run({}).GetStatus() == EPipelineResultStatus::Success);
	TestEqual(TEXT("Synchronous output"), Configured.Output.GetValue().Num(), 1);
	FCancellationSource Cancellation{};
	Cancellation.Cancel();
	TestTrue(TEXT("Cancelled run"), Processing.Run({.Cancellation = Cancellation.GetToken()}).GetStatus() == EPipelineResultStatus::Cancelled);
	TestTrue(TEXT("Cancelled run clears old output"), !Configured.Output.IsSet());
	TestTrue(TEXT("Wrong preset rejected"), Processing.Configure(*NewObject<UImagePipelinePreset>()).IsSet());
	const auto Invalid{Pipeline.Run({})};
	TestFalse(TEXT("Geographic output CRS rejected"), Invalid.GetStatus() == EPipelineResultStatus::Success);
	TestTrue(TEXT("Failure contains no partial output"), !Pipeline.Output.IsSet());
	FString ActualPath{};
	if (FParse::Value(FCommandLine::Get(), TEXT("BuildingOSMTestFile="), ActualPath))
	{
		Pipeline.Params.FilePath = ActualPath;
		Pipeline.Params.TargetCRS = TEXT("EPSG:3857");
		const auto Actual{Pipeline.Run({})};
		TestTrue(TEXT("Requested OSM imports"), Actual.GetStatus() == EPipelineResultStatus::Success);
		TestTrue(TEXT("Requested OSM has footprints"), Pipeline.Output.IsSet() && !Pipeline.Output.GetValue().IsEmpty());
		if (Actual.GetStatus() == EPipelineResultStatus::Failure) AddError(Actual.GetError().Message);
		AddInfo(FString::Printf(TEXT("Requested OSM imported %d footprints."), Pipeline.Output.GetValue().Num()));
	}
	return true;
}

#endif
