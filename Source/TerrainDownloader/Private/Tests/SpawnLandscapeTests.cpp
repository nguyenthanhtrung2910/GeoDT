#include "Stages/SpawnLandscape.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/World.h"
#include "Landscape.h"
#include "LandscapeDataAccess.h"
#include "LandscapeEdit.h"
#include "LandscapeEditLayer.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Tests/AutomationEditorCommon.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpawnLandscapeTest, "GeoSim.Terrain.SpawnLandscape",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FSpawnLandscapeTest::RunTest(const FString&)
{
	UWorld* World = FAutomationEditorCommonUtils::CreateNewMap();
	if (!TestNotNull(TEXT("Editor test world"), World)) return false;
	FSpawnLandscape Stage(World);
	for (const FIntPoint Size : {FIntPoint(64, 64), FIntPoint(70, 50)})
	{
		FPNGResult Input;
		Input.Width = Size.X;
		Input.Height = Size.Y;
		Input.HeightData.Init(32768, Size.X * Size.Y);
		// The same native spacing in projected meters and US survey feet.
		const bool bFeet = Size.X == 70;
		Input.Bounds = {bFeet ? TEXT("EPSG:2227") : TEXT("EPSG:3857"), 6300000, 2100000,
			6300000 + Size.X * 2.0, 2100000 + Size.Y * 3.0};
		if (Size.X == 64)
		{
			for (int32 Index = 0; Index < Input.HeightData.Num(); ++Index)
				Input.HeightData[Index] = static_cast<uint16>(int64(Index) * 65535 / (Input.HeightData.Num() - 1));
		}
		const TArray<uint16> ExpectedHeights = Input.HeightData;
		Input.FilePath = TEXT("heightmap.png");
		Input.Encoding = {.MinElevationMeters = -100, .MaxElevationMeters = 3000};
		const FHeightEncoding ExpectedEncoding = Input.Encoding;
		const FGeoBounds SourceBounds = Input.Bounds;
		auto Result = Stage.Execute(MoveTemp(Input), {});
		if (!TestTrue(TEXT("Landscape import succeeds"), Result.GetStatus() == ETerrainResultStatus::Success)) return false;
		auto Output = Result.TakeOutput();
		ALandscape* Landscape = Output.Landscape.Get();
		if (!TestNotNull(TEXT("Landscape actor returned"), Landscape)) return false;
		TestTrue(TEXT("Rotation unchanged"), Landscape->GetActorRotation().IsZero());
		const FVector Scale = Landscape->GetActorScale3D();
		const FVector Location = Landscape->GetActorLocation();
		const FVector Center = Landscape->GetLoadedBounds().GetCenter();
		TestTrue(TEXT("Fitted Landscape centered in world X/Y"), FMath::Abs(Center.X) < 0.01 && FMath::Abs(Center.Y) < 0.01);
		TestTrue(TEXT("Minimum encoded height restores original elevation"), FMath::IsNearlyEqual(
			Location.Z + LandscapeDataAccess::GetLocalHeight(1) * Scale.Z,
			ExpectedEncoding.MinElevationMeters * 100.0, 1.e-6));
		const double ExpectedUnitsToCm = bFeet ? 120000.0 / 3937.0 : 100.0;
		TestTrue(TEXT("Native X sample spacing converted to cm"), FMath::IsNearlyEqual(Scale.X, 2 * ExpectedUnitsToCm, 1.e-6));
		TestTrue(TEXT("Native Y sample spacing converted to cm"), FMath::IsNearlyEqual(Scale.Y, 3 * ExpectedUnitsToCm, 1.e-6));
		TestTrue(TEXT("Encoded valid height range becomes original elevation range in cm"), FMath::IsNearlyEqual(
			(LandscapeDataAccess::GetLocalHeight(65535) - LandscapeDataAccess::GetLocalHeight(1)) * Scale.Z, 310000.0, 1.e-6));
		TestTrue(TEXT("Maximum encoded height restores original elevation"), FMath::IsNearlyEqual(
			Location.Z + LandscapeDataAccess::GetLocalHeight(65535) * Scale.Z,
			ExpectedEncoding.MaxElevationMeters * 100.0, 1.e-6));
		const double SeaLevelSample = 1 - ExpectedEncoding.MinElevationMeters * 65534.0
			/ (ExpectedEncoding.MaxElevationMeters - ExpectedEncoding.MinElevationMeters);
		TestTrue(TEXT("Original zero elevation maps to world Z=0"), FMath::IsNearlyZero(
			Location.Z + (SeaLevelSample - 32768.0) / 128.0 * Scale.Z, 1.e-6));
		TestTrue(TEXT("Terrain components created"), Landscape->LandscapeComponents.Num() > 0);
		if (!TestTrue(TEXT("Default edit layer created"), !Landscape->GetLayersConst().IsEmpty()))
		{
			World->DestroyActor(Landscape);
			return false;
		}
		const FIntPoint Components = Landscape->ComputeComponentCounts();
		TestEqual(TEXT("Fitted width matches component layout"), Output.Resolution.X, Components.X * Landscape->ComponentSizeQuads + 1);
		TestEqual(TEXT("Fitted height matches component layout"), Output.Resolution.Y, Components.Y * Landscape->ComponentSizeQuads + 1);
		TestEqual(TEXT("Minimum elevation retained"), Output.Encoding.MinElevationMeters, ExpectedEncoding.MinElevationMeters);
		TestEqual(TEXT("Maximum elevation retained"), Output.Encoding.MaxElevationMeters, ExpectedEncoding.MaxElevationMeters);
		TArray<uint16> Readback;
		Readback.SetNumZeroed(Output.Resolution.X * Output.Resolution.Y);
		{
			FLandscapeEditDataInterface Data(Landscape->GetLandscapeInfo(), Landscape->GetLayersConst()[0].EditLayer->GetGuid(), false);
			Data.GetHeightDataFast(0, 0, Output.Resolution.X - 1, Output.Resolution.Y - 1, Readback.GetData(), 0);
		}
		if (Size.X == 64)
		{
			TestEqual(TEXT("Exact-fitting width"), Output.Resolution.X, 64);
			TestTrue(TEXT("Landscape contains input samples"), Readback == ExpectedHeights);
			if (FParse::Param(FCommandLine::Get(), TEXT("TerrainLandscapeRenderTest")))
			{
			Landscape->ForceLayersFullUpdate();
			TArray<uint16> Rendered;
			Rendered.SetNumZeroed(Readback.Num());
			FLandscapeEditLayerRenderHeightParams Render;
			Render.Bounds = FIntRect(0, 0, Output.Resolution.X, Output.Resolution.Y);
			Render.ActiveEditLayers.Init(true, Landscape->GetLayersConst().Num());
			Render.CpuResult = Rendered;
			if (TestTrue(TEXT("Render combined Landscape height layers"), Landscape->SelectiveRenderEditLayersHeightmaps(Render)))
			{
				int32 MaxDifference = 0;
				for (int32 Index = 0; Index < Rendered.Num(); ++Index)
					MaxDifference = FMath::Max(MaxDifference, FMath::Abs(int32(Rendered[Index]) - int32(ExpectedHeights[Index])));
				TestTrue(FString::Printf(TEXT("Combined heights preserve full UInt16 range (max error %d)"), MaxDifference), MaxDifference <= 1);
			}
			}
		}
		else
			TestTrue(TEXT("Auto-fit extends constant edge heights"), Readback.Contains(ExpectedHeights[0]) && !Readback.Contains(0));
		FPNGResult TrimInput;
		TrimInput.Width = Size.X;
		TrimInput.Height = Size.Y;
		TrimInput.Bounds = SourceBounds;
		TrimInput.Encoding = ExpectedEncoding;
		TrimInput.HeightData = ExpectedHeights;
		auto TrimResult = FSpawnLandscape(World, true, true).Execute(MoveTemp(TrimInput), {});
		if (TestTrue(TEXT("Optional padding trim succeeds"), TrimResult.GetStatus() == ETerrainResultStatus::Success))
		{
			auto TrimOutput = TrimResult.TakeOutput();
			ALandscape* Trimmed = TrimOutput.Landscape.Get();
			if (TestNotNull(TEXT("Trimmed Landscape"), Trimmed))
			{
				const int32 Quads = Landscape->ComponentSizeQuads;
				const int32 RemoveX = FMath::DivideAndRoundUp(FMath::Max(Output.Resolution.X - Size.X, 0), Quads);
				const int32 RemoveY = FMath::DivideAndRoundUp(FMath::Max(Output.Resolution.Y - Size.Y, 0), Quads);
				TestEqual(TEXT("Trimmed columns use ceiling of padding"), Trimmed->ComputeComponentCounts().X, FMath::Max(Components.X - RemoveX, 1));
				TestEqual(TEXT("Trimmed rows use ceiling of padding"), Trimmed->ComputeComponentCounts().Y, FMath::Max(Components.Y - RemoveY, 1));
				TestTrue(TEXT("Trimming preserves sample spacing and elevation scale"), Trimmed->GetActorScale3D().Equals(Scale));
				const FVector TrimCenter = Trimmed->GetLoadedBounds().GetCenter();
				TestTrue(TEXT("Trimmed Landscape remains horizontally centered"), FMath::Abs(TrimCenter.X) < 0.01 && FMath::Abs(TrimCenter.Y) < 0.01);
				TestEqual(TEXT("Trimming preserves sea-level offset"), Trimmed->GetActorLocation().Z, Location.Z);
				World->DestroyActor(Trimmed);
			}
		}
		World->DestroyActor(Landscape);
	}
	FPNGResult Invalid;
	Invalid.Width = Invalid.Height = 64;
	TestTrue(TEXT("Invalid sample count fails"), Stage.Execute(MoveTemp(Invalid), {}).GetStatus() == ETerrainResultStatus::Failure);
	FTerrainCancellationSource Cancellation;
	Cancellation.Cancel();
	TestTrue(TEXT("Cancelled run does not spawn"), Stage.Execute({}, {Cancellation.GetToken(), {}}).GetStatus() == ETerrainResultStatus::Cancelled);
	TestTrue(TEXT("Missing world fails"), FSpawnLandscape(nullptr).Execute({}, {}).GetStatus() == ETerrainResultStatus::Failure);
	return true;
}
#endif
