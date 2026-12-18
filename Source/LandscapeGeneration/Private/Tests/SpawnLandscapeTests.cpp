#include "LandscapeGenerator.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/World.h"
#include "Landscape.h"
#include "LandscapeDataAccess.h"
#include "LandscapeEdit.h"
#include "LandscapeEditLayer.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceConstant.h"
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
	auto* Generator = World->SpawnActor<ALandscapeGenerator>();
	if (!TestNotNull(TEXT("Generator actor"), Generator)) return false;
	for (const FIntPoint Size : {FIntPoint(64, 64), FIntPoint(70, 50)})
	{
		FHeightmapResult Input;
		Input.Resolution = Size;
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
		Input.MinElevationMeters = -100;
		Input.MaxElevationMeters = 3000;
		const double ExpectedMinElevation = Input.MinElevationMeters;
		const double ExpectedMaxElevation = Input.MaxElevationMeters;
		const FGeoBounds SourceBounds = Input.Bounds;
		auto Error = Generator->SpawnLandscape(Input);
		if (!TestTrue(TEXT("Landscape import succeeds"), !Error.IsSet())) return false;
		const auto* Output = Generator;
		const FIntPoint UntrimmedResolution{Generator->Resolution};
		ALandscape* Landscape = Output->SpawnedLandscape.Get();
		if (!TestNotNull(TEXT("Landscape actor returned"), Landscape)) return false;
		TestTrue(TEXT("Rotation unchanged"), Landscape->GetActorRotation().IsZero());
		const FVector Scale = Landscape->GetActorScale3D();
		const FVector Location = Landscape->GetActorLocation();
		const FVector Center = Landscape->GetLoadedBounds().GetCenter();
		TestTrue(TEXT("Fitted Landscape centered in world X/Y"), FMath::Abs(Center.X) < 0.01 && FMath::Abs(Center.Y) < 0.01);
		TestTrue(TEXT("Minimum encoded height restores original elevation"), FMath::IsNearlyEqual(
			Location.Z + LandscapeDataAccess::GetLocalHeight(1) * Scale.Z,
			ExpectedMinElevation * 100.0, 1.e-6));
		const double ExpectedUnitsToCm = bFeet ? 120000.0 / 3937.0 : 100.0;
		TestTrue(TEXT("Native X sample spacing converted to cm"), FMath::IsNearlyEqual(Scale.X, 2 * ExpectedUnitsToCm, 1.e-6));
		TestTrue(TEXT("Native Y sample spacing converted to cm"), FMath::IsNearlyEqual(Scale.Y, 3 * ExpectedUnitsToCm, 1.e-6));
		TestTrue(TEXT("Encoded valid height range becomes original elevation range in cm"), FMath::IsNearlyEqual(
			(LandscapeDataAccess::GetLocalHeight(65535) - LandscapeDataAccess::GetLocalHeight(1)) * Scale.Z, 310000.0, 1.e-6));
		TestTrue(TEXT("Maximum encoded height restores original elevation"), FMath::IsNearlyEqual(
			Location.Z + LandscapeDataAccess::GetLocalHeight(65535) * Scale.Z,
			ExpectedMaxElevation * 100.0, 1.e-6));
		const double SeaLevelSample = 1 - ExpectedMinElevation * 65534.0
			/ (ExpectedMaxElevation - ExpectedMinElevation);
		TestTrue(TEXT("Original zero elevation maps to world Z=0"), FMath::IsNearlyZero(
			Location.Z + (SeaLevelSample - 32768.0) / 128.0 * Scale.Z, 1.e-6));
		TestTrue(TEXT("Terrain components created"), Landscape->LandscapeComponents.Num() > 0);
		if (!TestTrue(TEXT("Default edit layer created"), !Landscape->GetLayersConst().IsEmpty()))
		{
			World->DestroyActor(Landscape);
			return false;
		}
		const FIntPoint Components = Landscape->ComputeComponentCounts();
		TestEqual(TEXT("Fitted width matches component layout"), Output->Resolution.X, Components.X * Landscape->ComponentSizeQuads + 1);
		TestEqual(TEXT("Fitted height matches component layout"), Output->Resolution.Y, Components.Y * Landscape->ComponentSizeQuads + 1);
		TestEqual(TEXT("Minimum elevation retained"), Output->MinElevationMeters, ExpectedMinElevation);
		TestEqual(TEXT("Maximum elevation retained"), Output->MaxElevationMeters, ExpectedMaxElevation);
		TArray<uint16> Readback;
		Readback.SetNumZeroed(Output->Resolution.X * Output->Resolution.Y);
		{
			FLandscapeEditDataInterface Data(Landscape->GetLandscapeInfo(), Landscape->GetLayersConst()[0].EditLayer->GetGuid(), false);
			Data.GetHeightDataFast(0, 0, Output->Resolution.X - 1, Output->Resolution.Y - 1, Readback.GetData(), 0);
		}
		if (Size.X == 64)
		{
			TestEqual(TEXT("Exact-fitting width"), Output->Resolution.X, 64);
			TestTrue(TEXT("Landscape contains input samples"), Readback == ExpectedHeights);
			if (FParse::Param(FCommandLine::Get(), TEXT("TerrainLandscapeRenderTest")))
			{
			Landscape->ForceLayersFullUpdate();
			TArray<uint16> Rendered;
			Rendered.SetNumZeroed(Readback.Num());
			FLandscapeEditLayerRenderHeightParams Render;
			Render.Bounds = FIntRect(0, 0, Output->Resolution.X, Output->Resolution.Y);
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
		FHeightmapResult TrimInput;
		TrimInput.Resolution = Size;
		TrimInput.Bounds = SourceBounds;
		TrimInput.MinElevationMeters = ExpectedMinElevation;
		TrimInput.MaxElevationMeters = ExpectedMaxElevation;
		TrimInput.HeightData = ExpectedHeights;
		auto TrimError = Generator->SpawnLandscape(TrimInput, true);
		if (TestTrue(TEXT("Optional padding trim succeeds"), !TrimError.IsSet()))
		{
			const auto* TrimOutput = Generator;
			ALandscape* Trimmed = TrimOutput->SpawnedLandscape.Get();
			if (TestNotNull(TEXT("Trimmed Landscape"), Trimmed))
			{
				const int32 Quads = Landscape->ComponentSizeQuads;
				const int32 RemoveX = FMath::DivideAndRoundUp(FMath::Max(UntrimmedResolution.X - Size.X, 0), Quads);
				const int32 RemoveY = FMath::DivideAndRoundUp(FMath::Max(UntrimmedResolution.Y - Size.Y, 0), Quads);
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
	FHeightmapResult Invalid;
	Invalid.Resolution = FIntPoint{64, 64};
	TestTrue(TEXT("Invalid sample count fails"), Generator->SpawnLandscape(Invalid).IsSet());
	World->DestroyActor(Generator);
	return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLandscapeHoleTest, "GeoSim.Terrain.TargetVisibilityHole",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLandscapeHoleTest::RunTest(const FString&)
{
	UWorld* World{FAutomationEditorCommonUtils::CreateNewMap()};
	ALandscapeGenerator* Large{World->SpawnActor<ALandscapeGenerator>()};
	FHeightmapResult Input{};
	Input.Resolution = FIntPoint{64, 64};
	Input.HeightData.Init(32768, 64 * 64);
	Input.Bounds = FGeoBounds{.CoordinateReferenceSystem = TEXT("EPSG:3857"), .MinX = 0, .MinY = 0, .MaxX = 640, .MaxY = 640};
	Input.MinElevationMeters = 0;
	Input.MaxElevationMeters = 100;
	for (int32 Y = 0; Y < 64; ++Y)
		for (int32 X = 0; X < 64; ++X) Input.HeightData[Y * 64 + X] = static_cast<uint16>(36000 + X * 20);
	if (!TestFalse(TEXT("Create target"), Large->SpawnLandscape(Input).IsSet())) return false;
	ALandscape* Target{Large->SpawnedLandscape.Get()};
	UMaterialInstanceConstant* SourceMaterial{NewObject<UMaterialInstanceConstant>(Target)};
	UMaterialInterface* ImageryParent{LoadObject<UMaterialInterface>(nullptr, TEXT("/GeoSim/Materials/M_LandscapeImagery.M_LandscapeImagery"))};
	if (!TestNotNull(TEXT("Source imagery material"), ImageryParent)) return false;
	SourceMaterial->SetParentEditorOnly(ImageryParent);
	const FLinearColor ExpectedResolution{64, 64, 0, 0};
	SourceMaterial->SetVectorParameterValueEditorOnly(FMaterialParameterInfo{TEXT("Heightmap Resolution")}, ExpectedResolution);
	SourceMaterial->PostEditChange();
	Target->LandscapeMaterial = SourceMaterial;
	UMaterialInterface* PreviousHoleMaterial{Target->LandscapeHoleMaterial};
	const int32 OriginalLayers{Target->GetEditLayers().Num()};
	ALandscapeGenerator* Small{World->SpawnActor<ALandscapeGenerator>()};
	Small->TargetLandscape = Target;
	Small->BoundaryBlendWidthCm = 4000.0;
	Input.HeightData.Init(32768, 64 * 64);
	Input.Bounds.MaxX = Input.Bounds.MaxY = 320;
	// The PNG covers a much tighter elevation range than the target's encoding.
	Input.MinElevationMeters = 50;
	Input.MaxElevationMeters = 52;
	Input.HeightData[10 * 64 + 10] = 65535;
	Input.HeightData[10 * 64 + 11] = 1;
	const TArray<uint16> OriginalPNGHeights{Input.HeightData};
	const auto Error{Small->SpawnLandscape(Input)};
	if (!TestFalse(Error.IsSet() ? *Error->Message : TEXT("Create replacement and hole"), Error.IsSet())) return false;
	if (!TestNotNull(TEXT("Generated hole material instance"), Small->TargetHoleMaterial.Get())) return false;
	TestTrue(TEXT("Hole material assigned to target"), Target->LandscapeHoleMaterial == Small->TargetHoleMaterial);
	FLinearColor CopiedResolution{};
	TestTrue(TEXT("Target imagery parameters are copied"),
		Small->TargetHoleMaterial->GetVectorParameterValue(FMaterialParameterInfo{TEXT("Heightmap Resolution")}, CopiedResolution)
		&& CopiedResolution == ExpectedResolution);
	TestEqual(TEXT("Hole material uses requested parent"), Small->TargetHoleMaterial->Parent->GetPathName(),
		FString{TEXT("/GeoSim/Materials/M_LandscapeHoleImagery.M_LandscapeHoleImagery")});
	TestEqual(TEXT("Target gains one dedicated edit layer"), Target->GetEditLayers().Num(), OriginalLayers + 1);
	ALandscape* Replacement{Small->SpawnedLandscape.Get()};
	TestEqual(TEXT("Target Z scale reused"), Replacement->GetActorScale3D().Z, Target->GetActorScale3D().Z);
	TestEqual(TEXT("Target Z offset reused"), Replacement->GetActorLocation().Z, Target->GetActorLocation().Z);
	TestEqual(TEXT("Smaller X resolution preserved"), Replacement->GetActorScale3D().X, 500.0);
	TestEqual(TEXT("Smaller Y resolution preserved"), Replacement->GetActorScale3D().Y, 500.0);
	TestTrue(TEXT("PNG buffer unchanged"), Input.HeightData == OriginalPNGHeights);
	TestEqual(TEXT("PNG elevation metadata unchanged"), Input.MinElevationMeters, 50.0);
	const ULandscapeEditLayerBase* Blend{Replacement->GetEditLayerConst(FName{TEXT("BoundaryBlend")})};
	if (!TestNotNull(TEXT("Separate boundary height layer"), Blend)) return false;
	TArray<uint16> BlendedHeights{}, BlendDeltas{};
	BlendedHeights.Init(0, 64 * 64);
	BlendDeltas.Init(0, 64 * 64);
	{
		FLandscapeEditDataInterface ReadMerged{Replacement->GetLandscapeInfo(), FGuid{}};
		ReadMerged.GetHeightDataFast(0, 0, 63, 63, BlendedHeights.GetData(), 0);
		FLandscapeEditDataInterface ReadLayer{Replacement->GetLandscapeInfo(), Blend->GetGuid()};
		ReadLayer.GetHeightDataFast(0, 0, 63, 63, BlendDeltas.GetData(), 0);
	}
	const double OriginalEncoded{FMath::RoundToDouble(32768.0 + 100.0 / Target->GetActorScale3D().Z * LANDSCAPE_INV_ZSCALE)};
	TestTrue(TEXT("Interior retains original world elevation"), FMath::Abs(BlendedHeights[31 * 64 + 31] - OriginalEncoded) <= 1);
	for (const int32 X : {10, 11})
	{
		const double WorldZ{Replacement->GetActorLocation().Z + LandscapeDataAccess::GetLocalHeight(BlendedHeights[10 * 64 + X]) * Replacement->GetActorScale3D().Z};
		TestTrue(TEXT("Source range endpoints preserve elevations after import"), FMath::Abs(WorldZ - (X == 10 ? 5200.0 : 5000.0)) < 0.2);
	}
	TestEqual(TEXT("Interior has neutral additive delta"), BlendDeltas[31 * 64 + 31], static_cast<uint16>(32768));
	for (const int32 X : {0, 4, 63})
	{
		const double TargetX{15.75 + X * 0.5};
		const double TargetEncoded{36000.0 + TargetX * 20.0};
		const double Weight{X == 4 ? 0.5 : 1.0};
		const double Expected{OriginalEncoded + (TargetEncoded - OriginalEncoded) * Weight};
		TestTrue(TEXT("Different-resolution target heights blend with smooth falloff"),
			FMath::Abs(BlendedHeights[31 * 64 + X] - Expected) <= 2.0);
	}
	Replacement->DeleteLayer(Replacement->GetLayerIndex(Blend->GetGuid()));
	Replacement->RequestLayersContentUpdateForceAll(ELandscapeLayerUpdateMode::Update_All, true);
	Replacement->ForceUpdateLayersContent();
	{
		FLandscapeEditDataInterface ReadOriginal{Replacement->GetLandscapeInfo(), FGuid{}};
		ReadOriginal.GetHeightDataFast(0, 0, 63, 63, BlendedHeights.GetData(), 0);
	}
	TestTrue(TEXT("Removing blend layer restores original border height"), FMath::Abs(BlendedHeights[31 * 64] - OriginalEncoded) <= 1);
	const FGuid Guid{Target->GetEditLayer(Target->GetEditLayers().Num() - 1)->GetGuid()};
	{
		Target->SetEditingLayer(Guid);
		FLandscapeEditDataInterface Edit{Target->GetLandscapeInfo(), Guid};
		const FIntRect Rect{Target->GetBoundingRect()};
		const int32 Width{Rect.Max.X - Rect.Min.X + 1};
		TArray<uint8> Values{};
		Values.Init(0, Width * (Rect.Max.Y - Rect.Min.Y + 1));
		Edit.GetWeightDataFast(ALandscapeProxy::VisibilityLayer, Rect.Min.X, Rect.Min.Y, Rect.Max.X, Rect.Max.Y, Values.GetData(), 0);
		const int32 X{(Rect.Max.X - Rect.Min.X) / 2}, Y{(Rect.Max.Y - Rect.Min.Y) / 2};
		TestEqual(TEXT("Center of target is a hole"), Values[Y * Width + X], static_cast<uint8>(255));
		TestEqual(TEXT("Outside replacement remains visible"), Values[0], static_cast<uint8>(0));
		// The replacement spans target coordinates 15.75..47.25: no half-cell margin.
		TestEqual(TEXT("First grid point inside replacement is hidden"), Values[Y * Width + 16], static_cast<uint8>(255));
		TestEqual(TEXT("Last grid point inside replacement is hidden"), Values[Y * Width + 47], static_cast<uint8>(255));
		TestEqual(TEXT("Grid point before replacement stays visible"), Values[Y * Width + 15], static_cast<uint8>(0));
		TestEqual(TEXT("Grid point after replacement stays visible"), Values[Y * Width + 48], static_cast<uint8>(0));
		Target->SetEditingLayer(FGuid{});
	}
	Small->DeleteGeneratedLandscape();
	TestEqual(TEXT("Deleting replacement restores target layers"), Target->GetEditLayers().Num(), OriginalLayers);
	TestTrue(TEXT("Target survives deletion"), IsValid(Target));
	TestTrue(TEXT("Previous hole material restored"), Target->LandscapeHoleMaterial == PreviousHoleMaterial);
	return true;
}
#endif
