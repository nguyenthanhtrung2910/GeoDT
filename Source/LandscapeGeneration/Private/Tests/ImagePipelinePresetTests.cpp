#include "ImagePipelinePreset.h"
#include "Pipeline/ImagePipeline.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FImagePipelinePresetTest, "GeoSim.Terrain.Preset", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FImagePipelinePresetTest::RunTest(const FString&)
{
    TestTrue(TEXT("Existing preset class path resolves after module rename"),
        LoadClass<UObject>(nullptr, TEXT("/Script/TerrainDownloader.ImagePipelinePreset")) == UImagePipelinePreset::StaticClass());
    auto* Preset = NewObject<UImagePipelinePreset>();
    TestTrue(TEXT("Preset defaults to heightmap output"), Preset->OutputType == EImagePipelineOutputType::Heightmap);
    TestNull(TEXT("Combined imagery toggle removed"), UImagePipelinePreset::StaticClass()->FindPropertyByName(TEXT("bDownloadImagery")));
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
    for (const auto OutputType : {EImagePipelineOutputType::Heightmap, EImagePipelineOutputType::Imagery})
    {
        Preset->OutputType = OutputType;
        Preset->TileUrlTemplate = TEXT("https://example.test/tiles/{z}/{x}/{y}");
        Preset->OutputFilePath = TEXT("TerrainTests/preset.png");
        Preset->bSavePNGToFile = false;
        FImagePipeline Pipeline{};
        FProcessingPipeline& Base = Pipeline;
        TestFalse(TEXT("Configure through abstract pipeline accepts image preset"), Base.Configure(*Preset).IsSet());
        const bool bImagery = OutputType == EImagePipelineOutputType::Imagery;
        TestEqual(TEXT("Output selected only from preset"), Pipeline.Parameters.bImagery, bImagery);
        TestTrue(TEXT("Pixel layout follows output type"), Pipeline.Parameters.Georeference.PixelLayout ==
            (bImagery ? ETilePixelLayout::ImagePixels : ETilePixelLayout::SharedEdgeSamples));
        TestTrue(TEXT("NoData policy follows output type"), Pipeline.Parameters.Mosaic.NoDataPolicy ==
            (bImagery ? EMosaicNoDataPolicy::PreserveSource : EMosaicNoDataPolicy::NaN));
        TestEqual(TEXT("Imagery always saves; heightmap saving is optional"), Pipeline.Parameters.PNG.bSaveToFile, bImagery);
        const bool ExpectedImagery = Pipeline.Parameters.bImagery;
        const auto Invalid = Base.Configure(*GetDefault<UDataAsset>());
        if (TestTrue(TEXT("Wrong asset type rejected"), Invalid.IsSet()))
            TestEqual(TEXT("Wrong asset error code"), Invalid->Code, FName{TEXT("InvalidPresetType")});
        TestEqual(TEXT("Rejected configuration preserves settings"), Pipeline.Parameters.bImagery, ExpectedImagery);
        Preset->TileUrlTemplate.Empty();
        TestFalse(TEXT("Configured settings survive preset edits"), Pipeline.Parameters.Download.ServiceUrl.IsEmpty());
    }
    return true;
}
#endif
