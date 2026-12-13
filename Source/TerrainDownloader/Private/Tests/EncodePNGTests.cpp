#include "Pipeline/ImagePipeline.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Misc/Paths.h"
#include "Misc/FileHelper.h"
#include "HAL/FileManager.h"
#include <limits>
THIRD_PARTY_INCLUDES_START
#include "gdal.h"
#include "ogr_spatialref.h"
THIRD_PARTY_INCLUDES_END

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEncodeHeightmapPNGTest, "GeoSim.Terrain.EncodePNG",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FEncodeHeightmapPNGTest::RunTest(const FString&)
{
	FImagePipeline Pipeline{};
    auto& Crop = Pipeline.Cropped;
	Crop = FRasterDataset{static_cast<GDALDataset*>(GDALCreate(GDALGetDriverByName("MEM"), "", 8, 1, 1, GDT_Float64, nullptr))};
	if (!TestNotNull(TEXT("Fixture dataset"), Crop.GetDataset())) return false;
	OGRSpatialReference CRS;
	CRS.importFromEPSG(4326);
	CRS.SetAxisMappingStrategy(OAMS_TRADITIONAL_GIS_ORDER);
	double Transform[6] = {1, 0.25, 0, 4, 0, -2};
	GDALSetSpatialRef(Crop.GetDataset(), &CRS);
	GDALSetGeoTransform(Crop.GetDataset(), Transform);
	double Values[] = {-200, -100, 0, 100, 200, -9999, std::numeric_limits<double>::quiet_NaN(), std::numeric_limits<double>::infinity()};
	GDALRasterBandH Band = GDALGetRasterBand(Crop.GetDataset(), 1);
	GDALSetRasterNoDataValue(Band, -9999);
	if (!TestTrue(TEXT("Write heights"), GDALRasterIO(Band, GF_Write, 0, 0, 8, 1, Values, 8, 1, GDT_Float64, 0, 0) == CE_None)) return false;
	const FString FilePath = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir()
		/ TEXT("TerrainTests") / (FGuid::NewGuid().ToString(EGuidFormats::Digits) + TEXT(".png")));
	ON_SCOPE_EXIT { IFileManager::Get().Delete(*FilePath); };
	FPNGParams PipelineHeightmapPNGSettings = {.FilePath = FilePath};
    auto& Encoder = Pipeline;
    Encoder.Parameters.PNG = PipelineHeightmapPNGSettings;
	auto Result = Encoder.EncodeHeightmapPNG({});
	if (!TestTrue(TEXT("Encode succeeds"), Result.GetStatus() == EImagePipelineResultStatus::Success)) return false;
	const auto Output = Pipeline.Heightmap.GetValue();
	TestEqual(TEXT("Output resolution uses dataset dimensions"), Output.Resolution, FIntPoint(8, 1));
	OGRSpatialReference OutputCRS;
	OutputCRS.SetFromUserInput(TCHAR_TO_UTF8(*Output.Bounds.CoordinateReferenceSystem));
	OutputCRS.SetAxisMappingStrategy(OAMS_TRADITIONAL_GIS_ORDER);
	TestTrue(TEXT("Bounds CRS derived from dataset"), OutputCRS.IsSame(&CRS) != 0);
	TestEqual(TEXT("Bounds retained"), Output.Bounds.MinX, 1.0);
	TestEqual(TEXT("Calculated minimum excludes NoData"), Output.MinElevationMeters, -200.0);
	TestEqual(TEXT("Calculated maximum excludes nonfinite pixels"), Output.MaxElevationMeters, 200.0);
	TestTrue(TEXT("PNG exists on disk"), FPaths::FileExists(FilePath));
	const FTCHARToUTF8 Path(*FilePath);
	GDALDatasetH PNG = GDALOpen(Path.Get(), GA_ReadOnly);
	if (!TestNotNull(TEXT("PNG decodes after source destruction"), PNG)) return false;
	ON_SCOPE_EXIT { GDALClose(PNG); };
	Band = GDALGetRasterBand(PNG, 1);
	TestTrue(TEXT("16-bit grayscale"), GDALGetRasterCount(PNG) == 1 && GDALGetRasterDataType(Band) == GDT_UInt16);
	uint16 Pixels[8] = {};
	TestTrue(TEXT("Read PNG samples"), GDALRasterIO(Band, GF_Read, 0, 0, 8, 1, Pixels, 8, 1, GDT_UInt16, 0, 0) == CE_None);
	const uint16 Expected[] = {1, 16385, 32768, 49152, 65535, 0, 0, 0};
	for (int32 Index = 0; Index < 8; ++Index) TestEqual(FString::Printf(TEXT("Encoded sample %d"), Index), Pixels[Index], Expected[Index]);
	if (TestEqual(TEXT("Returned height buffer size"), Output.HeightData.Num(), 8))
		for (int32 Index = 0; Index < 8; ++Index)
			TestEqual(TEXT("Height buffer matches saved PNG"), Output.HeightData[Index], Pixels[Index]);
	const FString UnusedPath = FilePath + TEXT(".unused.png");
	PipelineHeightmapPNGSettings = {.bSaveToFile = false, .FilePath = UnusedPath};
    auto MemoryResult = [&]() { Pipeline.Parameters.PNG = PipelineHeightmapPNGSettings; return Pipeline.EncodeHeightmapPNG({}); }();
	if (TestTrue(TEXT("Memory-only encoding succeeds"), MemoryResult.GetStatus() == EImagePipelineResultStatus::Success))
	{
		const auto& MemoryOutput = Pipeline.Heightmap.GetValue();
		TestTrue(TEXT("Memory samples match serialized samples"), MemoryOutput.HeightData == Output.HeightData);
		TestFalse(TEXT("No file created when saving disabled"), FPaths::FileExists(UnusedPath));
		TestEqual(TEXT("Memory-only range retained"), MemoryOutput.MaxElevationMeters, Output.MaxElevationMeters);
	}
	PipelineHeightmapPNGSettings = {.bSaveToFile = false};
	TestTrue(TEXT("Memory-only encoding needs no path"), [&]() { Pipeline.Parameters.PNG = PipelineHeightmapPNGSettings; return Pipeline.EncodeHeightmapPNG({}); }().GetStatus() == EImagePipelineResultStatus::Success);
	int HasNoData = FALSE;
	GDALGetRasterNoDataValue(Band, &HasNoData);
	TestTrue(TEXT("No PNG transparency from NoData metadata"), HasNoData == FALSE);
	TArray<uint8> PNGBytes;
	if (!TestTrue(TEXT("Read PNG header"), FFileHelper::LoadFileToArray(PNGBytes, *FilePath) && PNGBytes.Num() >= 33)) return false;
	TestEqual(TEXT("PNG bit depth"), PNGBytes[24], uint8(16));
	TestEqual(TEXT("PNG grayscale color type without alpha"), PNGBytes[25], uint8(0));
	for (int64 Offset = 8; Offset + 12 <= PNGBytes.Num();)
	{
		const uint32 Length = uint32(PNGBytes[Offset]) << 24 | uint32(PNGBytes[Offset + 1]) << 16
			| uint32(PNGBytes[Offset + 2]) << 8 | uint32(PNGBytes[Offset + 3]);
		TestFalse(TEXT("No tRNS transparency chunk"), FMemory::Memcmp(PNGBytes.GetData() + Offset + 4, "tRNS", 4) == 0);
		Offset += int64(Length) + 12;
	}
	FImagePipeline ConstantPipeline{};
    auto& Constant = ConstantPipeline.Cropped;
	Constant = FRasterDataset{static_cast<GDALDataset*>(GDALCreate(GDALGetDriverByName("MEM"), "", 1, 1, 1, GDT_Float32, nullptr))};
	if (!TestNotNull(TEXT("Constant fixture"), Constant.GetDataset())) return false;
	double ConstantTransform[6] = {0, 1, 0, 1, 0, -1};
	GDALSetSpatialRef(Constant.GetDataset(), &CRS);
	GDALSetGeoTransform(Constant.GetDataset(), ConstantTransform);
	const FString ConstantPath = FilePath + TEXT(".constant.png");
	ON_SCOPE_EXIT { IFileManager::Get().Delete(*ConstantPath); };
	GDALRasterBandH ConstantBand = GDALGetRasterBand(Constant.GetDataset(), 1);
	TestTrue(TEXT("Fill constant height"), GDALFillRaster(ConstantBand, 42, 0) == CE_None);
	FPNGParams ConstantPipelineHeightmapPNGSettings = {.FilePath = ConstantPath};
    auto& ConstantEncoder = ConstantPipeline;
    ConstantEncoder.Parameters.PNG = ConstantPipelineHeightmapPNGSettings;
	auto ConstantResult = ConstantEncoder.EncodeHeightmapPNG({});
	if (TestTrue(TEXT("Constant raster encodes"), ConstantResult.GetStatus() == EImagePipelineResultStatus::Success))
	{
		const auto& ConstantOutput = ConstantPipeline.Heightmap.GetValue();
		TestEqual(TEXT("Constant minimum"), ConstantOutput.MinElevationMeters, 42.0);
		TestEqual(TEXT("Constant maximum"), ConstantOutput.MaxElevationMeters, 42.0);
		TestTrue(TEXT("Constant sample buffer"), ConstantOutput.HeightData == TArray<uint16>({1}));
		GDALDatasetH ConstantPNG = GDALOpen(TCHAR_TO_UTF8(*ConstantPath), GA_ReadOnly);
		if (TestNotNull(TEXT("Constant PNG opens"), ConstantPNG))
		{
			uint16 Pixel = 0;
			TestTrue(TEXT("Read constant pixel"), GDALRasterIO(GDALGetRasterBand(ConstantPNG, 1), GF_Read, 0, 0, 1, 1, &Pixel, 1, 1, GDT_UInt16, 0, 0) == CE_None);
			TestEqual(TEXT("Constant pixel is valid"), Pixel, uint16(1));
			GDALClose(ConstantPNG);
		}
	}
	GDALSetRasterNoDataValue(ConstantBand, 42);
	auto EmptyResult = ConstantEncoder.EncodeHeightmapPNG({});
	if (TestTrue(TEXT("All NoData fails"), EmptyResult.GetStatus() == EImagePipelineResultStatus::Failure))
		TestEqual(TEXT("No valid range error"), EmptyResult.GetError().Code, FName(TEXT("NoValidElevations")));
	Crop.Close();
	TestTrue(TEXT("Missing raster rejected"), Encoder.EncodeHeightmapPNG({}).GetStatus() == EImagePipelineResultStatus::Failure);
	FTerrainCancellationSource Cancellation;
	Cancellation.Cancel();
	TestTrue(TEXT("Cancellation honored"), Encoder.EncodeHeightmapPNG({Cancellation.GetToken(), {}}).GetStatus() == EImagePipelineResultStatus::Cancelled);
	return true;
}
#endif
