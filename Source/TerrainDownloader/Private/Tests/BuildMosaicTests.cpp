#include "Blocks/BuildMosaic.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
THIRD_PARTY_INCLUDES_START
#include "gdal.h"
#include "ogr_spatialref.h"
THIRD_PARTY_INCLUDES_END

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBuildMosaicTest, "GeoSim.Terrain.BuildMosaic",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FBuildMosaicTest::RunTest(const FString&)
{
	OGRSpatialReference CRS;
	CRS.importFromEPSG(3857);
	CRS.SetAxisMappingStrategy(OAMS_TRADITIONAL_GIS_ORDER);
	auto MakeTile = [this, &CRS](double MinX, double Value)
	{
		FRasterDataset Tile;
		Tile = FRasterDataset{static_cast<GDALDataset*>(GDALCreate(GDALGetDriverByName("MEM"), "", 3, 3, 1, GDT_Float32, nullptr))};
		if (!const_cast<GDALDataset*>(Tile.GetDataset())) { AddError(TEXT("Cannot create fixture raster")); return Tile; }
		double Transform[6] = {MinX - 0.5, 1, 0, 2.5, 0, -1};
		TestTrue(TEXT("Fixture geotransform"), GDALSetGeoTransform(const_cast<GDALDataset*>(Tile.GetDataset()), Transform) == CE_None);
		TestTrue(TEXT("Fixture CRS"), GDALSetSpatialRef(const_cast<GDALDataset*>(Tile.GetDataset()), &CRS) == CE_None);
		TestTrue(TEXT("Fixture point samples"), Tile.SetPointSamples());
		TestTrue(TEXT("Fixture samples"), GDALFillRaster(GDALGetRasterBand(const_cast<GDALDataset*>(Tile.GetDataset()), 1), Value, 0) == CE_None);
		return Tile;
	};
	TArray<FRasterDataset> Tiles;
	Tiles.Add(MakeTile(0, 10));
	Tiles.Add(MakeTile(2, 20));
	Tiles.Add(MakeTile(6, 30)); // One missing sample column at X=5.
	auto* FirstSource = const_cast<GDALDataset*>(Tiles[0].GetDataset());
	auto Result = FBuildMosaic().Execute(Tiles, {});
	if (!TestTrue(TEXT("Mosaic succeeds"), Result.GetStatus() == EImagePipelineResultStatus::Success)) return false;
	TestTrue(TEXT("Successful mosaic transfers tiles to its owner"), Tiles.IsEmpty());
	auto Mosaic = Result.TakeOutput();
	TestEqual(TEXT("Point metadata preserved"), FString(UTF8_TO_TCHAR(GDALGetMetadataItem(
		const_cast<GDALDataset*>(Mosaic.GetDataset()), "AREA_OR_POINT", nullptr))), FString(TEXT("Point")));
	TestEqual(TEXT("Sources retained"), Mosaic.SourceTiles.Num(), 3);
	TestTrue(TEXT("Same dataset retained without copying pixels"), const_cast<GDALDataset*>(Mosaic.SourceTiles[0].GetDataset()) == FirstSource);
	TestEqual(TEXT("Virtual mosaic driver"), FString(UTF8_TO_TCHAR(GDALGetDriverShortName(GDALGetDatasetDriver(const_cast<GDALDataset*>(Mosaic.GetDataset()))))), FString(TEXT("VRT")));
	TestEqual(TEXT("Shared edge sample counted once"), GDALGetRasterXSize(const_cast<GDALDataset*>(Mosaic.GetDataset())), 9);
	TestEqual(TEXT("Sample rows preserved"), GDALGetRasterYSize(const_cast<GDALDataset*>(Mosaic.GetDataset())), 3);
	TestEqual(TEXT("Mosaic outer pixel extent"), Mosaic.GetBounds().TakeOutput().MaxX, 8.5);
	float Samples[9];
	if (!TestTrue(TEXT("Read virtual mosaic"), GDALRasterIO(GDALGetRasterBand(const_cast<GDALDataset*>(Mosaic.GetDataset()), 1), GF_Read,
		0, 1, 9, 1, Samples, 9, 1, GDT_Float32, 0, 0) == CE_None)) return false;
	TestEqual(TEXT("First tile samples"), Samples[1], 10.0f);
	TestEqual(TEXT("Shared edge uses last input"), Samples[2], 20.0f);
	TestEqual(TEXT("Second tile samples"), Samples[4], 20.0f);
	TestTrue(TEXT("Uncovered area is nodata"), FMath::IsNaN(Samples[5]));
	TestEqual(TEXT("Third tile samples"), Samples[8], 30.0f);

	TArray<FRasterDataset> Images{};
	for (int32 Index = 0; Index < 2; ++Index)
	{
		FRasterDataset Image{static_cast<GDALDataset*>(GDALCreate(GDALGetDriverByName("MEM"), "", 2, 2, 3, GDT_Byte, nullptr))};
		if (!TestNotNull(TEXT("RGB fixture"), Image.GetDataset())) return false;
		const double MinX = Index * 4;
		if (!TestFalse(TEXT("Image georeference"), Image.AddGeoreference({
			.CoordinateReferenceSystem = TEXT("EPSG:3857"), .MinX = MinX, .MinY = 0, .MaxX = MinX + 2, .MaxY = 2
		}, ETilePixelLayout::ImagePixels).IsSet())) return false;
		for (int32 Band = 1; Band <= 3; ++Band)
			if (!TestTrue(TEXT("RGB values"), GDALFillRaster(GDALGetRasterBand(
				const_cast<GDALDataset*>(Image.GetDataset()), Band), Index * Band * 50, 0) == CE_None)) return false;
		Images.Add(MoveTemp(Image));
	}
	auto ImageryResult = FBuildMosaic{{.NoDataPolicy = EMosaicNoDataPolicy::PreserveSource}}.Execute(Images, {});
	if (!TestTrue(TEXT("Imagery mosaic succeeds"), ImageryResult.GetStatus() == EImagePipelineResultStatus::Success)) return false;
	auto Imagery = ImageryResult.TakeOutput();
	GDALDatasetH ImageDataset = const_cast<GDALDataset*>(Imagery.GetDataset());
	TestEqual(TEXT("Area metadata preserved"), FString(UTF8_TO_TCHAR(GDALGetMetadataItem(ImageDataset, "AREA_OR_POINT", nullptr))), FString(TEXT("Area")));
	TestEqual(TEXT("RGB bands preserved"), GDALGetRasterCount(ImageDataset), 3);
	TestEqual(TEXT("Image pixel extent"), GDALGetRasterXSize(ImageDataset), 6);
	for (int32 Band = 1; Band <= 3; ++Band)
	{
		GDALRasterBandH RasterBand = GDALGetRasterBand(ImageDataset, Band);
		TestTrue(TEXT("Image type remains Byte"), GDALGetRasterDataType(RasterBand) == GDT_Byte);
		int HasNoData{};
		GDALGetRasterNoDataValue(RasterBand, &HasNoData);
		TestFalse(TEXT("No artificial image NoData value"), HasNoData != 0);
		uint8 Pixels[6]{};
		if (!TestTrue(TEXT("Read RGB mosaic"), GDALRasterIO(RasterBand, GF_Read, 0, 0, 6, 1, Pixels, 6, 1, GDT_Byte, 0, 0) == CE_None)) return false;
		TestEqual(TEXT("Valid black preserved"), Pixels[0], uint8(0));
		TestEqual(TEXT("Second image color"), Pixels[5], uint8(Band * 50));
		uint8 Mask{};
		if (!TestTrue(TEXT("Read black pixel mask"), GDALRasterIO(GDALGetMaskBand(RasterBand), GF_Read, 0, 0, 1, 1, &Mask, 1, 1, GDT_Byte, 0, 0) == CE_None)) return false;
		TestEqual(TEXT("Black pixel remains valid"), Mask, uint8(255));
	}

	TArray<FRasterDataset> WithNoData{};
	WithNoData.Add(MakeTile(0, 10));
	WithNoData.Add(MakeTile(6, 30));
	for (const FRasterDataset& Tile : WithNoData)
		TestTrue(TEXT("Fixture source NoData"), GDALSetRasterNoDataValue(GDALGetRasterBand(
			const_cast<GDALDataset*>(Tile.GetDataset()), 1), -9999) == CE_None);
	auto Preserved = FBuildMosaic{{.NoDataPolicy = EMosaicNoDataPolicy::PreserveSource}}.Execute(WithNoData, {});
	if (!TestTrue(TEXT("Source NoData mosaic succeeds"), Preserved.GetStatus() == EImagePipelineResultStatus::Success)) return false;
	auto PreservedMosaic = Preserved.TakeOutput();
	GDALRasterBandH PreservedBand = GDALGetRasterBand(const_cast<GDALDataset*>(PreservedMosaic.GetDataset()), 1);
	int HasNoData{};
	TestEqual(TEXT("Source NoData value retained"), GDALGetRasterNoDataValue(PreservedBand, &HasNoData), -9999.0);
	TestTrue(TEXT("Source NoData is defined"), HasNoData != 0);
	float Gap{};
	TestTrue(TEXT("Read preserved NoData gap"), GDALRasterIO(PreservedBand, GF_Read, 4, 1, 1, 1, &Gap, 1, 1, GDT_Float32, 0, 0) == CE_None);
	TestEqual(TEXT("Gap uses source NoData"), Gap, -9999.0f);

	TArray<FRasterDataset> MixedLayouts{};
	MixedLayouts.Add(MakeTile(0, 10));
	MixedLayouts.Add(MakeTile(2, 20));
	GDALSetMetadataItem(const_cast<GDALDataset*>(MixedLayouts[1].GetDataset()), "AREA_OR_POINT", "Area", nullptr);
	auto MixedResult = FBuildMosaic{}.Execute(MixedLayouts, {});
	TestTrue(TEXT("Mixed pixel layouts rejected"), MixedResult.GetStatus() == EImagePipelineResultStatus::Failure);
	TestEqual(TEXT("Failed mosaic preserves caller ownership"), MixedLayouts.Num(), 2);
	TestNotNull(TEXT("Failed mosaic preserves source dataset"), MixedLayouts[0].GetDataset());

	TArray<FRasterDataset> ByteTiles{};
	ByteTiles.Add(FRasterDataset{static_cast<GDALDataset*>(GDALCreate(GDALGetDriverByName("MEM"), "", 2, 2, 1, GDT_Byte, nullptr))});
	if (!TestFalse(TEXT("Byte fixture georeference"), ByteTiles[0].AddGeoreference({
		.CoordinateReferenceSystem = TEXT("EPSG:3857"), .MinX = 0, .MinY = 0, .MaxX = 2, .MaxY = 2
	}, ETilePixelLayout::ImagePixels).IsSet())) return false;
	TestTrue(TEXT("NaN policy rejected for Byte imagery"), FBuildMosaic{}.Execute(ByteTiles, {}).GetStatus() == EImagePipelineResultStatus::Failure);
	TArray<FRasterDataset> EmptyTiles{};
	TestTrue(TEXT("Empty input rejected"), FBuildMosaic().Execute(EmptyTiles, {}).GetStatus() == EImagePipelineResultStatus::Failure);
	TArray<FRasterDataset> Unopened;
	Unopened.Emplace();
	TestTrue(TEXT("Unopened input rejected"), FBuildMosaic().Execute(Unopened, {}).GetStatus() == EImagePipelineResultStatus::Failure);
	FTerrainCancellationSource Cancellation;
	Cancellation.Cancel();
	TestTrue(TEXT("Cancellation honored"), FBuildMosaic().Execute(EmptyTiles, {Cancellation.GetToken(), {}}).GetStatus() == EImagePipelineResultStatus::Cancelled);
	return true;
}
#endif
