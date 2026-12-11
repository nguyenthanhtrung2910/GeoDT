#include "ImageryDownloaderTests.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "ImageryDownloader.h"
#include "Pipeline/BlockIOs.h"
#include "Engine/World.h"
#include "Tests/AutomationEditorCommon.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "HAL/FileManager.h"
THIRD_PARTY_INCLUDES_START
#include "gdal.h"
THIRD_PARTY_INCLUDES_END

FWaitForImageryDownload::FWaitForImageryDownload(AImageryDownloader* InActor, FAutomationTestBase* InTest)
	: Actor(InActor), Test(InTest), Deadline(FPlatformTime::Seconds() + 15) {}

bool FWaitForImageryDownload::Update()
{
	if (Actor->bIsRunning && FPlatformTime::Seconds() < Deadline) return false;
	Test->TestFalse(TEXT("Image download completes"), Actor->bIsRunning);
	Test->TestEqual(TEXT("Cropped image dimensions"), Actor->Resolution, FIntPoint(4, 4));
	FRasterDataset Saved{static_cast<GDALDataset*>(GDALOpen(TCHAR_TO_UTF8(*Actor->SavedFilePath), GA_ReadOnly))};
	if (Test->TestNotNull(TEXT("Saved image opens"), Saved.GetDataset()))
	{
		GDALDatasetH Dataset = const_cast<GDALDataset*>(Saved.GetDataset());
		Test->TestEqual(TEXT("RGB preserved"), GDALGetRasterCount(Dataset), 3);
		uint8 Pixel{};
		Test->TestTrue(TEXT("Read color"), GDALRasterIO(GDALGetRasterBand(Dataset, 2), GF_Read, 0, 0, 1, 1, &Pixel, 1, 1, GDT_Byte, 0, 0) == CE_None);
		Test->TestEqual(TEXT("No height scaling of color"), Pixel, uint8(100));
	}
	Saved.Close();
	IFileManager::Get().Delete(*Actor->SavedFilePath);
	IFileManager::Get().Delete(*(Actor->SavedFilePath + TEXT(".aux.xml")));
	IFileManager::Get().Delete(*(FPaths::ProjectSavedDir() / TEXT("TerrainTests/PipelineImage.png")));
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
		if (GDALFillRaster(GDALGetRasterBand(const_cast<GDALDataset*>(Seed.GetDataset()), Band), Band * 50, 0) != CE_None) return false;
	FRasterDataset PNG{static_cast<GDALDataset*>(GDALCreateCopy(GDALGetDriverByName("PNG"), TCHAR_TO_UTF8(*Fixture), const_cast<GDALDataset*>(Seed.GetDataset()), TRUE, nullptr, nullptr, nullptr))};
	if (!TestNotNull(TEXT("Fixture PNG"), PNG.GetDataset())) return false;
	PNG.Close();
	UWorld* World = FAutomationEditorCommonUtils::CreateNewMap();
	AImageryDownloader* Actor = World->SpawnActor<AImageryDownloader>();
	Actor->CoordinateReferenceSystem = TEXT("EPSG:3857");
	Actor->ZoomLevel = 2;
	constexpr double Span = 10018754.171394622;
	Actor->Minimum = FVector2D{-0.75 * Span, 0.25 * Span};
	Actor->Maximum = FVector2D{-0.25 * Span, 0.75 * Span};
	Actor->TileUrlTemplate = BaseUrl + TEXT("/imagery");
	Actor->OutputFilePath = TEXT("TerrainTests/ImageryActorOutput.png");
	Actor->DownloadImage();
	TestTrue(TEXT("Download returns immediately"), Actor->bIsRunning);
	Actor->TileUrlTemplate = TEXT("invalid://edited"); // Settings are captured before work starts.
	Actor->DownloadImage(); // Repeated clicks must not queue another job.
	ADD_LATENT_AUTOMATION_COMMAND(FWaitForImageryDownload(Actor, this));
	return true;
}
#endif
