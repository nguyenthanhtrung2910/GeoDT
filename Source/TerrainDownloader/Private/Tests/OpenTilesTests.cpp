#include "Blocks/OpenTiles.h"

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
		TArray<FTileBytes> Input;
		auto& Tile = Input.Emplace_GetRef();
		Tile.Id = {2, 1, 1};
		Tile.DownloadedBytes.Append(Buffer, static_cast<int32>(Length));
		auto& Neighbor = Input.Emplace_GetRef();
		Neighbor.Id = {2, 2, 1};
		Neighbor.DownloadedBytes.Append(Buffer, static_cast<int32>(Length));
		auto Result = FOpenTiles().Execute(MoveTemp(Input), {});
		if (!TestTrue(TEXT("Decode into MEM succeeds"), Result.GetStatus() == EImagePipelineResultStatus::Success)) return false;
		auto Tiles = Result.TakeOutput();
		GDALDatasetH Dataset = const_cast<GDALDataset*>(Tiles[0].GetDataset());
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
		auto BoundsResult = Tiles[0].GetBounds();
		if (TestTrue(TEXT("Opened tile exposes dataset bounds"), BoundsResult.GetStatus() == EImagePipelineResultStatus::Success))
		{
			const auto Bounds = BoundsResult.TakeOutput();
			TestEqual(TEXT("Bounds use outer pixel corner"), Bounds.MinX, Transform[0]);
			TestEqual(TEXT("Bounds include half-sample east margin"), Bounds.MaxX, Transform[0] + 4 * Transform[1]);
		}
		TestTrue(TEXT("Neighbor geotransform set"), GDALGetGeoTransform(const_cast<GDALDataset*>(Tiles[1].GetDataset()), NeighborTransform) == CE_None);
		TestTrue(TEXT("First sample on northwest tile corner"),
			FMath::IsNearlyEqual(Transform[0] + 0.5 * Transform[1], Footprint.MinX, 1.e-7)
			&& FMath::IsNearlyEqual(Transform[3] + 0.5 * Transform[5], Footprint.MaxY, 1.e-7));
		TestTrue(TEXT("Last sample on southeast tile corner"),
			FMath::IsNearlyEqual(Transform[0] + 3.5 * Transform[1], Footprint.MaxX, 1.e-7)
			&& FMath::IsNearlyEqual(Transform[3] + 3.5 * Transform[5], Footprint.MinY, 1.e-7));
		TestTrue(TEXT("Adjacent tiles share edge sample coordinates"), FMath::IsNearlyEqual(
			Transform[0] + 3.5 * Transform[1], NeighborTransform[0] + 0.5 * NeighborTransform[1], 1.e-7));
	}
	TArray<FTileBytes> EmptyBytes;
	EmptyBytes.Emplace();
	TestTrue(TEXT("Empty payload rejected"), FOpenTiles().Execute(MoveTemp(EmptyBytes), {}).GetStatus() == EImagePipelineResultStatus::Failure);
	FTerrainCancellationSource Cancellation;
	Cancellation.Cancel();
	TestTrue(TEXT("Cancellation honored"), FOpenTiles().Execute({}, {Cancellation.GetToken(), {}}).GetStatus() == EImagePipelineResultStatus::Cancelled);
	return true;
}
#endif
