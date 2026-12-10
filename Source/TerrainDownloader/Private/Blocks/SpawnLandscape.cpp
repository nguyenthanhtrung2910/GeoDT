#include "Blocks/SpawnLandscape.h"
#include "Engine/World.h"
#include "Engine/Level.h"
#include "Landscape.h"
#include "LandscapeDataAccess.h"
#include "LandscapeImportHelper.h"
#include "ScopedTransaction.h"

THIRD_PARTY_INCLUDES_START
#include "ogr_spatialref.h"
THIRD_PARTY_INCLUDES_END

FSpawnLandscape::FSpawnLandscape(UWorld* World, bool bInEnabled, bool bInTrimPadding)
	: TargetWorld(World), bEnabled(bInEnabled), bTrimPadding(bInTrimPadding) {}

TImagePipelineResult<FSpawnLandscape::FOutput> FSpawnLandscape::Execute(FInput Input, const FBlockContext& Context) const
{
	using FResult = TImagePipelineResult<FOutput>;
	if (Context.Cancellation.IsCancellationRequested()) return FResult::Cancelled();
	if (!IsInGameThread())
		return FResult::Failure({
			.Code = TEXT("WrongThread"), .Message = TEXT("Landscape creation must run on the game thread.")
		});
	FOutput Output;
	Output.Encoding = Input.Encoding;
	if (!bEnabled)
	{
		return FResult::Success(MoveTemp(Output));
	}
	UWorld* World = TargetWorld.Get();
	if (!World || World->WorldType != EWorldType::Editor || !World->GetCurrentLevel())
		return FResult::Failure({
			.Code = TEXT("InvalidLandscapeWorld"), .Message = TEXT("Landscape creation requires an editor world.")
		});
	if (Input.Width < 2 || Input.Height < 2 || static_cast<int64>(Input.Width) * Input.Height != Input.HeightData.Num())
		return FResult::Failure({
			.Code = TEXT("InvalidHeightBuffer"),
			.Message = TEXT("Height samples must match the heightmap dimensions, with at least two samples per axis.")
		});

	OGRSpatialReference SourceCRS;
	if (!Input.Bounds.IsValid()
		|| SourceCRS.SetFromUserInput(TCHAR_TO_UTF8(*Input.Bounds.CoordinateReferenceSystem)) != OGRERR_NONE
		|| !SourceCRS.IsProjected())
		return FResult::Failure({.Code = TEXT("InvalidLandscapeCRS"), .Message = TEXT("Landscape scaling requires source bounds in a projected CRS with linear units.")});
	const double UnitsToCm = SourceCRS.GetLinearUnits() * 100.0;
	const double HeightRangeMeters = Input.Encoding.MaxElevationMeters - Input.Encoding.MinElevationMeters;
	if (!FMath::IsFinite(Input.Encoding.MinElevationMeters) || !FMath::IsFinite(Input.Encoding.MaxElevationMeters)
		|| !FMath::IsFinite(HeightRangeMeters) || HeightRangeMeters <= 0)
		return FResult::Failure({.Code = TEXT("InvalidHeightEncoding"), .Message = TEXT("Landscape scaling requires a finite, increasing elevation range.")});
	// Bounds are outer pixel edges. Preserve native sample spacing when fitting the layout.
	// Only the actor scale converts source CRS units to Unreal centimeters.
	const FVector Scale(
		(Input.Bounds.MaxX - Input.Bounds.MinX) / Input.Width * UnitsToCm,
		(Input.Bounds.MaxY - Input.Bounds.MinY) / Input.Height * UnitsToCm,
		HeightRangeMeters * 100.0 * LANDSCAPE_INV_ZSCALE / 65534.0);
	// UInt16 samples 1..65535 span 65534 steps; zero is reserved for missing data.
	if (Scale.ContainsNaN() || Scale.X <= 0 || Scale.Y <= 0 || Scale.Z <= 0)
		return FResult::Failure({.Code = TEXT("InvalidLandscapeScale"), .Message = TEXT("The raster bounds and elevation range must produce finite positive Landscape scales.")});

	int32 QuadsPerSection = 63;
	int32 SectionsPerComponent = 1;
	FIntPoint Components;
	FLandscapeImportHelper::ChooseBestComponentSizeForImport(Input.Width, Input.Height,
		QuadsPerSection, SectionsPerComponent, Components);
	const int64 QuadsPerComponent = static_cast<int64>(QuadsPerSection) * SectionsPerComponent;
	if (bTrimPadding && QuadsPerComponent > 0)
	{
		// Padding is measured in vertex intervals (quads). Round up to whole components.
		// A rounded-up removal may also crop image samples; retain at least one component.
		auto Trim = [QuadsPerComponent](int32 Count, int32 ImageSize)
		{
			const int64 Gap = FMath::Max<int64>(int64(Count) * QuadsPerComponent + 1 - ImageSize, 0);
			const int64 Remove = FMath::DivideAndRoundUp(Gap, QuadsPerComponent);
			return static_cast<int32>(FMath::Max<int64>(int64(Count) - Remove, 1));
		};
		Components.X = Trim(Components.X, Input.Width);
		Components.Y = Trim(Components.Y, Input.Height);
	}
	const int64 Width = static_cast<int64>(Components.X) * QuadsPerComponent + 1;
	const int64 Height = static_cast<int64>(Components.Y) * QuadsPerComponent + 1;
	if (Components.X <= 0 || Components.Y <= 0 || Width <= 1 || Height <= 1
		|| Width > MAX_int32 || Height > MAX_int32 || Width * Height > MAX_int32)
		return FResult::Failure({
			.Code = TEXT("InvalidLandscapeSize"),
			.Message = TEXT("Cannot fit the heightmap into a supported Landscape layout.")
		});
	TArray<uint16> Heights;
	// Center the image: extend edges for larger layouts, crop edges for smaller ones.
	FLandscapeImportHelper::TransformHeightmapImportData(Input.HeightData, Heights,
		FLandscapeImportResolution(Input.Width, Input.Height), FLandscapeImportResolution(Width, Height),
		ELandscapeImportTransformType::ExpandCentered);
	if (Heights.Num() != Width * Height)
		return FResult::Failure({
			.Code = TEXT("LandscapeFitFailed"),
			.Message = TEXT("Cannot fit the height samples to the Landscape layout.")
		});
	if (Context.Cancellation.IsCancellationRequested()) return FResult::Cancelled();

	const FScopedTransaction Transaction(NSLOCTEXT("TerrainDownloader", "SpawnLandscape", "Create terrain Landscape"));
	World->GetCurrentLevel()->Modify();
	FActorSpawnParameters Parameters;
	Parameters.OverrideLevel = World->GetCurrentLevel();
	Parameters.ObjectFlags |= RF_Transactional;
	Parameters.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	ALandscape* Landscape = World->SpawnActor<ALandscape>(ALandscape::StaticClass(), FTransform::Identity, Parameters);
	if (!Landscape)
		return FResult::Failure({.Code = TEXT("LandscapeSpawnFailed"), .Message = TEXT("Cannot spawn the Landscape actor.")});
	Landscape->SetActorLabel(TEXT("Terrain Landscape"));
	Landscape->SetActorTransform(FTransform::Identity);
	Landscape->SetActorScale3D(Scale);
	// Imported vertices span 0..Width-1 / Height-1. Center the fitted grid in X/Y.
	// The encoded midpoint represents the original elevation midpoint.
	Landscape->SetActorLocation(FVector(
		-static_cast<double>(Width - 1) * Scale.X * 0.5,
		-static_cast<double>(Height - 1) * Scale.Y * 0.5,
		(Input.Encoding.MinElevationMeters + Input.Encoding.MaxElevationMeters) * 0.5 * 100.0));
	TMap<FGuid, TArray<uint16>> HeightData;
	// Import the base heights once. Unreal creates the default edit layer from them.
	HeightData.Add(FGuid(), MoveTemp(Heights));
	TMap<FGuid, TArray<FLandscapeImportLayerInfo>> MaterialLayers;
	MaterialLayers.Add(FGuid());
	Landscape->Import(FGuid::NewGuid(), 0, 0, static_cast<int32>(Width) - 1, static_cast<int32>(Height) - 1,
		SectionsPerComponent, QuadsPerSection, HeightData, nullptr, MaterialLayers,
		ELandscapeImportAlphamapType::Additive, {});
	// Import has copied the samples into Unreal's Landscape textures.
	Input.HeightData.Empty();
	HeightData.Empty();
	if (Landscape->LandscapeComponents.IsEmpty() || Context.Cancellation.IsCancellationRequested())
	{
		World->DestroyActor(Landscape);
		if (Context.Cancellation.IsCancellationRequested()) return FResult::Cancelled();
		return FResult::Failure({
			.Code = TEXT("LandscapeImportFailed"),
			.Message = TEXT("Landscape import did not create terrain components.")
		});
	}
	[[maybe_unused]] bool LandscapeDirty = Landscape->MarkPackageDirty();
	Output.Landscape = Landscape;
	Output.Resolution = FIntPoint(Width, Height);
	Context.Progress.Report(1.0, TEXT("Created Landscape from height samples"));
	return FResult::Success(MoveTemp(Output));
}
