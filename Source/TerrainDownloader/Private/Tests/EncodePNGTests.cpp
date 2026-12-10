#include "Stages/EncodePNG.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Misc/Paths.h"
#include "HAL/FileManager.h"
#include <limits>
THIRD_PARTY_INCLUDES_START
#include "gdal.h"
THIRD_PARTY_INCLUDES_END

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEncodePNGTest, "GeoSim.Terrain.EncodePNG",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FEncodePNGTest::RunTest(const FString&)
{
	FCroppedMosaic Crop;
	Crop.Bounds = {TEXT("EPSG:4326"), 1, 2, 3, 4};
	Crop.Dataset = static_cast<GDALDataset*>(GDALCreate(GDALGetDriverByName("MEM"), "", 8, 1, 1, GDT_Float64, nullptr));
	if (!TestNotNull(TEXT("Fixture dataset"), Crop.Dataset)) return false;
	double Values[] = {-200, -100, 0, 100, 200, -9999, std::numeric_limits<double>::quiet_NaN(), std::numeric_limits<double>::infinity()};
	GDALRasterBandH Band = GDALGetRasterBand(Crop.Dataset, 1);
	GDALSetRasterNoDataValue(Band, -9999);
	if (!TestTrue(TEXT("Write heights"), GDALRasterIO(Band, GF_Write, 0, 0, 8, 1, Values, 8, 1, GDT_Float64, 0, 0) == CE_None)) return false;
	const FString FilePath = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir()
		/ TEXT("TerrainTests") / (FGuid::NewGuid().ToString(EGuidFormats::Digits) + TEXT(".png")));
	ON_SCOPE_EXIT { IFileManager::Get().Delete(*FilePath); };
	FEncodePNG Encoder({.FilePath = FilePath});
	auto Result = Encoder.Execute(MoveTemp(Crop), {});
	if (!TestTrue(TEXT("Encode succeeds"), Result.GetStatus() == ETerrainResultStatus::Success)) return false;
	auto Output = Result.TakeOutput();
	TestEqual(TEXT("Output width uses dataset dimensions"), Output.Width, 8);
	TestEqual(TEXT("Bounds CRS retained"), Output.Bounds.CoordinateReferenceSystem, FString(TEXT("EPSG:4326")));
	TestEqual(TEXT("Bounds retained"), Output.Bounds.MinX, 1.0);
	TestEqual(TEXT("Calculated minimum excludes NoData"), Output.Encoding.MinElevationMeters, -200.0);
	TestEqual(TEXT("Calculated maximum excludes nonfinite pixels"), Output.Encoding.MaxElevationMeters, 200.0);
	TestEqual(TEXT("Output file path"), Output.FilePath, FilePath);
	TestTrue(TEXT("PNG exists on disk"), FPaths::FileExists(Output.FilePath));
	const FTCHARToUTF8 Path(*Output.FilePath);
	GDALDatasetH PNG = GDALOpen(Path.Get(), GA_ReadOnly);
	if (!TestNotNull(TEXT("PNG decodes after source destruction"), PNG)) return false;
	ON_SCOPE_EXIT { GDALClose(PNG); };
	Band = GDALGetRasterBand(PNG, 1);
	TestTrue(TEXT("16-bit grayscale"), GDALGetRasterCount(PNG) == 1 && GDALGetRasterDataType(Band) == GDT_UInt16);
	uint16 Pixels[8] = {};
	TestTrue(TEXT("Read PNG samples"), GDALRasterIO(Band, GF_Read, 0, 0, 8, 1, Pixels, 8, 1, GDT_UInt16, 0, 0) == CE_None);
	const uint16 Expected[] = {1, 16385, 32768, 49152, 65535, 0, 0, 0};
	for (int32 Index = 0; Index < 8; ++Index) TestEqual(FString::Printf(TEXT("Encoded sample %d"), Index), Pixels[Index], Expected[Index]);
	int HasNoData = FALSE;
	TestEqual(TEXT("Zero is NoData"), GDALGetRasterNoDataValue(Band, &HasNoData), 0.0);
	TestTrue(TEXT("PNG carries NoData"), HasNoData != FALSE);
	FCroppedMosaic Constant;
	Constant.Dataset = static_cast<GDALDataset*>(GDALCreate(GDALGetDriverByName("MEM"), "", 1, 1, 1, GDT_Float32, nullptr));
	if (!TestNotNull(TEXT("Constant fixture"), Constant.Dataset)) return false;
	const FString ConstantPath = FilePath + TEXT(".constant.png");
	ON_SCOPE_EXIT { IFileManager::Get().Delete(*ConstantPath); };
	GDALRasterBandH ConstantBand = GDALGetRasterBand(Constant.Dataset, 1);
	TestTrue(TEXT("Fill constant height"), GDALFillRaster(ConstantBand, 42, 0) == CE_None);
	FEncodePNG ConstantEncoder({.FilePath = ConstantPath});
	auto ConstantResult = ConstantEncoder.Execute(Constant, {});
	if (TestTrue(TEXT("Constant raster encodes"), ConstantResult.GetStatus() == ETerrainResultStatus::Success))
	{
		auto ConstantOutput = ConstantResult.TakeOutput();
		TestEqual(TEXT("Constant minimum"), ConstantOutput.Encoding.MinElevationMeters, 42.0);
		TestEqual(TEXT("Constant maximum"), ConstantOutput.Encoding.MaxElevationMeters, 42.0);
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
	auto EmptyResult = ConstantEncoder.Execute(Constant, {});
	if (TestTrue(TEXT("All NoData fails"), EmptyResult.GetStatus() == ETerrainResultStatus::Failure))
		TestEqual(TEXT("No valid range error"), EmptyResult.GetError().Code, FName(TEXT("NoValidElevations")));
	TestTrue(TEXT("Missing raster rejected"), Encoder.Execute({}, {}).GetStatus() == ETerrainResultStatus::Failure);
	FTerrainCancellationSource Cancellation;
	Cancellation.Cancel();
	TestTrue(TEXT("Cancellation honored"), Encoder.Execute({}, {Cancellation.GetToken(), {}}).GetStatus() == ETerrainResultStatus::Cancelled);
	return true;
}
#endif
