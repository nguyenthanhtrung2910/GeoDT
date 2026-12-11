#include "Pipeline/BlockIOs.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
THIRD_PARTY_INCLUDES_START
#include "gdal.h"
#include "ogr_spatialref.h"
THIRD_PARTY_INCLUDES_END

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRasterBoundsTest, "GeoSim.Terrain.RasterBounds",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FRasterBoundsTest::RunTest(const FString&)
{
    FRasterDataset Raster;
    TestTrue(TEXT("Missing dataset reports error"), Raster.GetBounds().GetStatus() == EImagePipelineResultStatus::Failure);
    GDALDatasetH Dataset = GDALCreate(GDALGetDriverByName("MEM"), "", 4, 3, 1, GDT_Float32, nullptr);
    if (!TestNotNull(TEXT("Fixture dataset"), Dataset)) return false;
    Raster = FRasterDataset{static_cast<GDALDataset*>(Dataset)};
    TestTrue(TEXT("Missing georeference reports error"), Raster.GetBounds().GetStatus() == EImagePipelineResultStatus::Failure);
    OGRSpatialReference CRS;
    CRS.importFromEPSG(2227);
    GDALSetSpatialRef(Dataset, &CRS);
    double Transform[6] = {100, 2, -1, 200, 0.5, -3};
    GDALSetGeoTransform(Dataset, Transform);
    auto Result = Raster.GetBounds();
    if (!TestTrue(TEXT("Rotated raster bounds succeed"), Result.GetStatus() == EImagePipelineResultStatus::Success)) return false;
    const auto Bounds = Result.TakeOutput();
    TestEqual(TEXT("All corners contribute to minimum X"), Bounds.MinX, 97.0);
    TestEqual(TEXT("Maximum X in native CRS units"), Bounds.MaxX, 108.0);
    TestEqual(TEXT("Minimum Y in native CRS units"), Bounds.MinY, 191.0);
    TestEqual(TEXT("All corners contribute to maximum Y"), Bounds.MaxY, 202.0);
    OGRSpatialReference Actual;
    Actual.SetFromUserInput(TCHAR_TO_UTF8(*Bounds.CoordinateReferenceSystem));
    TestTrue(TEXT("Dataset feet CRS retained"), Actual.IsSame(&CRS) != 0);
    Transform[0] += 10;
    GDALSetGeoTransform(Dataset, Transform);
    TestEqual(TEXT("Bounds reflect updated dataset rather than stale metadata"), Raster.GetBounds().TakeOutput().MinX, 107.0);
    return true;
}
#endif
