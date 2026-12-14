#include "ImageryDownloaderTests.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "LandscapeGenerator.h"
#include "ImagePipelinePreset.h"
#include "Landscape.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Engine/Texture2D.h"
#include "Editor.h"
#include "Subsystems/EditorAssetSubsystem.h"
#include "Misc/Guid.h"
#include "Misc/ScopeExit.h"
#include "Misc/FileHelper.h"
#include "Pipeline/BlockIOs.h"
#include "Engine/World.h"
#include "Tests/AutomationEditorCommon.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "HAL/FileManager.h"
THIRD_PARTY_INCLUDES_START
#include "gdal.h"
#include "cpl_vsi.h"
THIRD_PARTY_INCLUDES_END

FWaitForImageryDownload::FWaitForImageryDownload(ALandscapeGenerator* InActor, FAutomationTestBase* InTest)
	: Actor(InActor), Test(InTest), Deadline(FPlatformTime::Seconds() + 60) {}

bool FWaitForImageryDownload::Update()
{
	if (Actor->bIsRunning && FPlatformTime::Seconds() < Deadline) return false;
	Test->TestFalse(TEXT("Image download completes"), Actor->bIsRunning);
	Test->TestEqual(TEXT("Cropped image dimensions"), Actor->ImageryResolution, FIntPoint(4, 4));
	FRasterDataset Saved{static_cast<GDALDataset*>(GDALOpen(TCHAR_TO_UTF8(*Actor->ImagerySavedFilePath), GA_ReadOnly))};
	if (Test->TestNotNull(TEXT("Saved image opens"), Saved.GetDataset()))
	{
		GDALDatasetH Dataset = Saved.GetDataset();
		Test->TestEqual(TEXT("RGB preserved"), GDALGetRasterCount(Dataset), 3);
		uint8 Pixel{};
		Test->TestTrue(TEXT("Read color"), GDALRasterIO(GDALGetRasterBand(Dataset, 2), GF_Read, 0, 0, 1, 1, &Pixel, 1, 1, GDT_Byte, 0, 0) == CE_None);
		Test->TestEqual(TEXT("No height scaling of color"), Pixel, uint8(100));
	}
    if (Test->TestNotNull(TEXT("Imported texture asset"), Actor->ImportedImagery.Get())
        && Test->TestNotNull(TEXT("Persistent material instance"), Actor->ImageryMaterial.Get()))
    {
        auto* Instance = Actor->ImageryMaterial.Get();
        FLinearColor Height{}, LandscapeSize{};
        UTexture* Texture{};
        Test->TestTrue(TEXT("Imagery parameter set"), Instance->GetTextureParameterValue(FMaterialParameterInfo{TEXT("Imagery")}, Texture) && Texture == Actor->ImportedImagery.Get());
        Test->TestTrue(TEXT("Heightmap resolution parameter"), Instance->GetVectorParameterValue(FMaterialParameterInfo{TEXT("Heightmap Resolution")}, Height));
        Test->TestEqual(TEXT("Original heightmap width in R"), Height.R, float(Actor->HeightmapResolution.X));
        Test->TestEqual(TEXT("Original heightmap height in G"), Height.G, float(Actor->HeightmapResolution.Y));
        Test->TestTrue(TEXT("Landscape resolution parameter"), Instance->GetVectorParameterValue(FMaterialParameterInfo{TEXT("Landscape Resolution")}, LandscapeSize));
        Test->TestEqual(TEXT("Fitted Landscape width in R"), LandscapeSize.R, float(Actor->Resolution.X));
        Test->TestEqual(TEXT("Fitted Landscape height in G"), LandscapeSize.G, float(Actor->Resolution.Y));
        if (Actor->SpawnedLandscape.IsValid()) Test->TestTrue(TEXT("Material assigned to generated Landscape"), Actor->SpawnedLandscape->LandscapeMaterial == Instance);
        Test->TestTrue(TEXT("Color texture uses sRGB"), Actor->ImportedImagery->SRGB);
    }
	Saved.Close();
	IFileManager::Get().Delete(*Actor->ImagerySavedFilePath);
	IFileManager::Get().Delete(*(Actor->ImagerySavedFilePath + TEXT(".aux.xml")));
	IFileManager::Get().Delete(*(FPaths::ProjectSavedDir() / TEXT("TerrainTests/PipelineImage.png")));
	Test->TestTrue(TEXT("Landscape is created before imagery completes"), Actor->SpawnedLandscape.IsValid());
	if (Actor->SpawnedLandscape.IsValid()) Actor->GetWorld()->DestroyActor(Actor->SpawnedLandscape.Get());
	IFileManager::Get().Delete(*(FPaths::ProjectSavedDir() / TEXT("TerrainTests/GeneratorHeight.lerc")));
    auto* MaterialAsset = Actor->ImageryMaterial.Get();
    auto* TextureAsset = Actor->ImportedImagery.Get();
    Actor->ImageryMaterial = nullptr;
    Actor->ImportedImagery = nullptr;
    if (auto* Assets = GEditor->GetEditorSubsystem<UEditorAssetSubsystem>())
    {
        if (MaterialAsset) Assets->DeleteLoadedAsset(MaterialAsset);
        if (TextureAsset) Assets->DeleteLoadedAsset(TextureAsset);
    }
	Actor->GetWorld()->DestroyActor(Actor);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FImageryDownloaderTest, "GeoSim.Terrain.ImageryDownloader",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FImageryDownloaderTest::RunTest(const FString&)
{
	FString BaseUrl{};
	if (!FParse::Value(FCommandLine::Get(), TEXT("TerrainDownloadTestURL="), BaseUrl))
	{
		AddWarning(TEXT("Imagery integration requires TerrainDownloadTestURL."));
		return true;
	}
	const FString Fixture = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("TerrainTests/PipelineImage.png"));
	IFileManager::Get().MakeDirectory(*FPaths::GetPath(Fixture), true);
	FRasterDataset Seed{static_cast<GDALDataset*>(GDALCreate(GDALGetDriverByName("MEM"), "", 8, 8, 3, GDT_Byte, nullptr))};
	if (!TestNotNull(TEXT("Fixture"), Seed.GetDataset())) return false;
	for (int32 Band = 1; Band <= 3; ++Band)
		if (GDALFillRaster(GDALGetRasterBand(Seed.GetDataset(), Band), Band * 50, 0) != CE_None) return false;
	FRasterDataset PNG{static_cast<GDALDataset*>(GDALCreateCopy(GDALGetDriverByName("PNG"), TCHAR_TO_UTF8(*Fixture), Seed.GetDataset(), TRUE, nullptr, nullptr, nullptr))};
	if (!TestNotNull(TEXT("Fixture PNG"), PNG.GetDataset())) return false;
	PNG.Close();
	UWorld* World = FAutomationEditorCommonUtils::CreateNewMap();
	ALandscapeGenerator* Actor = World->SpawnActor<ALandscapeGenerator>();
	Actor->GenerateLandscape();
	TestFalse(TEXT("Missing preset does not queue work"), Actor->bIsRunning);
    // A standalone LERC tile lets the generator complete its required heightmap stage.
    const FString MemoryDir = TEXT("/vsimem/GeneratorHeight_") + FGuid::NewGuid().ToString();
    VSIMkdir(TCHAR_TO_UTF8(*MemoryDir), 0755);
    ON_SCOPE_EXIT { VSIRmdirRecursive(TCHAR_TO_UTF8(*MemoryDir)); };
    FRasterDataset Elevation{static_cast<GDALDataset*>(GDALCreate(GDALGetDriverByName("MEM"), "", 4, 4, 1, GDT_Float32, nullptr))};
    float Values[16]{};
    for (int32 Index = 0; Index < 16; ++Index) Values[Index] = -100 + Index * 20;
    if (GDALRasterIO(GDALGetRasterBand(Elevation.GetDataset(), 1), GF_Write, 0, 0, 4, 4, Values, 4, 4, GDT_Float32, 0, 0) != CE_None) return false;
    const FTCHARToUTF8 DataOption{*(TEXT("DATANAME=") + MemoryDir / TEXT("tile.lrc"))};
    char* Options[]{const_cast<char*>("COMPRESS=LERC"), const_cast<char*>("BLOCKSIZE=4"), const_cast<char*>(DataOption.Get()), nullptr};
    FRasterDataset Encoded{static_cast<GDALDataset*>(GDALCreateCopy(GDALGetDriverByName("MRF"), TCHAR_TO_UTF8(*(MemoryDir / TEXT("tile.mrf"))), Elevation.GetDataset(), FALSE, Options, nullptr, nullptr))};
    if (!TestNotNull(TEXT("Encode height fixture"), Encoded.GetDataset())) return false;
    Encoded.Close();
    vsi_l_offset Length{};
    const uint8* Buffer = VSIGetMemFileBuffer(TCHAR_TO_UTF8(*(MemoryDir / TEXT("tile.lrc"))), &Length, FALSE);
    if (!Buffer || Length == 0 || Length > MAX_int32) return false;
    TArray<uint8> Bytes{};
    Bytes.Append(Buffer, static_cast<int32>(Length));
    if (!FFileHelper::SaveArrayToFile(Bytes, *(FPaths::ProjectSavedDir() / TEXT("TerrainTests/GeneratorHeight.lerc")))) return false;
    Actor->HeightmapPreset = NewObject<UImagePipelinePreset>(Actor);
    Actor->HeightmapPreset->bSavePNGToFile = false;
    Actor->HeightmapPreset->CoordinateReferenceSystem = TEXT("EPSG:3857");
    Actor->HeightmapPreset->ZoomLevel = 14;
    constexpr double Span = 40075016.685578488 / 16384;
    constexpr double WorldHalf = 20037508.342789244;
    const double West = -WorldHalf + 10000 * Span;
    const double North = WorldHalf - 4000 * Span;
    Actor->HeightmapPreset->Minimum = FVector2D{West + 0.25 * Span, North - 0.75 * Span};
    Actor->HeightmapPreset->Maximum = FVector2D{West + 0.75 * Span, North - 0.25 * Span};
    Actor->HeightmapPreset->TileUrlTemplate = BaseUrl + TEXT("/generator-height");
    Actor->ImageryPreset = DuplicateObject<UImagePipelinePreset>(Actor->HeightmapPreset, Actor);
    Actor->ImageryPreset->OutputType = EImagePipelineOutputType::Imagery;
    Actor->ImageryPreset->TileUrlTemplate = BaseUrl + TEXT("/imagery");
    Actor->ImageryPreset->OutputFilePath = TEXT("TerrainTests/ImageryActorOutput.png");
	Actor->GenerateLandscape();
	TestTrue(TEXT("Download returns immediately"), Actor->bIsRunning);
	Actor->ImageryPreset->TileUrlTemplate = TEXT("invalid://edited");
    Actor->HeightmapPreset->TileUrlTemplate = TEXT("invalid://edited-height"); // Settings are captured before work starts.
	Actor->GenerateLandscape(); // Repeated clicks must not queue another job.
	ADD_LATENT_AUTOMATION_COMMAND(FWaitForImageryDownload(Actor, this));
	return true;
}
#endif
