#include "ImagePipelinePreset.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FImagePipelinePresetTest, "GeoSim.Terrain.Preset", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FImagePipelinePresetTest::RunTest(const FString&)
{
    auto* Preset = NewObject<UImagePipelinePreset>();
    TestFalse(TEXT("Imagery is optional by default"), Preset->bDownloadImagery);
    TestNull(TEXT("No pixel layout option exposed"), UImagePipelinePreset::StaticClass()->FindPropertyByName(TEXT("PixelLayout")));
    TestNull(TEXT("No mosaic policy option exposed"), UImagePipelinePreset::StaticClass()->FindPropertyByName(TEXT("NoDataPolicy")));
    Preset->AreaInput = EImagePipelineAreaInput::Area;
    Preset->CoordinateReferenceSystem = TEXT("EPSG:2227");
    Preset->Center = FVector2D{6300002, 2100002};
    Preset->HalfExtent = FVector2D{1, 2};
    const auto Bounds = Preset->GetBounds();
    TestEqual(TEXT("Preset bounds keep native units"), Bounds.MinX, 6300001.0);
    TestEqual(TEXT("Preset half extent defines bounds"), Bounds.MaxY, 2100004.0);
    TestEqual(TEXT("Preset bounds retain CRS"), Bounds.CoordinateReferenceSystem, FString(TEXT("EPSG:2227")));
    return true;
}
#endif
