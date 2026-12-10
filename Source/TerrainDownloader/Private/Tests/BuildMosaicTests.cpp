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
		Tile.Bounds = {TEXT("EPSG:3857"), MinX, 0, MinX + 2, 2};
		Tile.SetDataset(static_cast<GDALDataset*>(GDALCreate(GDALGetDriverByName("MEM"), "", 3, 3, 1, GDT_Float32, nullptr)));
		if (!const_cast<GDALDataset*>(Tile.GetDataset())) { AddError(TEXT("Cannot create fixture raster")); return Tile; }
		double Transform[6] = {MinX - 0.5, 1, 0, 2.5, 0, -1};
		TestTrue(TEXT("Fixture geotransform"), GDALSetGeoTransform(const_cast<GDALDataset*>(Tile.GetDataset()), Transform) == CE_None);
		TestTrue(TEXT("Fixture CRS"), GDALSetSpatialRef(const_cast<GDALDataset*>(Tile.GetDataset()), &CRS) == CE_None);
		TestTrue(TEXT("Fixture samples"), GDALFillRaster(GDALGetRasterBand(const_cast<GDALDataset*>(Tile.GetDataset()), 1), Value, 0) == CE_None);
		return Tile;
	};
	TArray<FRasterDataset> Tiles;
	Tiles.Add(MakeTile(0, 10));
	Tiles.Add(MakeTile(2, 20));
	Tiles.Add(MakeTile(6, 30)); // One missing sample column at X=5.
	auto* FirstSource = const_cast<GDALDataset*>(Tiles[0].GetDataset());
	auto Result = FBuildMosaic().Execute(MoveTemp(Tiles), {});
	if (!TestTrue(TEXT("Mosaic succeeds"), Result.GetStatus() == EImagePipelineResultStatus::Success)) return false;
	auto Mosaic = Result.TakeOutput();
	TestEqual(TEXT("Sources retained"), Mosaic.SourceTiles.Num(), 3);
	TestTrue(TEXT("Same dataset retained without copying pixels"), const_cast<GDALDataset*>(Mosaic.SourceTiles[0].GetDataset()) == FirstSource);
	TestEqual(TEXT("Virtual mosaic driver"), FString(UTF8_TO_TCHAR(GDALGetDriverShortName(GDALGetDatasetDriver(const_cast<GDALDataset*>(Mosaic.GetDataset()))))), FString(TEXT("VRT")));
	TestEqual(TEXT("Shared edge sample counted once"), GDALGetRasterXSize(const_cast<GDALDataset*>(Mosaic.GetDataset())), 9);
	TestEqual(TEXT("Sample rows preserved"), GDALGetRasterYSize(const_cast<GDALDataset*>(Mosaic.GetDataset())), 3);
	TestEqual(TEXT("Union footprint"), Mosaic.Bounds.MaxX, 8.0);
	float Samples[9];
	if (!TestTrue(TEXT("Read virtual mosaic"), GDALRasterIO(GDALGetRasterBand(const_cast<GDALDataset*>(Mosaic.GetDataset()), 1), GF_Read,
		0, 1, 9, 1, Samples, 9, 1, GDT_Float32, 0, 0) == CE_None)) return false;
	TestEqual(TEXT("First tile samples"), Samples[1], 10.0f);
	TestEqual(TEXT("Shared edge uses last input"), Samples[2], 20.0f);
	TestEqual(TEXT("Second tile samples"), Samples[4], 20.0f);
	TestTrue(TEXT("Uncovered area is nodata"), FMath::IsNaN(Samples[5]));
	TestEqual(TEXT("Third tile samples"), Samples[8], 30.0f);
	TestTrue(TEXT("Empty input rejected"), FBuildMosaic().Execute({}, {}).GetStatus() == EImagePipelineResultStatus::Failure);
	TArray<FRasterDataset> Unopened;
	Unopened.Emplace();
	TestTrue(TEXT("Unopened input rejected"), FBuildMosaic().Execute(MoveTemp(Unopened), {}).GetStatus() == EImagePipelineResultStatus::Failure);
	FTerrainCancellationSource Cancellation;
	Cancellation.Cancel();
	TestTrue(TEXT("Cancellation honored"), FBuildMosaic().Execute({}, {Cancellation.GetToken(), {}}).GetStatus() == EImagePipelineResultStatus::Cancelled);
	return true;
}
#endif
