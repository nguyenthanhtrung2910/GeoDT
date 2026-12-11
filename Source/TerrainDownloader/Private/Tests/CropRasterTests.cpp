#include "Blocks/CropRaster.h"
#include "Blocks/BuildMosaic.h"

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
		TArray<FRasterDataset> Tiles;
		auto& Tile = Tiles.Emplace_GetRef();
		Tile = FRasterDataset{static_cast<GDALDataset*>(GDALCreate(GDALGetDriverByName("MEM"), "", Size, Size, 1, GDT_Float32, nullptr))};
		OGRSpatialReference CRS;
		CRS.SetFromUserInput(TCHAR_TO_UTF8(*Bounds.CoordinateReferenceSystem));
		CRS.SetAxisMappingStrategy(OAMS_TRADITIONAL_GIS_ORDER);
		double Transform[6] = {Bounds.MinX, (Bounds.MaxX - Bounds.MinX) / Size, 0, Bounds.MaxY, 0, -(Bounds.MaxY - Bounds.MinY) / Size};
		GDALSetSpatialRef(const_cast<GDALDataset*>(Tile.GetDataset()), &CRS);
		GDALSetGeoTransform(const_cast<GDALDataset*>(Tile.GetDataset()), Transform);
		TArray<float> Pixels;
		Pixels.SetNumUninitialized(Size * Size);
		for (int32 Index = 0; Index < Pixels.Num(); ++Index) Pixels[Index] = float(Index / Size * 10 + Index % Size);
		TestTrue(TEXT("Write fixture"), GDALRasterIO(GDALGetRasterBand(const_cast<GDALDataset*>(Tile.GetDataset()), 1), GF_Write,
			0, 0, Size, Size, Pixels.GetData(), Size, Size, GDT_Float32, 0, 0) == CE_None);
		return FBuildMosaic().Execute(MoveTemp(Tiles), {});
	};
	// Same operation in projected meters and US survey feet, without rescaling coordinates.
	for (const FGeoBounds& Full : TArray<FGeoBounds>{
		{TEXT("EPSG:3857"), 0, 0, 4, 4}, {TEXT("EPSG:2227"), 6300000, 2100000, 6300004, 2100004}})
	{
		auto Source = MakeMosaic(Full);
		if (!TestTrue(TEXT("Fixture mosaic"), Source.GetStatus() == EImagePipelineResultStatus::Success)) return false;
		FCropParams Settings{.Bounds = {Full.CoordinateReferenceSystem, Full.MinX + 1, Full.MinY + 1, Full.MaxX - 1, Full.MaxY - 1}};
		auto Result = FCropRaster(Settings).Execute(Source.TakeOutput(), {});
		if (!TestTrue(TEXT("Crop succeeds"), Result.GetStatus() == EImagePipelineResultStatus::Success)) return false;
		auto Crop = Result.TakeOutput();
		const auto ActualBounds = Crop.GetBounds().TakeOutput();
		TestEqual(TEXT("Independent MEM driver"), FString(UTF8_TO_TCHAR(GDALGetDriverShortName(GDALGetDatasetDriver(const_cast<GDALDataset*>(Crop.GetDataset()))))), FString(TEXT("MEM")));
		OGRSpatialReference ExpectedCRS, BoundsCRS;
		ExpectedCRS.SetFromUserInput(TCHAR_TO_UTF8(*Full.CoordinateReferenceSystem));
		BoundsCRS.SetFromUserInput(TCHAR_TO_UTF8(*ActualBounds.CoordinateReferenceSystem));
		TestTrue(TEXT("Bounds CRS retained"), ExpectedCRS.IsSame(&BoundsCRS) != 0);
		TestEqual(TEXT("Width calculated from source grid"), GDALGetRasterXSize(const_cast<GDALDataset*>(Crop.GetDataset())), 2);
		TestEqual(TEXT("Height calculated from source grid"), GDALGetRasterYSize(const_cast<GDALDataset*>(Crop.GetDataset())), 2);
		double Transform[6];
		TestTrue(TEXT("Output transform"), GDALGetGeoTransform(const_cast<GDALDataset*>(Crop.GetDataset()), Transform) == CE_None);
		TestEqual(TEXT("Origin in original CRS units"), Transform[0], Settings.Bounds.MinX);
		TestEqual(TEXT("Pixel width in original CRS units"), Transform[1], 1.0);
		float Values[4];
		TestTrue(TEXT("Read after source destruction"), GDALRasterIO(GDALGetRasterBand(const_cast<GDALDataset*>(Crop.GetDataset()), 1), GF_Read, 0, 0, 2, 2, Values, 2, 2, GDT_Float32, 0, 0) == CE_None);
		TestEqual(TEXT("Cropped first pixel"), Values[0], 11.0f);
		TestEqual(TEXT("Cropped last pixel"), Values[3], 22.0f);
	}
	auto Source = MakeMosaic({TEXT("EPSG:3857"), 0, 0, 4, 4});
	if (Source.GetStatus() != EImagePipelineResultStatus::Success) return false;
	FCropParams Geographic{.Bounds = {TEXT("EPSG:4326"), 0.00001, 0.00001, 0.00002, 0.00002}};
	FMosaicDataset Mosaic = Source.TakeOutput();
	auto GeographicCrop = FCropRaster(Geographic).Execute(Mosaic, {});
	if (TestTrue(TEXT("Different input CRS is converted by GDAL"), GeographicCrop.GetStatus() == EImagePipelineResultStatus::Success))
	{
		auto Crop = GeographicCrop.TakeOutput();
		const auto ActualBounds = Crop.GetBounds().TakeOutput();
		GDALDatasetH Cropped = const_cast<GDALDataset*>(Crop.GetDataset());
		GDALDatasetH Original = const_cast<GDALDataset*>(Mosaic.GetDataset());
		double Before[6], After[6];
		if (TestTrue(TEXT("Source and output geotransforms available"), GDALGetGeoTransform(Original, Before) == CE_None
			&& GDALGetGeoTransform(Cropped, After) == CE_None))
		{
			for (const int32 Index : {1, 2, 4, 5})
				TestEqual(TEXT("Source pixel spacing and orientation retained"), After[Index], Before[Index]);
			TestEqual(TEXT("Bounds stay in dataset coordinates"), ActualBounds.MinX, After[0]);
			TestEqual(TEXT("Bounds top matches dataset transform"), ActualBounds.MaxY, After[3]);
		}
		OGRSpatialReference Expected(*OGRSpatialReference::FromHandle(GDALGetSpatialRef(Original)));
		TestTrue(TEXT("Dataset CRS remains source CRS"), Expected.IsSame(OGRSpatialReference::FromHandle(GDALGetSpatialRef(Cropped))) != 0);
		TestEqual(TEXT("Bounds use dataset CRS definition"), ActualBounds.CoordinateReferenceSystem, FString(UTF8_TO_TCHAR(GDALGetProjectionRef(Cropped))));
		TestTrue(TEXT("Result has pixels"), GDALGetRasterXSize(Cropped) > 0 && GDALGetRasterYSize(Cropped) > 0);
	}
	FCropParams Equivalent{.Bounds = {UTF8_TO_TCHAR(GDALGetProjectionRef(const_cast<GDALDataset*>(Mosaic.GetDataset()))), 1, 1, 3, 3}};
	TestTrue(TEXT("Equivalent WKT and EPSG CRS accepted"), FCropRaster(Equivalent).Execute(Mosaic, {}).GetStatus() == EImagePipelineResultStatus::Success);
	auto OutsideSource = MakeMosaic({TEXT("EPSG:3857"), 0, 0, 4, 4});
	if (OutsideSource.GetStatus() != EImagePipelineResultStatus::Success) return false;
	TestTrue(TEXT("Non-overlapping request fails"), FCropRaster({.Bounds = {TEXT("EPSG:3857"), 5, 5, 6, 6}})
		.Execute(OutsideSource.TakeOutput(), {}).GetStatus() == EImagePipelineResultStatus::Failure);
	TestTrue(TEXT("Missing mosaic rejected"), FCropRaster(Geographic).Execute({}, {}).GetStatus() == EImagePipelineResultStatus::Failure);
	FTerrainCancellationSource Cancellation;
	Cancellation.Cancel();
	TestTrue(TEXT("Cancellation honored"), FCropRaster(Geographic).Execute({}, {Cancellation.GetToken(), {}}).GetStatus() == EImagePipelineResultStatus::Cancelled);
	return true;
}
#endif


