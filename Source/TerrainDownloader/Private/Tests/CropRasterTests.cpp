#include "Stages/CropRaster.h"
#include "Stages/BuildMosaic.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
THIRD_PARTY_INCLUDES_START
#include "gdal.h"
#include "ogr_spatialref.h"
THIRD_PARTY_INCLUDES_END

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCropRasterTest, "GeoSim.Terrain.CropRaster",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCropRasterTest::RunTest(const FString&)
{
	auto MakeMosaic = [this](const FGeoBounds& Bounds, int32 Size = 4)
	{
		TArray<FTile> Tiles;
		auto& Tile = Tiles.Emplace_GetRef();
		Tile.Bounds = Bounds;
		Tile.Dataset = static_cast<GDALDataset*>(GDALCreate(GDALGetDriverByName("MEM"), "", Size, Size, 1, GDT_Float32, nullptr));
		OGRSpatialReference CRS;
		CRS.SetFromUserInput(TCHAR_TO_UTF8(*Bounds.CoordinateReferenceSystem));
		CRS.SetAxisMappingStrategy(OAMS_TRADITIONAL_GIS_ORDER);
		double Transform[6] = {Bounds.MinX, (Bounds.MaxX - Bounds.MinX) / Size, 0, Bounds.MaxY, 0, -(Bounds.MaxY - Bounds.MinY) / Size};
		GDALSetSpatialRef(Tile.Dataset, &CRS);
		GDALSetGeoTransform(Tile.Dataset, Transform);
		TArray<float> Pixels;
		Pixels.SetNumUninitialized(Size * Size);
		for (int32 Index = 0; Index < Pixels.Num(); ++Index) Pixels[Index] = float(Index / Size * 10 + Index % Size);
		TestTrue(TEXT("Write fixture"), GDALRasterIO(GDALGetRasterBand(Tile.Dataset, 1), GF_Write,
			0, 0, Size, Size, Pixels.GetData(), Size, Size, GDT_Float32, 0, 0) == CE_None);
		return FBuildMosaic().Execute(MoveTemp(Tiles), {});
	};
	// Same operation in projected meters and US survey feet, without rescaling coordinates.
	for (const FGeoBounds& Full : TArray<FGeoBounds>{
		{TEXT("EPSG:3857"), 0, 0, 4, 4}, {TEXT("EPSG:2227"), 6300000, 2100000, 6300004, 2100004}})
	{
		auto Source = MakeMosaic(Full);
		if (!TestTrue(TEXT("Fixture mosaic"), Source.GetStatus() == ETerrainResultStatus::Success)) return false;
		FCropSettings Settings{.Bounds = {Full.CoordinateReferenceSystem, Full.MinX + 1, Full.MinY + 1, Full.MaxX - 1, Full.MaxY - 1}};
		auto Result = FCropRaster(Settings).Execute(Source.TakeOutput(), {});
		if (!TestTrue(TEXT("Crop succeeds"), Result.GetStatus() == ETerrainResultStatus::Success)) return false;
		auto Crop = Result.TakeOutput();
		TestEqual(TEXT("Independent MEM driver"), FString(UTF8_TO_TCHAR(GDALGetDriverShortName(GDALGetDatasetDriver(Crop.Dataset)))), FString(TEXT("MEM")));
		OGRSpatialReference ExpectedCRS, BoundsCRS;
		ExpectedCRS.SetFromUserInput(TCHAR_TO_UTF8(*Full.CoordinateReferenceSystem));
		BoundsCRS.SetFromUserInput(TCHAR_TO_UTF8(*Crop.Bounds.CoordinateReferenceSystem));
		TestTrue(TEXT("Bounds CRS retained"), ExpectedCRS.IsSame(&BoundsCRS) != 0);
		TestEqual(TEXT("Source CRS identifier preserved"), Crop.Bounds.CoordinateReferenceSystem, Full.CoordinateReferenceSystem);
		TestEqual(TEXT("Width calculated from source grid"), Crop.Width, 2);
		TestEqual(TEXT("Height calculated from source grid"), Crop.Height, 2);
		double Transform[6];
		TestTrue(TEXT("Output transform"), GDALGetGeoTransform(Crop.Dataset, Transform) == CE_None);
		TestEqual(TEXT("Origin in original CRS units"), Transform[0], Settings.Bounds.MinX);
		TestEqual(TEXT("Pixel width in original CRS units"), Transform[1], 1.0);
		float Values[4];
		TestTrue(TEXT("Read after source destruction"), GDALRasterIO(GDALGetRasterBand(Crop.Dataset, 1), GF_Read, 0, 0, 2, 2, Values, 2, 2, GDT_Float32, 0, 0) == CE_None);
		TestEqual(TEXT("Cropped first pixel"), Values[0], 11.0f);
		TestEqual(TEXT("Cropped last pixel"), Values[3], 22.0f);
	}
	auto Source = MakeMosaic({TEXT("EPSG:3857"), 0, 0, 4, 4});
	if (Source.GetStatus() != ETerrainResultStatus::Success) return false;
	FCropSettings Geographic{.Bounds = {TEXT("EPSG:4326"), 0.00001, 0.00001, 0.00002, 0.00002}};
	auto GeographicCrop = FCropRaster(Geographic).Execute(Source.TakeOutput(), {});
	if (TestTrue(TEXT("Geographic request crops without reprojection"), GeographicCrop.GetStatus() == ETerrainResultStatus::Success))
	{
		auto Crop = GeographicCrop.TakeOutput();
		double Transform[6];
		TestTrue(TEXT("Geographic output transform"), GDALGetGeoTransform(Crop.Dataset, Transform) == CE_None);
		TestEqual(TEXT("Original horizontal spacing"), Transform[1], 1.0);
		TestEqual(TEXT("Geographic input does not replace source bounds CRS"), Crop.Bounds.CoordinateReferenceSystem, FString(TEXT("EPSG:3857")));
		TestEqual(TEXT("Requested bounds keep their input CRS"), Geographic.Bounds.CoordinateReferenceSystem, FString(TEXT("EPSG:4326")));
		TestEqual(TEXT("Crop bounds X in source units"), Crop.Bounds.MinX, Transform[0]);
		TestEqual(TEXT("Crop bounds Y in source units"), Crop.Bounds.MaxY, Transform[3]);
		TestEqual(TEXT("Original vertical spacing"), Transform[5], -1.0);
		TestEqual(TEXT("Aligned origin X"), Transform[0], 1.0);
		TestEqual(TEXT("Aligned origin Y"), Transform[3], 3.0);
		OGRSpatialReference ExpectedCRS;
		ExpectedCRS.SetFromUserInput("EPSG:3857");
		TestTrue(TEXT("Output remains Web Mercator"), ExpectedCRS.IsSame(OGRSpatialReference::FromHandle(GDALGetSpatialRef(Crop.Dataset))) != 0);
		float Values[4];
		TestTrue(TEXT("Read geographic crop"), GDALRasterIO(GDALGetRasterBand(Crop.Dataset, 1), GF_Read, 0, 0, 2, 2, Values, 2, 2, GDT_Float32, 0, 0) == CE_None);
		TestEqual(TEXT("Rectangle retains upper-left sample"), Values[0], 11.0f);
		TestEqual(TEXT("Rectangle retains upper-right sample"), Values[1], 12.0f);
		TestEqual(TEXT("Rectangle retains lower-right sample"), Values[3], 22.0f);
		TestEqual(TEXT("Retained height is unchanged"), Values[2], 21.0f);
	}
	auto OutsideSource = MakeMosaic({TEXT("EPSG:3857"), 0, 0, 4, 4});
	if (OutsideSource.GetStatus() != ETerrainResultStatus::Success) return false;
	TestTrue(TEXT("Non-overlapping request fails"), FCropRaster({.Bounds = {TEXT("EPSG:3857"), 5, 5, 6, 6}})
		.Execute(OutsideSource.TakeOutput(), {}).GetStatus() == ETerrainResultStatus::Failure);
	TestTrue(TEXT("Missing mosaic rejected"), FCropRaster(Geographic).Execute({}, {}).GetStatus() == ETerrainResultStatus::Failure);
	FTerrainCancellationSource Cancellation;
	Cancellation.Cancel();
	TestTrue(TEXT("Cancellation honored"), FCropRaster(Geographic).Execute({}, {Cancellation.GetToken(), {}}).GetStatus() == ETerrainResultStatus::Cancelled);
	return true;
}
#endif

