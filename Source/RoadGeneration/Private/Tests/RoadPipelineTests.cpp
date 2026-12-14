#include "Pipeline/RoadPipeline.h"
#include "RoadPipelinePreset.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRoadPipelineImportTest, "GeoSim.Roads.Pipeline.ImportOSM",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRoadPipelineImportTest::RunTest(const FString& Parameters)
{
    const FString Path{FPaths::CreateTempFilename(*FPaths::ProjectSavedDir(), TEXT("RoadPipeline"), TEXT(".osm"))};
    ON_SCOPE_EXIT { IFileManager::Get().Delete(*Path); };
    const FString Fixture{TEXT(
        "<osm version=\"0.6\">"
        "<node id=\"1\" lat=\"1\" lon=\"1\"/>"
        "<node id=\"2\" lat=\"1\" lon=\"1.001\"/>"
        "<node id=\"3\" lat=\"1.001\" lon=\"1.001\"/>"
        "<way id=\"10\"><nd ref=\"1\"/><nd ref=\"2\"/><nd ref=\"3\"/>"
        "<tag k=\"highway\" v=\"residential\"/><tag k=\"bridge\" v=\"no\"/></way>"
        "<way id=\"11\"><nd ref=\"1\"/><nd ref=\"2\"/><nd ref=\"3\"/><nd ref=\"1\"/>"
        "<tag k=\"highway\" v=\"service\"/><tag k=\"junction\" v=\"roundabout\"/></way>"
        "</osm>")};
    if (!TestTrue(TEXT("Write fixture"), FFileHelper::SaveStringToFile(Fixture, *Path))) return false;
    FRoadPipeline Pipeline{};
    Pipeline.Params = FRoadImportParams{.FilePath = Path, .TargetCRS = TEXT("EPSG:3857"),
        .Origin = FVector2D{111319.490793, 111325.142866}, .ElevationCm = 25.0};
    const auto Result{Pipeline.Run({})};
    if (!TestTrue(TEXT("Import succeeds"), Result.GetStatus() == EPipelineResultStatus::Success))
    {
        AddError(Result.GetError().Message);
        return false;
    }
    if (!TestTrue(TEXT("Output exists"), Pipeline.Output.IsSet())) return false;
    if (!TestEqual(TEXT("Two roads"), Pipeline.Output->Num(), 2)) return false;
    const FRoadSplinePath Open{(*Pipeline.Output)[0]};
    TestFalse(TEXT("Open road stays open"), Open.bClosedLoop);
    TestTrue(TEXT("Original OSM node IDs retained"), Open.NodeIds == TArray<int64>{1, 2, 3});
    if (!TestEqual(TEXT("Three nodes"), Open.Points.Num(), 3)) return false;
    TestTrue(TEXT("Projected meters become centimeters"), FMath::IsNearlyEqual(Open.Points[1].X, 11131.949079, 0.01));
    TestTrue(TEXT("North maps to negative Y"), Open.Points[2].Y < -11131.0);
    TestEqual(TEXT("Elevation retained"), Open.Points[0].Z, 25.0);
    TestEqual(TEXT("Bridge tag extracted"), Open.Attributes.FindRef(TEXT("bridge")), FString{TEXT("no")});
    TestEqual(TEXT("Highway retained"), Open.Attributes.FindRef(TEXT("highway")), FString{TEXT("residential")});
    TestTrue(TEXT("Roundabout closes"), (*Pipeline.Output)[1].bClosedLoop);
    TestEqual(TEXT("Closing node omitted"), (*Pipeline.Output)[1].Points.Num(), 3);
    TestTrue(TEXT("Loop node IDs align with points"), (*Pipeline.Output)[1].NodeIds == TArray<int64>{1, 2, 3});
    FString Inline{Fixture};
    const int32 FirstNode{Inline.Find(TEXT("<node"))};
    Inline.RemoveAt(FirstNode, Inline.Find(TEXT("<way")) - FirstNode);
    Inline.ReplaceInline(TEXT("<nd ref=\"1\"/>"), TEXT("<nd ref=\"30\" lat=\"1\" lon=\"1\"/>"));
    Inline.ReplaceInline(TEXT("<nd ref=\"2\"/>"), TEXT("<nd ref=\"10\" lat=\"1\" lon=\"1.001\"/>"));
    Inline.ReplaceInline(TEXT("<nd ref=\"3\"/>"), TEXT("<nd ref=\"20\" lat=\"1.001\" lon=\"1.001\"/>"));
    Pipeline.Dataset.Close();
    if (!TestTrue(TEXT("Write inline fixture"), FFileHelper::SaveStringToFile(Inline, *Path))) return false;
    if (!TestTrue(TEXT("Inline coordinates import"), Pipeline.Run({}).GetStatus() == EPipelineResultStatus::Success)) return false;
    if (!TestEqual(TEXT("Rerun replaces output"), Pipeline.Output->Num(), 2)) return false;
    TestTrue(TEXT("Normalized geometry matches"), (*Pipeline.Output)[0].Points == Open.Points);
    TestTrue(TEXT("Inline OSM node IDs retained in way order"), (*Pipeline.Output)[0].NodeIds == TArray<int64>{30, 10, 20});
    FString Unchanged{};
    FFileHelper::LoadFileToString(Unchanged, *Path);
    TestEqual(TEXT("Source file preserved"), Unchanged, Inline);
    Pipeline.Dataset.Close();
    if (!FFileHelper::SaveStringToFile(Inline.Replace(TEXT(" lat=\"1\" lon=\"1\""), TEXT("")), *Path)) return false;
    const auto Missing{Pipeline.Run({})};
    TestTrue(TEXT("Missing node reported"), Missing.GetStatus() == EPipelineResultStatus::Failure
        && Missing.GetError().Code == TEXT("MissingOSMNode"));
    TestFalse(TEXT("Failure clears stale output"), Pipeline.Output.IsSet());
    Pipeline.Dataset.Close();
    if (!FFileHelper::SaveStringToFile(Fixture, *Path)) return false;
    Pipeline.Params.AttributeFilter = TEXT("highway = 'motorway'");
    TestTrue(TEXT("Empty filter succeeds"), Pipeline.Run({}).GetStatus() == EPipelineResultStatus::Success);
    TestTrue(TEXT("Empty success has empty output"), Pipeline.Output.IsSet() && Pipeline.Output->IsEmpty());
    Pipeline.Params.TargetCRS = TEXT("EPSG:4326");
    TestTrue(TEXT("Geographic target rejected"), Pipeline.Run({}).GetStatus() == EPipelineResultStatus::Failure);
    return true;
}
#endif
