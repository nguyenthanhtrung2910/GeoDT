#include "Pipeline/BlockIOs.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include <type_traits>
THIRD_PARTY_INCLUDES_START
#include "gdal_priv.h"
THIRD_PARTY_INCLUDES_END

namespace
{
template <typename T>
concept FExposesWritableDataset = requires(T& Owner) { Owner.OwnedDataset; };

static_assert(!FExposesWritableDataset<FRasterDataset>);
static_assert(!FExposesWritableDataset<FMosaicDataset>);
static_assert(std::is_same_v<decltype(std::declval<FRasterDataset&>().GetDataset()), const GDALDataset*>);
static_assert(std::is_same_v<decltype(std::declval<const FRasterDataset&>().GetDataset()), const GDALDataset*>);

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
			Source.SetDataset(new FTrackedDataset(Closed, 1));
			auto* Original = Source.GetDataset();
			TOwner Moved(MoveTemp(Source));
			TestNull(TEXT("Move construction clears source"), Source.GetDataset());
			TestTrue(TEXT("Move construction transfers dataset"), Moved.GetDataset() == Original);
			TOwner Destination;
			Destination.SetDataset(new FTrackedDataset(Closed, 2));
			Destination = MoveTemp(Moved);
			TestNull(TEXT("Move assignment clears source"), Moved.GetDataset());
			TestTrue(TEXT("Move assignment transfers dataset"), Destination.GetDataset() == Original);
			TestTrue(TEXT("Old dataset closed on replacement"), Closed == TArray<int32>{2});
			TOwner* Self = &Destination;
			Destination = MoveTemp(*Self);
			TestTrue(TEXT("Self move retains ownership"), Destination.GetDataset() == Original);
		}
		TestTrue(TEXT("Each owned dataset closed exactly once"), Closed == TArray<int32>({2, 1}));
	};
	{
		TArray<int32> Replaced;
		FRasterDataset Owner;
		Owner.SetDataset(new FTrackedDataset(Replaced, 1));
		Owner.SetDataset(new FTrackedDataset(Replaced, 2));
		TestTrue(TEXT("SetDataset closes the replaced dataset"), Replaced == TArray<int32>{1});
		Owner.SetDataset(nullptr);
		TestTrue(TEXT("SetDataset releases ownership on null"), Replaced == TArray<int32>({1, 2}));
		TestNull(TEXT("Released dataset is null"), Owner.GetDataset());
	}
	CheckMoves.operator()<FRasterDataset>();
	CheckMoves.operator()<FMosaicDataset>();

	TArray<int32> Closed;
	{
		FRasterDataset Crop;
		Crop.SetDataset(new FTrackedDataset(Closed, 3));
		{
			FMosaicDataset Mosaic;
			Mosaic.SourceTiles.Emplace();
			Mosaic.SourceTiles[0].SetDataset(new FTrackedDataset(Closed, 1));
			Mosaic.SetDataset(new FTrackedDataset(Closed, 2));
		}
		TestTrue(TEXT("Mosaic closes before its sources; crop remains independent"), Closed == TArray<int32>({2, 1}));
	}
	TestTrue(TEXT("Independent crop closes separately"), Closed == TArray<int32>({2, 1, 3}));
	return true;
}
#endif
