#include "Pipeline/RoadPathClipping.h"
#include "Pipeline/RoadPipeline.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRoadPathClippingTest, "GeoSim.Roads.Geometry.Clipping",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRoadPathClippingTest::RunTest(const FString& Parameters)
{
    const FBox2D Bounds{FVector2D{0.0, 0.0}, FVector2D{10.0, 10.0}};
    FRoadSplinePath Path{.FeatureId = 42, .Attributes = {{TEXT("highway"), TEXT("tertiary")}},
        .Points = {FVector{-5.0, 5.0, 0.0}, FVector{15.0, 5.0, 0.0}}, .NodeIds = {1, 2}};
    const auto Crossing{ClipRoadPath(Path, Bounds)};
    if (!TestEqual(TEXT("Outside endpoints still produce crossing"), Crossing.Num(), 1)) return false;
    TestTrue(TEXT("Clipped entry"), Crossing[0].Points[0].Equals(FVector{0.0, 5.0, 0.0}));
    TestTrue(TEXT("Clipped exit"), Crossing[0].Points.Last().Equals(FVector{10.0, 5.0, 0.0}));
    TestTrue(TEXT("Artificial boundary endpoints have no shared-node identity"), Crossing[0].NodeIds == TArray<int64>{0, 0});
    TestEqual(TEXT("Source ID retained"), Crossing[0].FeatureId, int64{42});
    TestEqual(TEXT("Source class retained"), Crossing[0].Attributes.FindRef(TEXT("highway")), FString{TEXT("tertiary")});
    TestTrue(TEXT("Source geometry unchanged"), Path.Points[0].Equals(FVector{-5.0, 5.0, 0.0}));
    Path.Points = {FVector{2.0, 2.0, 0.0}, FVector{15.0, 2.0, 0.0}, FVector{15.0, 8.0, 0.0}, FVector{2.0, 8.0, 0.0}};
    Path.NodeIds = {1, 2, 3, 4};
    const auto Split{ClipRoadPath(Path, Bounds)};
    if (!TestEqual(TEXT("Exit and reentry produce separate splines"), Split.Num(), 2)) return false;
    TestTrue(TEXT("Clipping retains real node identities and marks new endpoints"), Split[0].NodeIds == TArray<int64>{1, 0}
        && Split[1].NodeIds == TArray<int64>{0, 4});
    TestTrue(TEXT("First piece exits on original segment"), Split[0].Points.Last().Equals(FVector{10.0, 2.0, 0.0}));
    TestTrue(TEXT("Second piece reenters on original segment"), Split[1].Points[0].Equals(FVector{10.0, 8.0, 0.0}));
    Path.Points = {FVector{2.0, 2.0, 0.0}, FVector{8.0, 2.0, 0.0}, FVector{8.0, 8.0, 0.0}};
    Path.bClosedLoop = true;
    const auto Loop{ClipRoadPath(Path, Bounds)};
    TestTrue(TEXT("Interior closed loop preserves original points"), Loop.Num() == 1 && Loop[0].bClosedLoop
        && Loop[0].Points == Path.Points);
    Path.Points = {FVector{2.0, 2.0, 0.0}, FVector{15.0, 2.0, 0.0}, FVector{15.0, 8.0, 0.0}, FVector{2.0, 8.0, 0.0}};
    const auto ClippedLoop{ClipRoadPath(Path, Bounds)};
    TestTrue(TEXT("Clipped loop pieces join across original first node"), ClippedLoop.Num() == 1
        && !ClippedLoop[0].bClosedLoop && ClippedLoop[0].Points.Num() == 4);
    Path.Points = {FVector{-5.0, -5.0, 0.0}, FVector{-1.0, -1.0, 0.0}};
    Path.bClosedLoop = false;
    TestTrue(TEXT("Outside road omitted"), ClipRoadPath(Path, Bounds).IsEmpty());
    return true;
}
#endif
