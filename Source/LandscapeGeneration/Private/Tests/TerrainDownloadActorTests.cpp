#include "LandscapeGenerator.h"
#include "ImagePipelinePreset.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/World.h"
#include "Landscape.h"
#include "Tests/AutomationEditorCommon.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Misc/FileHelper.h"
#include "HAL/FileManager.h"
THIRD_PARTY_INCLUDES_START
#include "gdal.h"
#include "cpl_vsi.h"
THIRD_PARTY_INCLUDES_END

namespace
{
class FWaitForTerrainActor : public IAutomationLatentCommand
{
public:
    FWaitForTerrainActor(UWorld* InWorld, ALandscapeGenerator* InActor, FAutomationTestBase* InTest,
        bool bInExpectLandscape, FString InFixturePath = {})
        : World(InWorld), Actor(InActor), Test(InTest), bExpectLandscape(bInExpectLandscape),
          FixturePath(MoveTemp(InFixturePath)), Deadline(FPlatformTime::Seconds() + 10) {}
    virtual ~FWaitForTerrainActor() override
    {
        if (!FixturePath.IsEmpty()) IFileManager::Get().Delete(*FixturePath);
    }
    virtual bool Update() override
    {
        if (Actor->bIsRunning && FPlatformTime::Seconds() < Deadline) return false;
        Test->TestFalse(TEXT("Terrain creation finishes without blocking the editor"), Actor->bIsRunning);
        if (Actor->bIsRunning) Actor->CancelDownload();
        if (bExpectLandscape)
        {
            ALandscape* Landscape = Actor->SpawnedLandscape.Get();
            if (Test->TestNotNull(TEXT("Spawn button automatically creates Landscape after preparation"), Landscape))
            {
                Test->TestTrue(TEXT("Landscape belongs to editor world"), Landscape->GetWorld() == World);
                Test->TestTrue(TEXT("Elevation range reaches the actor"), Actor->MinElevationMeters < Actor->MaxElevationMeters);
                Test->TestEqual(TEXT("Completed operation reports full progress"), Actor->Progress, 1.0);
                const FVector Center = Landscape->GetLoadedBounds().GetCenter();
                Test->TestTrue(TEXT("Landscape remains centered horizontally"), FMath::Abs(Center.X) < 0.01 && FMath::Abs(Center.Y) < 0.01);
                Actor->DeleteGeneratedLandscape();
                Test->TestFalse(TEXT("Delete button clears generated Landscape"), Actor->SpawnedLandscape.IsValid());
                Test->TestEqual(TEXT("Delete button clears resolution"), Actor->Resolution, FIntPoint{});
            }
        }
        else
        {
            Test->TestEqual(TEXT("Deletion completes after cancellation"), Actor->Status, FString(TEXT("Deleted generated Landscape and assets")));
            Test->TestFalse(TEXT("Cancellation prevents Landscape creation"), Actor->SpawnedLandscape.IsValid());
        }
        World->DestroyActor(Actor);
        return true;
    }
private:
    UWorld* World;
    ALandscapeGenerator* Actor;
    FAutomationTestBase* Test;
    bool bExpectLandscape;
    FString FixturePath;
    double Deadline;
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTerrainDownloadActorTest, "GeoSim.Terrain.DownloadActor",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FTerrainDownloadActorTest::RunTest(const FString&)
{
    UWorld* World = FAutomationEditorCommonUtils::CreateNewMap();
    if (!TestNotNull(TEXT("Test world"), World)) return false;
    ALandscapeGenerator* CancelledActor = World->SpawnActor<ALandscapeGenerator>();
    if (!TestNotNull(TEXT("Terrain actor spawns"), CancelledActor)) return false;
    const UFunction* Button = CancelledActor->FindFunction(GET_FUNCTION_NAME_CHECKED(ALandscapeGenerator, GenerateLandscape));
    TestTrue(TEXT("Spawn Landscape button exposed in editor"), Button && Button->GetBoolMetaData(TEXT("CallInEditor")));
    const UFunction* DeleteButton = CancelledActor->FindFunction(GET_FUNCTION_NAME_CHECKED(ALandscapeGenerator, DeleteGeneratedLandscape));
    TestTrue(TEXT("Delete button exposed in editor"), DeleteButton && DeleteButton->GetBoolMetaData(TEXT("CallInEditor")));
    TestNull(TEXT("Separate heightmap preparation button removed"), CancelledActor->FindFunction(TEXT("DownloadPNG")));
    CancelledActor->HeightmapPreset = NewObject<UImagePipelinePreset>(CancelledActor);
    TestTrue(TEXT("Existing actors default to bounds input"), CancelledActor->HeightmapPreset->AreaInput == EImagePipelineAreaInput::Bounds);
    // Area input uses native CRS units and ignores inactive bounds settings.
    CancelledActor->HeightmapPreset->AreaInput = EImagePipelineAreaInput::Area;


    CancelledActor->HeightmapPreset->CoordinateReferenceSystem = TEXT("EPSG:2227");
    CancelledActor->HeightmapPreset->Center = FVector2D(6300002, 2100002);
    CancelledActor->HeightmapPreset->HalfExtent = FVector2D(1, 1);
    CancelledActor->HeightmapPreset->Minimum = CancelledActor->HeightmapPreset->Maximum = FVector2D::ZeroVector;
    CancelledActor->HeightmapPreset->TileUrlTemplate = TEXT("http://127.0.0.1:18796/slow");
    CastChecked<UImagePipelinePreset>(CancelledActor->HeightmapPreset)->bSavePNGToFile = false;
    CancelledActor->GenerateLandscape();
    TestTrue(TEXT("Spawn button returns while preparation is queued"), CancelledActor->bIsRunning);
    CancelledActor->GenerateLandscape();
    TestTrue(TEXT("Repeated press does not start another operation"), CancelledActor->bIsRunning);
    CancelledActor->DeleteGeneratedLandscape();
    ADD_LATENT_AUTOMATION_COMMAND(FWaitForTerrainActor(World, CancelledActor, this, false));

    FString BaseUrl;
    if (!FParse::Value(FCommandLine::Get(), TEXT("TerrainDownloadTestURL="), BaseUrl))
    {
        AddWarning(TEXT("Automatic Landscape creation integration test skipped: no TerrainDownloadTestURL."));
        return true;
    }
    // The local HTTP fixture serves this generated LERC payload at /terrain.
    const FString FixturePath = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("TerrainTests/PipelineTile.lerc"));
    if (!TestTrue(TEXT("Create fixture directory"), IFileManager::Get().MakeDirectory(*FPaths::GetPath(FixturePath), true))) return false;
    const GDALDatasetH Seed = GDALCreate(GDALGetDriverByName("MEM"), "", 4, 4, 1, GDT_Float32, nullptr);
    if (!TestNotNull(TEXT("Create fixture raster"), Seed)) return false;
    ON_SCOPE_EXIT { GDALClose(Seed); };
    float Pixels[16];
    for (int32 Index = 0; Index < 16; ++Index) Pixels[Index] = -100.0f + Index * 20.0f;
    if (!TestTrue(TEXT("Write fixture heights"), GDALRasterIO(GDALGetRasterBand(Seed, 1), GF_Write,
        0, 0, 4, 4, Pixels, 4, 4, GDT_Float32, 0, 0) == CE_None)) return false;
    const FString MemoryDir = TEXT("/vsimem/TerrainWorkflow_") + FGuid::NewGuid().ToString();
    VSIMkdir(TCHAR_TO_UTF8(*MemoryDir), 0755);
    ON_SCOPE_EXIT { VSIRmdirRecursive(TCHAR_TO_UTF8(*MemoryDir)); };
    const FTCHARToUTF8 RasterPath(*(MemoryDir / TEXT("fixture.mrf")));
    const FTCHARToUTF8 DataPath(*(MemoryDir / TEXT("tile.lrc")));
    const FTCHARToUTF8 DataOption(*(TEXT("DATANAME=") + MemoryDir / TEXT("tile.lrc")));
    char* Options[] = {const_cast<char*>("COMPRESS=LERC"), const_cast<char*>("BLOCKSIZE=4"),
        const_cast<char*>(DataOption.Get()), const_cast<char*>("OPTIONS=LERC_PREC=0.001"), nullptr};
    const GDALDatasetH Encoded = GDALCreateCopy(GDALGetDriverByName("MRF"), RasterPath.Get(), Seed, FALSE, Options, nullptr, nullptr);
    if (!TestNotNull(TEXT("Encode LERC fixture"), Encoded)) return false;
    GDALClose(Encoded);
    vsi_l_offset Length = 0;
    const GByte* Buffer = VSIGetMemFileBuffer(DataPath.Get(), &Length, FALSE);
    if (!TestTrue(TEXT("LERC bytes available"), Buffer && Length > 0 && Length <= MAX_int32)) return false;
    TArray<uint8> Bytes;
    Bytes.Append(Buffer, static_cast<int32>(Length));
    if (!TestTrue(TEXT("Publish LERC fixture for local server"), FFileHelper::SaveArrayToFile(Bytes, *FixturePath))) return false;

    ALandscapeGenerator* Actor = World->SpawnActor<ALandscapeGenerator>();
    if (!TestNotNull(TEXT("Automatic spawn actor"), Actor)) return false;
    Actor->HeightmapPreset = NewObject<UImagePipelinePreset>(Actor);


    Actor->HeightmapPreset->CoordinateReferenceSystem = TEXT("EPSG:3857");
    Actor->HeightmapPreset->ZoomLevel = 20;
    constexpr double WorldHalf = 20037508.342789244;
    const double Span = 2 * WorldHalf / (int64(1) << 20);
    Actor->HeightmapPreset->Minimum = FVector2D(-WorldHalf + Span * 1.25, WorldHalf - Span * 1.75);
    Actor->HeightmapPreset->Maximum = FVector2D(-WorldHalf + Span * 1.75, WorldHalf - Span * 1.25);
    Actor->HeightmapPreset->TileUrlTemplate = BaseUrl + TEXT("/terrain");
    CastChecked<UImagePipelinePreset>(Actor->HeightmapPreset)->bSavePNGToFile = false;
    Actor->HeightmapPreset->OutputFilePath.Empty();
    Actor->GenerateLandscape();
    TestTrue(TEXT("Complete operation starts asynchronously"), Actor->bIsRunning);
    TestFalse(TEXT("Landscape is created only after preparation completes"), Actor->SpawnedLandscape.IsValid());
    // Changes in Details during preparation must not alter the captured request.
    Actor->HeightmapPreset->TileUrlTemplate = TEXT("invalid://changed");
    CastChecked<UImagePipelinePreset>(Actor->HeightmapPreset)->bSavePNGToFile = true;
    Actor->GenerateLandscape();
    ADD_LATENT_AUTOMATION_COMMAND(FWaitForTerrainActor(World, Actor, this, true, FixturePath));
    return true;
}
#endif
