#include "Pipeline/RoadPipeline.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRoadGroundImportTest, "GeoSim.Roads.Pipeline.GroundRoadsOnly",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRoadGroundImportTest::RunTest(const FString& Parameters)
{
    const FString Path{FPaths::CreateTempFilename(*FPaths::ProjectSavedDir(), TEXT("GroundRoads"), TEXT(".osm"))};
    ON_SCOPE_EXIT { IFileManager::Get().Delete(*Path); };
    FString XML{TEXT("<osm version=\"0.6\"><node id=\"1\" lat=\"1\" lon=\"1\"/>"
        "<node id=\"2\" lat=\"1\" lon=\"1.001\"/>")};
    int32 Id = 10;
    const auto AddWay = [&XML, &Id](const FString& Highway, const FString& Bridge, const FString& Tunnel)
    {
        XML += FString::Printf(TEXT("<way id=\"%d\"><nd ref=\"1\"/><nd ref=\"2\"/>"
            "<tag k=\"highway\" v=\"%s\"/>"), Id++, *Highway);
        if (!Bridge.IsEmpty()) XML += FString::Printf(TEXT("<tag k=\"bridge\" v=\"%s\"/>"), *Bridge);
        if (!Tunnel.IsEmpty()) XML += FString::Printf(TEXT("<tag k=\"tunnel\" v=\"%s\"/>"), *Tunnel);
        XML += TEXT("</way>");
    };
    AddWay(TEXT("residential"), TEXT(""), TEXT(""));
    AddWay(TEXT("service"), TEXT("no"), TEXT(""));
    AddWay(TEXT("tertiary"), TEXT(""), TEXT("no"));
    AddWay(TEXT("living_street"), TEXT("false"), TEXT("0"));
    AddWay(TEXT("motorway_link"), TEXT(""), TEXT(""));
    AddWay(TEXT("residential"), TEXT("yes"), TEXT(""));
    AddWay(TEXT("primary"), TEXT("viaduct"), TEXT(""));
    AddWay(TEXT("secondary"), TEXT(""), TEXT("building_passage"));
    AddWay(TEXT("service"), TEXT(""), TEXT("yes"));
    for (const FString& Highway : TArray<FString>{TEXT("footway"), TEXT("path"), TEXT("cycleway"),
        TEXT("pedestrian"), TEXT("steps"), TEXT("construction"), TEXT("proposed")})
        AddWay(Highway, TEXT(""), TEXT(""));
    XML += TEXT("</osm>");
    if (!FFileHelper::SaveStringToFile(XML, *Path)) return false;
    FRoadPipeline Pipeline{};
    Pipeline.Params = FRoadImportParams{.FilePath = Path, .TargetCRS = TEXT("EPSG:3857")};
    const auto Result{Pipeline.Run({})};
    if (!TestTrue(TEXT("Ground road import succeeds"), Result.GetStatus() == EPipelineResultStatus::Success)) return false;
    if (!TestTrue(TEXT("Output exists"), Pipeline.Output.IsSet())) return false;
    if (!TestEqual(TEXT("Only five ground vehicle roads retained"), Pipeline.Output->Num(), 5)) return false;
    for (const FRoadSplinePath& Road : Pipeline.Output.GetValue())
        TestTrue(TEXT("Only expected source IDs retained"), Road.FeatureId >= 10 && Road.FeatureId <= 14);
    // Even an intentionally broad attribute filter cannot bypass the ground-road policy.
    Pipeline.Params.AttributeFilter.Empty();
    TestTrue(TEXT("Unfiltered layer imports"), Pipeline.Run({}).GetStatus() == EPipelineResultStatus::Success);
    TestTrue(TEXT("Ground filter still applies"), Pipeline.Output.IsSet() && Pipeline.Output->Num() == 5);
    return true;
}
#endif
