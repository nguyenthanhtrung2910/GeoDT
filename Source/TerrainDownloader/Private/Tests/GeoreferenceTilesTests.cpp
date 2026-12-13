#include "Pipeline/ImagePipeline.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
THIRD_PARTY_INCLUDES_START
#include "gdal.h"
THIRD_PARTY_INCLUDES_END

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGeoreferenceTilesTest, "GeoSim.Terrain.GeoreferenceTiles",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FGeoreferenceTilesTest::RunTest(const FString&)
{
	FImagePipeline TilesPipeline{};
    auto& Tiles = TilesPipeline.Tiles;
	auto& Tile = Tiles.Emplace_GetRef();
	Tile.Id = {.Level = 14, .Column = 10000, .Row = 4000};
	Tile.Raster = FRasterDataset{static_cast<GDALDataset*>(GDALCreate(GDALGetDriverByName("MEM"), "", 256, 256, 1, GDT_Float32, nullptr))};
	if (!TestNotNull(TEXT("Fixture dataset"), Tile.Raster.GetDataset())) return false;
	GDALDataset* Original = Tile.Raster.GetDataset();
	FGeoreferenceParams TilesPipelineGeoreferenceSettings = FGeoreferenceParams{.PixelLayout = ETilePixelLayout::ImagePixels};
	TestTrue(TEXT("Georeference in place"), [&]() { TilesPipeline.Parameters.Georeference = TilesPipelineGeoreferenceSettings; return TilesPipeline.GeoreferenceTiles({}); }().GetStatus() == EImagePipelineResultStatus::Success);
	TestTrue(TEXT("Same dataset retained"), Tile.Raster.GetDataset() == Original);
	TestEqual(TEXT("ID retained"), Tile.Id.Column, 10000);
	double Transform[6]{};
	GDALGetGeoTransform(Original, Transform);
	TestEqual(TEXT("Exact zoom-derived resolution"), Transform[1], 40075016.685578488 / 16384 / 256);
	TestEqual(TEXT("Normal pixels have no padding"), Tile.Raster.GetBounds().TakeOutput().MinX, Transform[0]);
	Tile.Id.Level = -1;
	TestTrue(TEXT("Invalid tile ID rejected"), [&]() { TilesPipeline.Parameters.Georeference = TilesPipelineGeoreferenceSettings; return TilesPipeline.GeoreferenceTiles({}); }().GetStatus() == EImagePipelineResultStatus::Failure);
	TestTrue(TEXT("Failure retains dataset ownership"), Tile.Raster.GetDataset() == Original);
	Tile.Id.Level = 14;
	FTerrainCancellationSource Cancellation{};
	Cancellation.Cancel();
	TestTrue(TEXT("Cancellation reported"), [&]() { TilesPipeline.Parameters.Georeference = TilesPipelineGeoreferenceSettings; return TilesPipeline.GeoreferenceTiles({.Cancellation = Cancellation.GetToken()}); }().GetStatus() == EImagePipelineResultStatus::Cancelled);
	FImagePipeline MissingPipeline{};
    auto& Missing = MissingPipeline.Tiles;
	Missing.Emplace();
	TestTrue(TEXT("Georeferencing requires opened data"), [&]() { MissingPipeline.Parameters.Georeference = FGeoreferenceParams{}; return MissingPipeline.GeoreferenceTiles({}); }().GetStatus() == EImagePipelineResultStatus::Failure);
	return true;
}
#endif
