#include "TerrainTypes.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include <type_traits>
THIRD_PARTY_INCLUDES_START
#include "gdal_priv.h"
THIRD_PARTY_INCLUDES_END

namespace
{
class FTrackedDataset : public GDALDataset
{
public:
	FTrackedDataset(TArray<int32>& InClosed, int32 InId) : Closed(InClosed), Id(InId) {}
	virtual ~FTrackedDataset() override { Closed.Add(Id); }
private:
	TArray<int32>& Closed;
	int32 Id;
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDatasetOwnershipTest, "GeoSim.Terrain.DatasetOwnership",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDatasetOwnershipTest::RunTest(const FString&)
{
	auto CheckMoves = [this]<typename TOwner>()
	{
		static_assert(!std::is_copy_constructible_v<TOwner> && !std::is_copy_assignable_v<TOwner>);
		TArray<int32> Closed;
		{
			TOwner Source;
			Source.Dataset = new FTrackedDataset(Closed, 1);
			auto* Original = Source.Dataset;
			TOwner Moved(MoveTemp(Source));
			TestNull(TEXT("Move construction clears source"), Source.Dataset);
			TestTrue(TEXT("Move construction transfers dataset"), Moved.Dataset == Original);
			TOwner Destination;
			Destination.Dataset = new FTrackedDataset(Closed, 2);
			Destination = MoveTemp(Moved);
			TestNull(TEXT("Move assignment clears source"), Moved.Dataset);
			TestTrue(TEXT("Move assignment transfers dataset"), Destination.Dataset == Original);
			TestTrue(TEXT("Old dataset closed on replacement"), Closed == TArray<int32>{2});
			TOwner* Self = &Destination;
			Destination = MoveTemp(*Self);
			TestTrue(TEXT("Self move retains ownership"), Destination.Dataset == Original);
		}
		TestTrue(TEXT("Each owned dataset closed exactly once"), Closed == TArray<int32>({2, 1}));
	};
	CheckMoves.operator()<FTile>();
	CheckMoves.operator()<FMosaic>();
	CheckMoves.operator()<FCroppedMosaic>();

	TArray<int32> Closed;
	{
		FCroppedMosaic Crop;
		Crop.Dataset = new FTrackedDataset(Closed, 3);
		{
			FMosaic Mosaic;
			Mosaic.SourceTiles.Emplace();
			Mosaic.SourceTiles[0].Dataset = new FTrackedDataset(Closed, 1);
			Mosaic.Dataset = new FTrackedDataset(Closed, 2);
		}
		TestTrue(TEXT("Mosaic closes before its sources; crop remains independent"), Closed == TArray<int32>({2, 1}));
	}
	TestTrue(TEXT("Independent crop closes separately"), Closed == TArray<int32>({2, 1, 3}));
	return true;
}
#endif
