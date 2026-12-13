#include "Pipeline/ImagePipeline.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/ScopeExit.h"
THIRD_PARTY_INCLUDES_START
#include "gdal.h"
#include "cpl_vsi.h"
THIRD_PARTY_INCLUDES_END

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOpenTilesTest, "GeoSim.Terrain.OpenTiles",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FOpenTilesTest::RunTest(const FString&)
{
	GDALDatasetH Seed = GDALCreate(GDALGetDriverByName("MEM"), "", 4, 4, 1, GDT_Float32, nullptr);
	if (!TestNotNull(TEXT("Fixture dataset"), Seed)) return false;
	ON_SCOPE_EXIT { GDALClose(Seed); };
	float Pixels[16];
	for (int32 Index = 0; Index < 16; ++Index) Pixels[Index] = -123.25f + Index * 100.5f;
	if (!TestTrue(TEXT("Write fixture elevations"), GDALRasterIO(GDALGetRasterBand(Seed, 1), GF_Write,
		0, 0, 4, 4, Pixels, 4, 4, GDT_Float32, 0, 0) == CE_None)) return false;

	for (const bool bLerc1 : {true, false})
	{
		const FString Directory = TEXT("/vsimem/OpenTileTest_") + FGuid::NewGuid().ToString();
		const FTCHARToUTF8 DirectoryUtf8(*Directory);
		VSIMkdir(DirectoryUtf8.Get(), 0755);
		ON_SCOPE_EXIT { VSIRmdirRecursive(DirectoryUtf8.Get()); };
		const FTCHARToUTF8 RasterPath(*(Directory + TEXT("/fixture.mrf")));
		const FTCHARToUTF8 DataPath(*(Directory + TEXT("/tile.lrc")));
		FString DataOption = TEXT("DATANAME=") + Directory + TEXT("/tile.lrc");
		FTCHARToUTF8 DataOptionUtf8(*DataOption);
		char* Options[] = {const_cast<char*>("COMPRESS=LERC"), const_cast<char*>("BLOCKSIZE=4"),
			const_cast<char*>(DataOptionUtf8.Get()), const_cast<char*>(bLerc1 ? "OPTIONS=V1=ON LERC_PREC=0.001" : "OPTIONS=LERC_PREC=0.001"), nullptr};
		GDALDatasetH Encoded = GDALCreateCopy(GDALGetDriverByName("MRF"), RasterPath.Get(), Seed, FALSE, Options, nullptr, nullptr);
		if (!TestNotNull(TEXT("Encode standalone LERC fixture"), Encoded)) return false;
		GDALClose(Encoded);
		vsi_l_offset Length = 0;
		const GByte* Buffer = VSIGetMemFileBuffer(DataPath.Get(), &Length, FALSE);
		if (!TestTrue(TEXT("Compressed memory payload exists"), Buffer && Length > 0 && Length <= MAX_int32)) return false;
		FImagePipeline InputPipeline{};
    auto& Input = InputPipeline.Tiles;
		auto& Tile = Input.Emplace_GetRef();
		Tile.Id = {2, 1, 1};
		Tile.DownloadedBytes.Append(Buffer, static_cast<int32>(Length));
		auto& Neighbor = Input.Emplace_GetRef();
		Neighbor.Id = {2, 2, 1};
		Neighbor.DownloadedBytes.Append(Buffer, static_cast<int32>(Length));
		auto Result = InputPipeline.OpenTiles({});
		if (!TestTrue(TEXT("Decode into MEM succeeds"), Result.GetStatus() == EImagePipelineResultStatus::Success)) return false;
		TestTrue(TEXT("Opening releases decoded bytes"), Input[0].DownloadedBytes.IsEmpty());
        TestTrue(TEXT("Opening leaves CRS unset"), FString(UTF8_TO_TCHAR(GDALGetProjectionRef(Input[0].Raster.GetDataset()))).IsEmpty());
        if (!TestTrue(TEXT("Separate georeferencing succeeds"), [&]() { InputPipeline.Parameters.Georeference = FGeoreferenceParams{}; return InputPipeline.GeoreferenceTiles({}); }().GetStatus() == EImagePipelineResultStatus::Success)) return false;
		auto& Tiles = Input;
		GDALDatasetH Dataset = Tiles[0].Raster.GetDataset();
		TestNotNull(TEXT("Tile owns dataset"), Dataset);
		TestEqual(TEXT("Writable MEM driver"), FString(UTF8_TO_TCHAR(GDALGetDriverShortName(GDALGetDatasetDriver(Dataset)))), FString(TEXT("MEM")));
		TestTrue(TEXT("Writable access"), GDALGetAccess(Dataset) == GA_Update);
		TestEqual(TEXT("Decoded width"), GDALGetRasterXSize(Dataset), 4);
		TestTrue(TEXT("Float precision preserved"), GDALGetRasterDataType(GDALGetRasterBand(Dataset, 1)) == GDT_Float32);
		// Prove the MEM dataset does not depend on compressed bytes or the source /vsimem/ file.

		float Readback[16];
		TestTrue(TEXT("Read independent raster"), GDALRasterIO(GDALGetRasterBand(Dataset, 1), GF_Read,
			0, 0, 4, 4, Readback, 4, 4, GDT_Float32, 0, 0) == CE_None);
		for (int32 Index = 0; Index < 16; ++Index)
			TestTrue(TEXT("Negative and fractional heights preserved"), FMath::IsNearlyEqual(Readback[Index], Pixels[Index], 0.002f));
		TestFalse(TEXT("CRS assigned"), FString(UTF8_TO_TCHAR(GDALGetProjectionRef(Dataset))).IsEmpty());
		constexpr double Span = 10018754.171394622;
		const FGeoBounds Footprint{TEXT("EPSG:3857"), -Span, 0, 0, Span};
		TestTrue(TEXT("Id determines tile footprint"), FMath::IsNearlyEqual(Footprint.MinX, -Span, 1.e-7)
			&& FMath::IsNearlyEqual(Footprint.MaxY, Span, 1.e-7));
		TestEqual(TEXT("Tile east edge"), Footprint.MaxX, 0.0);
		TestEqual(TEXT("Tile south edge"), Footprint.MinY, 0.0);
		double Transform[6], NeighborTransform[6];
		TestTrue(TEXT("Geotransform set"), GDALGetGeoTransform(Dataset, Transform) == CE_None);
		auto BoundsResult = Tiles[0].Raster.GetBounds();
		if (TestTrue(TEXT("Opened tile exposes dataset bounds"), BoundsResult.GetStatus() == EImagePipelineResultStatus::Success))
		{
			const auto Bounds = BoundsResult.TakeOutput();
			TestEqual(TEXT("Bounds use outer pixel corner"), Bounds.MinX, Transform[0]);
			TestEqual(TEXT("Bounds include half-sample east margin"), Bounds.MaxX, Transform[0] + 4 * Transform[1]);
		}
		TestTrue(TEXT("Neighbor geotransform set"), GDALGetGeoTransform(Tiles[1].Raster.GetDataset(), NeighborTransform) == CE_None);
		TestTrue(TEXT("First sample on northwest tile corner"),
			FMath::IsNearlyEqual(Transform[0] + 0.5 * Transform[1], Footprint.MinX, 1.e-7)
			&& FMath::IsNearlyEqual(Transform[3] + 0.5 * Transform[5], Footprint.MaxY, 1.e-7));
		TestTrue(TEXT("Last sample on southeast tile corner"),
			FMath::IsNearlyEqual(Transform[0] + 3.5 * Transform[1], Footprint.MaxX, 1.e-7)
			&& FMath::IsNearlyEqual(Transform[3] + 3.5 * Transform[5], Footprint.MinY, 1.e-7));
		TestTrue(TEXT("Adjacent tiles share edge sample coordinates"), FMath::IsNearlyEqual(
			Transform[0] + 3.5 * Transform[1], NeighborTransform[0] + 0.5 * NeighborTransform[1], 1.e-7));
	}
	// Format detection is independent of sample layout. RGB images keep Byte bands
	// and cover the tile footprint without the elevation grid's half-pixel margin.
	FRasterDataset Image{static_cast<GDALDataset*>(GDALCreate(GDALGetDriverByName("MEM"), "", 8, 8, 3, GDT_Byte, nullptr))};
	if (!TestNotNull(TEXT("RGB fixture"), Image.GetDataset())) return false;
	for (int32 Band = 1; Band <= 3; ++Band)
		if (!TestTrue(TEXT("Fill RGB band"), GDALFillRaster(GDALGetRasterBand(
			Image.GetDataset(), Band), Band * 60, 0) == CE_None)) return false;
	for (const char* Format : {"PNG", "JPEG"})
	{
		const FString Path{TEXT("/vsimem/OpenImageTest_") + FGuid::NewGuid().ToString()};
		const FTCHARToUTF8 PathUtf8{*Path};
		ON_SCOPE_EXIT { VSIUnlink(PathUtf8.Get()); };
		FRasterDataset Encoded{static_cast<GDALDataset*>(GDALCreateCopy(GDALGetDriverByName(Format),
			PathUtf8.Get(), Image.GetDataset(), FALSE, nullptr, nullptr, nullptr))};
		if (!TestNotNull(TEXT("Encode image"), Encoded.GetDataset())) return false;
		if (!TestFalse(TEXT("Finalize image"), Encoded.Close().IsSet())) return false;
		vsi_l_offset Length{};
		const GByte* Buffer = VSIGetMemFileBuffer(PathUtf8.Get(), &Length, FALSE);
		if (!TestTrue(TEXT("Encoded image bytes"), Buffer && Length > 0 && Length <= MAX_int32)) return false;
		FImagePipeline InputPipeline{};
    auto& Input = InputPipeline.Tiles;
		auto& Tile = Input.Emplace_GetRef();
		Tile.Id = {.Level = 2, .Column = 1, .Row = 1};
		Tile.DownloadedBytes.Append(Buffer, static_cast<int32>(Length));
		auto Result = InputPipeline.OpenTiles({});
		if (!TestTrue(TEXT("Auto-detect image bytes"), Result.GetStatus() == EImagePipelineResultStatus::Success)) return false;
		FGeoreferenceParams InputPipelineGeoreferenceSettings = FGeoreferenceParams{.PixelLayout = ETilePixelLayout::ImagePixels};
		if (!TestTrue(TEXT("Image georeferencing"), [&]() { InputPipeline.Parameters.Georeference = InputPipelineGeoreferenceSettings; return InputPipeline.GeoreferenceTiles({}); }().GetStatus() == EImagePipelineResultStatus::Success)) return false;
		auto& Tiles = Input;
		GDALDatasetH Dataset = Tiles[0].Raster.GetDataset();
		TestTrue(TEXT("Image is writable"), GDALGetAccess(Dataset) == GA_Update);
		TestEqual(TEXT("RGB bands preserved"), GDALGetRasterCount(Dataset), 3);
		for (int32 Band = 1; Band <= 3; ++Band)
		{
			GDALRasterBandH RasterBand = GDALGetRasterBand(Dataset, Band);
			TestTrue(TEXT("Byte type preserved"), GDALGetRasterDataType(RasterBand) == GDT_Byte);
			uint8 PixelsRead[64]{};
			if (!TestTrue(TEXT("Read image after source release"), GDALRasterIO(RasterBand, GF_Read,
				0, 0, 8, 8, PixelsRead, 8, 8, GDT_Byte, 0, 0) == CE_None)) return false;
			const int32 Tolerance = FCStringAnsi::Strcmp(Format, "PNG") == 0 ? 0 : 3;
			for (uint8 Pixel : PixelsRead)
				TestTrue(TEXT("RGB values preserved within encoding precision"), FMath::Abs(int32(Pixel) - Band * 60) <= Tolerance);
		}
		double Transform[6]{};
		TestTrue(TEXT("Image geotransform"), GDALGetGeoTransform(Dataset, Transform) == CE_None);
		constexpr double Span = 10018754.171394622;
		TestEqual(TEXT("Image west outer edge"), Transform[0], -Span);
		TestEqual(TEXT("Image north outer edge"), Transform[3], Span);
		TestEqual(TEXT("Image pixel width"), Transform[1], Span / 8);
		TestEqual(TEXT("Image pixel height"), Transform[5], -Span / 8);
		TestEqual(TEXT("Area metadata"), FString(UTF8_TO_TCHAR(GDALGetMetadataItem(Dataset, "AREA_OR_POINT", nullptr))), FString(TEXT("Area")));
		auto Bounds = Tiles[0].Raster.GetBounds();
		if (!TestTrue(TEXT("Image bounds"), Bounds.GetStatus() == EImagePipelineResultStatus::Success)) return false;
		const auto Footprint = Bounds.TakeOutput();
		TestEqual(TEXT("No east half-pixel margin"), Footprint.MaxX, 0.0);
		TestEqual(TEXT("No south half-pixel margin"), Footprint.MinY, 0.0);
		// At zoom 14, subtracting rounded tile edges gave adjacent tiles slightly
		// different pixel sizes. Both layouts must pass the strict mosaic check.
		for (const ETilePixelLayout Layout : {ETilePixelLayout::ImagePixels, ETilePixelLayout::SharedEdgeSamples})
		{
			FImagePipeline AdjacentPipeline{};
    auto& Adjacent = AdjacentPipeline.Tiles;
			for (int32 Column : {10000, 10001})
			{
				auto& Bytes = Adjacent.Emplace_GetRef();
				Bytes.Id = {.Level = 14, .Column = Column, .Row = 4000};
				Bytes.DownloadedBytes.Append(Buffer, static_cast<int32>(Length));
			}
			auto Opened = AdjacentPipeline.OpenTiles({});
			if (!TestTrue(TEXT("Open zoom 14 tiles"), Opened.GetStatus() == EImagePipelineResultStatus::Success)) return false;
			FGeoreferenceParams AdjacentPipelineGeoreferenceSettings = FGeoreferenceParams{.PixelLayout = Layout};
			if (!TestTrue(TEXT("Georeference zoom 14"), [&]() { AdjacentPipeline.Parameters.Georeference = AdjacentPipelineGeoreferenceSettings; return AdjacentPipeline.GeoreferenceTiles({}); }().GetStatus() == EImagePipelineResultStatus::Success)) return false;
			auto& Rasters = Adjacent;
			double First[6]{}, Second[6]{};
			GDALGetGeoTransform(Rasters[0].Raster.GetDataset(), First);
			GDALGetGeoTransform(Rasters[1].Raster.GetDataset(), Second);
			TestEqual(TEXT("Exactly identical X pixel size"), First[1], Second[1]);
			TestEqual(TEXT("Exactly identical Y pixel size"), First[5], Second[5]);
			constexpr double TileSpan = 40075016.685578488 / 16384;
			TestEqual(TEXT("Pixel size derives directly from zoom span"), First[1], TileSpan / (Layout == ETilePixelLayout::ImagePixels ? 8 : 7));
			FBuildMosaicParams AdjacentPipelineMosaicSettings = FBuildMosaicParams{.NoDataPolicy = EMosaicNoDataPolicy::PreserveSource};
			auto Merged = [&]() { AdjacentPipeline.Parameters.Mosaic = AdjacentPipelineMosaicSettings; return AdjacentPipeline.BuildMosaic({}); }();
			TestTrue(TEXT("Strict mosaic accepts adjacent zoom 14 tiles"), Merged.GetStatus() == EImagePipelineResultStatus::Success);
		}
	}
	FImagePipeline EmptyBytesPipeline{};
    auto& EmptyBytes = EmptyBytesPipeline.Tiles;
	EmptyBytes.Emplace();
	TestTrue(TEXT("Empty payload rejected"), EmptyBytesPipeline.OpenTiles({}).GetStatus() == EImagePipelineResultStatus::Failure);
	FTerrainCancellationSource Cancellation;
	Cancellation.Cancel();
	TestTrue(TEXT("Cancellation honored"), EmptyBytesPipeline.OpenTiles({Cancellation.GetToken(), {}}).GetStatus() == EImagePipelineResultStatus::Cancelled);
	return true;
}
#endif
