#include "Stages/BuildMosaic.h"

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
		FTile Tile;
		Tile.Bounds = {TEXT("EPSG:3857"), MinX, 0, MinX + 2, 2};
		Tile.Dataset = static_cast<GDALDataset*>(GDALCreate(GDALGetDriverByName("MEM"), "", 3, 3, 1, GDT_Float32, nullptr));
		if (!Tile.Dataset) { AddError(TEXT("Cannot create fixture raster")); return Tile; }
		double Transform[6] = {MinX - 0.5, 1, 0, 2.5, 0, -1};
		TestTrue(TEXT("Fixture geotransform"), GDALSetGeoTransform(Tile.Dataset, Transform) == CE_None);
		TestTrue(TEXT("Fixture CRS"), GDALSetSpatialRef(Tile.Dataset, &CRS) == CE_None);
		TestTrue(TEXT("Fixture samples"), GDALFillRaster(GDALGetRasterBand(Tile.Dataset, 1), Value, 0) == CE_None);
		return Tile;
	};
	TArray<FTile> Tiles;
	Tiles.Add(MakeTile(0, 10));
	Tiles.Add(MakeTile(2, 20));
	Tiles.Add(MakeTile(6, 30)); // One missing sample column at X=5.
	auto* FirstSource = Tiles[0].Dataset;
	auto Result = FBuildMosaic().Execute(MoveTemp(Tiles), {});
	if (!TestTrue(TEXT("Mosaic succeeds"), Result.GetStatus() == ETerrainResultStatus::Success)) return false;
	auto Mosaic = Result.TakeOutput();
	TestEqual(TEXT("Sources retained"), Mosaic.SourceTiles.Num(), 3);
	TestTrue(TEXT("Same dataset retained without copying pixels"), Mosaic.SourceTiles[0].Dataset == FirstSource);
	TestEqual(TEXT("Virtual mosaic driver"), FString(UTF8_TO_TCHAR(GDALGetDriverShortName(GDALGetDatasetDriver(Mosaic.Dataset)))), FString(TEXT("VRT")));
	TestEqual(TEXT("Shared edge sample counted once"), GDALGetRasterXSize(Mosaic.Dataset), 9);
	TestEqual(TEXT("Sample rows preserved"), GDALGetRasterYSize(Mosaic.Dataset), 3);
	TestEqual(TEXT("Union footprint"), Mosaic.Bounds.MaxX, 8.0);
	float Samples[9];
	if (!TestTrue(TEXT("Read virtual mosaic"), GDALRasterIO(GDALGetRasterBand(Mosaic.Dataset, 1), GF_Read,
		0, 1, 9, 1, Samples, 9, 1, GDT_Float32, 0, 0) == CE_None)) return false;
	TestEqual(TEXT("First tile samples"), Samples[1], 10.0f);
	TestEqual(TEXT("Shared edge uses last input"), Samples[2], 20.0f);
	TestEqual(TEXT("Second tile samples"), Samples[4], 20.0f);
	TestTrue(TEXT("Uncovered area is nodata"), FMath::IsNaN(Samples[5]));
	TestEqual(TEXT("Third tile samples"), Samples[8], 30.0f);
	TestTrue(TEXT("Empty input rejected"), FBuildMosaic().Execute({}, {}).GetStatus() == ETerrainResultStatus::Failure);
	TArray<FTile> Unopened;
	Unopened.Emplace();
	TestTrue(TEXT("Unopened input rejected"), FBuildMosaic().Execute(MoveTemp(Unopened), {}).GetStatus() == ETerrainResultStatus::Failure);
	FTerrainCancellationSource Cancellation;
	Cancellation.Cancel();
	TestTrue(TEXT("Cancellation honored"), FBuildMosaic().Execute({}, {Cancellation.GetToken(), {}}).GetStatus() == ETerrainResultStatus::Cancelled);
	return true;
}
#endif
