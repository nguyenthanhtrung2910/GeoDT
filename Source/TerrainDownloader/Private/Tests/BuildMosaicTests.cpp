#include "Pipeline/ImagePipeline.h"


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
		FTile Tile{};
		Tile.Raster = FRasterDataset{static_cast<GDALDataset*>(GDALCreate(GDALGetDriverByName("MEM"), "", 3, 3, 1, GDT_Float32, nullptr))};
		if (!Tile.Raster.GetDataset()) { AddError(TEXT("Cannot create fixture raster")); return Tile; }
		double Transform[6] = {MinX - 0.5, 1, 0, 2.5, 0, -1};
		TestTrue(TEXT("Fixture geotransform"), GDALSetGeoTransform(Tile.Raster.GetDataset(), Transform) == CE_None);
		TestTrue(TEXT("Fixture CRS"), GDALSetSpatialRef(Tile.Raster.GetDataset(), &CRS) == CE_None);
		TestTrue(TEXT("Fixture point samples"), Tile.Raster.SetPointSamples());
		TestTrue(TEXT("Fixture samples"), GDALFillRaster(GDALGetRasterBand(Tile.Raster.GetDataset(), 1), Value, 0) == CE_None);
		return Tile;
	};
	FImagePipeline TilesPipeline{};
    auto& Tiles = TilesPipeline.Tiles;
	Tiles.Add(MakeTile(0, 10));
	Tiles.Add(MakeTile(2, 20));
	Tiles.Add(MakeTile(6, 30)); // One missing sample column at X=5.
	auto* FirstSource = Tiles[0].Raster.GetDataset();
	auto Result = [&]() { TilesPipeline.Parameters.Mosaic = FBuildMosaicParams{}; return TilesPipeline.BuildMosaic({}); }();
	if (!TestTrue(TEXT("Mosaic succeeds"), Result.GetStatus() == EImagePipelineResultStatus::Success)) return false;
	TestTrue(TEXT("Successful mosaic leaves source ownership with caller"), Tiles[0].Raster.GetDataset() == FirstSource);
	auto& Mosaic = TilesPipeline.Mosaic;
	TestEqual(TEXT("Point metadata preserved"), FString(UTF8_TO_TCHAR(GDALGetMetadataItem(
		Mosaic.GetDataset(), "AREA_OR_POINT", nullptr))), FString(TEXT("Point")));
	TestEqual(TEXT("Sources retained"), Tiles.Num(), 3);
	TestTrue(TEXT("Same dataset retained without copying pixels"), Tiles[0].Raster.GetDataset() == FirstSource);
	TestEqual(TEXT("Virtual mosaic driver"), FString(UTF8_TO_TCHAR(GDALGetDriverShortName(GDALGetDatasetDriver(Mosaic.GetDataset())))), FString(TEXT("VRT")));
	TestEqual(TEXT("Shared edge sample counted once"), GDALGetRasterXSize(Mosaic.GetDataset()), 9);
	TestEqual(TEXT("Sample rows preserved"), GDALGetRasterYSize(Mosaic.GetDataset()), 3);
	TestEqual(TEXT("Mosaic outer pixel extent"), Mosaic.GetBounds().TakeOutput().MaxX, 8.5);
	float Samples[9];
	if (!TestTrue(TEXT("Read virtual mosaic"), GDALRasterIO(GDALGetRasterBand(Mosaic.GetDataset(), 1), GF_Read,
		0, 1, 9, 1, Samples, 9, 1, GDT_Float32, 0, 0) == CE_None)) return false;
	TestEqual(TEXT("First tile samples"), Samples[1], 10.0f);
	TestEqual(TEXT("Shared edge uses last input"), Samples[2], 20.0f);
	TestEqual(TEXT("Second tile samples"), Samples[4], 20.0f);
	TestTrue(TEXT("Uncovered area is nodata"), FMath::IsNaN(Samples[5]));
	TestEqual(TEXT("Third tile samples"), Samples[8], 30.0f);
    TestFalse(TEXT("Close borrowed mosaic"), Mosaic.Close().IsSet());
    TestTrue(TEXT("Closing mosaic leaves source alive"), Tiles[0].Raster.GetDataset() == FirstSource);
    float SourcePixel{};
    TestTrue(TEXT("Source remains readable after mosaic closes"), GDALRasterIO(GDALGetRasterBand(FirstSource, 1), GF_Read,
        0, 0, 1, 1, &SourcePixel, 1, 1, GDT_Float32, 0, 0) == CE_None);
    TestEqual(TEXT("Original source data retained"), SourcePixel, 10.0f);


	FImagePipeline ImagesPipeline{};
    auto& Images = ImagesPipeline.Tiles;
	for (int32 Index = 0; Index < 2; ++Index)
	{
		FTile Image{.Raster = FRasterDataset{static_cast<GDALDataset*>(GDALCreate(GDALGetDriverByName("MEM"), "", 2, 2, 3, GDT_Byte, nullptr))}};
		if (!TestNotNull(TEXT("RGB fixture"), Image.Raster.GetDataset())) return false;
		const double MinX = Index * 4;
        GDALDatasetH Dataset = Image.Raster.GetDataset();
        const double Transform[6]{MinX, 1, 0, 2, 0, -1};
        if (!TestTrue(TEXT("Image fixture georeference"), GDALSetSpatialRef(Dataset, &CRS) == CE_None
            && GDALSetGeoTransform(Dataset, Transform) == CE_None
            && GDALSetMetadataItem(Dataset, "AREA_OR_POINT", "Area", nullptr) == CE_None)) return false;

		for (int32 Band = 1; Band <= 3; ++Band)
			if (!TestTrue(TEXT("RGB values"), GDALFillRaster(GDALGetRasterBand(
				Image.Raster.GetDataset(), Band), Index * Band * 50, 0) == CE_None)) return false;
		Images.Add(MoveTemp(Image));
	}
	FBuildMosaicParams ImagesPipelineMosaicSettings = FBuildMosaicParams{.NoDataPolicy = EMosaicNoDataPolicy::PreserveSource};
	auto ImageryResult = [&]() { ImagesPipeline.Parameters.Mosaic = ImagesPipelineMosaicSettings; return ImagesPipeline.BuildMosaic({}); }();
	if (!TestTrue(TEXT("Imagery mosaic succeeds"), ImageryResult.GetStatus() == EImagePipelineResultStatus::Success)) return false;
	auto& Imagery = ImagesPipeline.Mosaic;
	GDALDatasetH ImageDataset = Imagery.GetDataset();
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

	FImagePipeline WithNoDataPipeline{};
    auto& WithNoData = WithNoDataPipeline.Tiles;
	WithNoData.Add(MakeTile(0, 10));
	WithNoData.Add(MakeTile(6, 30));
	for (FTile& Tile : WithNoData)
		TestTrue(TEXT("Fixture source NoData"), GDALSetRasterNoDataValue(GDALGetRasterBand(
			Tile.Raster.GetDataset(), 1), -9999) == CE_None);
	FBuildMosaicParams WithNoDataPipelineMosaicSettings = FBuildMosaicParams{.NoDataPolicy = EMosaicNoDataPolicy::PreserveSource};
	auto Preserved = [&]() { WithNoDataPipeline.Parameters.Mosaic = WithNoDataPipelineMosaicSettings; return WithNoDataPipeline.BuildMosaic({}); }();
	if (!TestTrue(TEXT("Source NoData mosaic succeeds"), Preserved.GetStatus() == EImagePipelineResultStatus::Success)) return false;
	auto& PreservedMosaic = WithNoDataPipeline.Mosaic;
	GDALRasterBandH PreservedBand = GDALGetRasterBand(PreservedMosaic.GetDataset(), 1);
	int HasNoData{};
	TestEqual(TEXT("Source NoData value retained"), GDALGetRasterNoDataValue(PreservedBand, &HasNoData), -9999.0);
	TestTrue(TEXT("Source NoData is defined"), HasNoData != 0);
	float Gap{};
	TestTrue(TEXT("Read preserved NoData gap"), GDALRasterIO(PreservedBand, GF_Read, 4, 1, 1, 1, &Gap, 1, 1, GDT_Float32, 0, 0) == CE_None);
	TestEqual(TEXT("Gap uses source NoData"), Gap, -9999.0f);

	FImagePipeline MixedLayoutsPipeline{};
    auto& MixedLayouts = MixedLayoutsPipeline.Tiles;
	MixedLayouts.Add(MakeTile(0, 10));
	MixedLayouts.Add(MakeTile(2, 20));
	GDALSetMetadataItem(MixedLayouts[1].Raster.GetDataset(), "AREA_OR_POINT", "Area", nullptr);
	auto MixedResult = [&]() { MixedLayoutsPipeline.Parameters.Mosaic = FBuildMosaicParams{}; return MixedLayoutsPipeline.BuildMosaic({}); }();
	TestTrue(TEXT("Mixed pixel layouts rejected"), MixedResult.GetStatus() == EImagePipelineResultStatus::Failure);
	TestEqual(TEXT("Failed mosaic preserves caller ownership"), MixedLayouts.Num(), 2);
	TestNotNull(TEXT("Failed mosaic preserves source dataset"), MixedLayouts[0].Raster.GetDataset());

	FImagePipeline ByteTilesPipeline{};
    auto& ByteTiles = ByteTilesPipeline.Tiles;
	ByteTiles.Add(FTile{.Raster = FRasterDataset{static_cast<GDALDataset*>(GDALCreate(GDALGetDriverByName("MEM"), "", 2, 2, 1, GDT_Byte, nullptr))}});
    GDALDatasetH ByteDataset = ByteTiles[0].Raster.GetDataset();
    const double ByteTransform[6]{0, 1, 0, 2, 0, -1};
    if (!TestTrue(TEXT("Byte fixture georeference"), GDALSetSpatialRef(ByteDataset, &CRS) == CE_None
        && GDALSetGeoTransform(ByteDataset, ByteTransform) == CE_None)) return false;

	TestTrue(TEXT("NaN policy rejected for Byte imagery"), [&]() { ByteTilesPipeline.Parameters.Mosaic = FBuildMosaicParams{}; return ByteTilesPipeline.BuildMosaic({}); }().GetStatus() == EImagePipelineResultStatus::Failure);
	FImagePipeline EmptyTilesPipeline{};
    auto& EmptyTiles = EmptyTilesPipeline.Tiles;
	TestTrue(TEXT("Empty input rejected"), [&]() { EmptyTilesPipeline.Parameters.Mosaic = FBuildMosaicParams{}; return EmptyTilesPipeline.BuildMosaic({}); }().GetStatus() == EImagePipelineResultStatus::Failure);
	FImagePipeline UnopenedPipeline{};
    auto& Unopened = UnopenedPipeline.Tiles;
	Unopened.Emplace();
	TestTrue(TEXT("Unopened input rejected"), [&]() { UnopenedPipeline.Parameters.Mosaic = FBuildMosaicParams{}; return UnopenedPipeline.BuildMosaic({}); }().GetStatus() == EImagePipelineResultStatus::Failure);
	FTerrainCancellationSource Cancellation;
	Cancellation.Cancel();
	TestTrue(TEXT("Cancellation honored"), [&]() { EmptyTilesPipeline.Parameters.Mosaic = FBuildMosaicParams{}; return EmptyTilesPipeline.BuildMosaic({Cancellation.GetToken(), {}}); }().GetStatus() == EImagePipelineResultStatus::Cancelled);
	return true;
}
#endif
