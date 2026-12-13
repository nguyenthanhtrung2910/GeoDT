#include "Pipeline/ImagePipeline.h"


#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "HAL/FileManager.h"
THIRD_PARTY_INCLUDES_START
#include "gdal.h"
#include "ogr_spatialref.h"
THIRD_PARTY_INCLUDES_END

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEncodeImagePNGTest, "GeoSim.Terrain.EncodeImagePNG",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FEncodeImagePNGTest::RunTest(const FString&)
{
	const FString Directory = FPaths::ProjectSavedDir() / TEXT("TerrainTests") / FGuid::NewGuid().ToString();
	ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*Directory, false, true); };
	for (const GDALDataType Type : {GDT_Byte, GDT_UInt16})
	for (const int32 Bands : {3, 4})
	for (const bool bSaveToFile : {false, true})
	{
		FImagePipeline Pipeline{};
        auto& Source = Pipeline.Cropped;
        Source = FRasterDataset{static_cast<GDALDataset*>(GDALCreate(GDALGetDriverByName("MEM"), "", 3, 2, Bands, Type, nullptr))};
		if (!TestNotNull(TEXT("Fixture dataset"), Source.GetDataset())) return false;
        GDALDatasetH Dataset = Source.GetDataset();
        OGRSpatialReference CRS{};
        CRS.importFromEPSG(4326);
        CRS.SetAxisMappingStrategy(OAMS_TRADITIONAL_GIS_ORDER);
        const double Transform[6]{10, 1, 0, 22, 0, -1};
        if (!TestTrue(TEXT("Fixture bounds"), GDALSetSpatialRef(Dataset, &CRS) == CE_None
            && GDALSetGeoTransform(Dataset, Transform) == CE_None)) return false;

		for (int32 Band = 1; Band <= Bands; ++Band)
		{
			uint16 Values[6]{0, 1, uint16(Band * 20), 127, 200, uint16(Type == GDT_Byte ? 255 : 60000)};
			if (!TestTrue(TEXT("Write fixture"), GDALRasterIO(GDALGetRasterBand(Dataset, Band), GF_Write,
				0, 0, 3, 2, Values, 3, 2, GDT_UInt16, 0, 0) == CE_None)) return false;
		}
		const FString Path = Directory / FString::Printf(TEXT("Image_%d_%d_%d.png"), int32(Type), Bands, int32(bSaveToFile));
		FPNGParams PipelineImageryPNGSettings{.bSaveToFile = bSaveToFile, .FilePath = Path};
        auto& Encoder = Pipeline;
    Encoder.Parameters.PNG = PipelineImageryPNGSettings;
        PipelineImageryPNGSettings.FilePath.Empty(); // The block retains its own settings snapshot.
        auto Result = Encoder.EncodeImagePNG({});
		if (!TestTrue(TEXT("Save image"), Result.GetStatus() == EImagePipelineResultStatus::Success)) return false;
		const auto Output = Pipeline.Imagery.GetValue();
		TestEqual(TEXT("Image dimensions"), Output.Resolution, FIntPoint(3, 2));
		TestEqual(TEXT("Saved path"), Output.FilePath, FPaths::ConvertRelativePathToFull(Path));
		TestEqual(TEXT("Bounds preserve CRS units"), Output.Bounds.MinX, 10.0);
		TestEqual(TEXT("Bounds preserve outer edges"), Output.Bounds.MaxY, 22.0);
		FRasterDataset Readback{static_cast<GDALDataset*>(GDALOpen(TCHAR_TO_UTF8(*Output.FilePath), GA_ReadOnly))};
		if (!TestNotNull(TEXT("Reopen PNG"), Readback.GetDataset())) return false;
		GDALDatasetH Saved = Readback.GetDataset();
		TestEqual(TEXT("Preserve band count"), GDALGetRasterCount(Saved), Bands);
		for (int32 Band = 1; Band <= Bands; ++Band)
		{
			GDALRasterBandH SavedBand = GDALGetRasterBand(Saved, Band);
			TestTrue(TEXT("Preserve sample type"), GDALGetRasterDataType(SavedBand) == Type);
			uint16 Pixels[6]{};
			if (!TestTrue(TEXT("Read saved pixels"), GDALRasterIO(SavedBand, GF_Read, 0, 0, 3, 2, Pixels, 3, 2, GDT_UInt16, 0, 0) == CE_None)) return false;
			const uint16 Expected[6]{0, 1, uint16(Band * 20), 127, 200, uint16(Type == GDT_Byte ? 255 : 60000)};
			for (int32 Index = 0; Index < 6; ++Index) TestEqual(TEXT("Exact pixel/alpha value"), Pixels[Index], Expected[Index]);
		}
		if (Bands == 4) TestTrue(TEXT("Alpha channel preserved"), GDALGetRasterColorInterpretation(GDALGetRasterBand(Saved, 4)) == GCI_AlphaBand);
		PipelineImageryPNGSettings = {};
		TestTrue(TEXT("Missing path rejected"), [&]() { Pipeline.Parameters.PNG = PipelineImageryPNGSettings; return Pipeline.EncodeImagePNG({}); }().GetStatus() == EImagePipelineResultStatus::Failure);
	}
	FImagePipeline CancelledPipeline{};
	FTerrainCancellationSource Cancellation{};
	Cancellation.Cancel();
	TestTrue(TEXT("Cancellation honored"), [&]() { CancelledPipeline.Parameters.PNG = FPNGParams{}; return CancelledPipeline.EncodeImagePNG({Cancellation.GetToken(), {}}); }().GetStatus() == EImagePipelineResultStatus::Cancelled);
	return true;
}
#endif
