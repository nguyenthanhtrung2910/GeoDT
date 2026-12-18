#include "LandscapeGenerator.h"
#include "Engine/World.h"
#include "Engine/Level.h"
#include "Landscape.h"
#include "LandscapeDataAccess.h"
#include "LandscapeImportHelper.h"
#include "ScopedTransaction.h"

THIRD_PARTY_INCLUDES_START
#include "ogr_spatialref.h"
THIRD_PARTY_INCLUDES_END

TOptional<FPipelineError> ALandscapeGenerator::SpawnLandscape(const FHeightmapResult& Heightmap, bool bTrimPadding)
{
	if (!IsInGameThread())
		return FPipelineError{
			.Code = TEXT("WrongThread"), .Message = TEXT("Landscape creation must run on the game thread.")
		};
	UWorld* World = GetWorld();
	if (!World || World->WorldType != EWorldType::Editor || !World->GetCurrentLevel())
		return FPipelineError{
			.Code = TEXT("InvalidLandscapeWorld"), .Message = TEXT("Landscape creation requires an editor world.")
		};
	if (Heightmap.Resolution.X < 2 || Heightmap.Resolution.Y < 2 || static_cast<int64>(Heightmap.Resolution.X) * Heightmap.Resolution.Y !=
		Heightmap.HeightData.Num())
		return FPipelineError{
			.Code = TEXT("InvalidHeightBuffer"),
			.Message = TEXT("Height samples must match the heightmap dimensions, with at least two samples per axis.")
		};

	OGRSpatialReference SourceCRS;
	if (!Heightmap.Bounds.IsValid()
		|| SourceCRS.SetFromUserInput(TCHAR_TO_UTF8(*Heightmap.Bounds.CoordinateReferenceSystem)) != OGRERR_NONE
		|| !SourceCRS.IsProjected())
		return FPipelineError{
			.Code = TEXT("InvalidLandscapeCRS"),
			.Message = TEXT("Landscape scaling requires source bounds in a projected CRS with linear units.")
		};
	const double UnitsToCm = SourceCRS.GetLinearUnits() * 100.0;
	const double HeightRangeMeters = Heightmap.MaxElevationMeters - Heightmap.MinElevationMeters;
	if (!FMath::IsFinite(Heightmap.MinElevationMeters) || !FMath::IsFinite(Heightmap.MaxElevationMeters)
		|| !FMath::IsFinite(HeightRangeMeters) || HeightRangeMeters <= 0)
		return FPipelineError{
			.Code = TEXT("InvalidHeightEncoding"),
			.Message = TEXT("Landscape scaling requires a finite, increasing elevation range.")
		};
	// Bounds are outer pixel edges. Preserve native sample spacing when fitting the layout.
	// Only the actor scale converts source CRS units to Unreal centimeters.
	FVector Scale{
		(Heightmap.Bounds.MaxX - Heightmap.Bounds.MinX) / Heightmap.Resolution.X * UnitsToCm,
		(Heightmap.Bounds.MaxY - Heightmap.Bounds.MinY) / Heightmap.Resolution.Y * UnitsToCm,
		HeightRangeMeters * 100.0 * LANDSCAPE_INV_ZSCALE / 65534.0};
	const double SourceScaleZ{Scale.Z};
	const double SourceOffsetZ{(Heightmap.MinElevationMeters + Heightmap.MaxElevationMeters) * 0.5 * 100.0};
	double OffsetZ{SourceOffsetZ};
	if (TargetLandscape)
	{
		if (!IsValid(TargetLandscape) || TargetLandscape->GetWorld() != World)
			return FPipelineError{.Code = TEXT("InvalidLandscapeTarget"), .Message = TEXT("Target landscape must be valid in the current editor world.")};
		const FRotator Rotation{TargetLandscape->GetActorRotation()};
		Scale.Z = TargetLandscape->GetActorScale3D().Z;
		OffsetZ = TargetLandscape->GetActorLocation().Z;
		if (!FMath::IsNearlyZero(Rotation.Pitch) || !FMath::IsNearlyZero(Rotation.Roll)
			|| !FMath::IsFinite(OffsetZ))
			return FPipelineError{.Code = TEXT("InvalidLandscapeTarget"), .Message = TEXT("Target vertical encoding requires a finite Z offset and no pitch or roll.")};
	}
	// UInt16 samples 1..65535 span 65534 steps; zero is reserved for missing data.
	if (Scale.ContainsNaN() || Scale.X <= 0 || Scale.Y <= 0 || Scale.Z <= 0)
		return FPipelineError{
			.Code = TEXT("InvalidLandscapeScale"),
			.Message = TEXT("The raster bounds and elevation range must produce finite positive Landscape scales.")
		};

	int32 QuadsPerSection = 63;
	int32 SectionsPerComponent = 1;
	FIntPoint Components;
	FLandscapeImportHelper::ChooseBestComponentSizeForImport(Heightmap.Resolution.X, Heightmap.Resolution.Y,
	                                                         QuadsPerSection, SectionsPerComponent, Components);
	const int64 QuadsPerComponent = static_cast<int64>(QuadsPerSection) * SectionsPerComponent;
	if (bTrimPadding && QuadsPerComponent > 0)
	{
		// Padding is measured in vertex intervals (quads). Round up to whole components.
		// A rounded-up removal may also crop image samples; retain at least one component.
		auto Trim = [QuadsPerComponent](const int32 Count, const int32 ImageSize)
		{
			const int64 Gap = FMath::Max<int64>(static_cast<int64>(Count) * QuadsPerComponent + 1 - ImageSize, 0);
			const int64 Remove = FMath::DivideAndRoundUp(Gap, QuadsPerComponent);
			return static_cast<int32>(FMath::Max<int64>(static_cast<int64>(Count) - Remove, 1));
		};
		Components.X = Trim(Components.X, Heightmap.Resolution.X);
		Components.Y = Trim(Components.Y, Heightmap.Resolution.Y);
	}
	const int64 Width = static_cast<int64>(Components.X) * QuadsPerComponent + 1;
	const int64 Height = static_cast<int64>(Components.Y) * QuadsPerComponent + 1;
	if (Components.X <= 0 || Components.Y <= 0 || Width <= 1 || Height <= 1
		|| Width > MAX_int32 || Height > MAX_int32 || Width * Height > MAX_int32)
		return FPipelineError{
			.Code = TEXT("InvalidLandscapeSize"),
			.Message = TEXT("Cannot fit the heightmap into a supported Landscape layout.")
		};
	TArray<uint16> Heights;
	// Center the image: extend edges for larger layouts, crop edges for smaller ones.
	FLandscapeImportHelper::TransformHeightmapImportData(Heightmap.HeightData, Heights,
	                                                     FLandscapeImportResolution(Heightmap.Resolution.X, Heightmap.Resolution.Y),
	                                                     FLandscapeImportResolution(Width, Height),
	                                                     ELandscapeImportTransformType::ExpandCentered);
	if (Heights.Num() != Width * Height)
		return FPipelineError{
			.Code = TEXT("LandscapeFitFailed"),
			.Message = TEXT("Cannot fit the height samples to the Landscape layout.")
		};
	if (TargetLandscape)
	{
		// Remap only the import copy. The pipeline buffer and any saved PNG retain their source encoding.
		for (uint16& Value : Heights)
		{
			const double WorldZ{SourceOffsetZ + LandscapeDataAccess::GetLocalHeight(Value) * SourceScaleZ};
			const double Encoded{FMath::RoundToDouble(32768.0 + (WorldZ - OffsetZ) / Scale.Z * LANDSCAPE_INV_ZSCALE)};
			if (!FMath::IsFinite(Encoded) || Encoded < 0.0 || Encoded > 65535.0)
				return FPipelineError{.Code = TEXT("TargetHeightRangeExceeded"),
					.Message = TEXT("Original smaller-landscape elevations do not fit the target's Z scale and offset.")};
			Value = static_cast<uint16>(Encoded);
		}
	}

	const FScopedTransaction Transaction(NSLOCTEXT("LandscapeGeneration", "SpawnLandscape", "Create terrain Landscape"));
	Modify();
	World->GetCurrentLevel()->Modify();
	FActorSpawnParameters Parameters;
	Parameters.OverrideLevel = World->GetCurrentLevel();
	Parameters.ObjectFlags |= RF_Transactional;
	Parameters.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	ALandscape* Landscape = World->SpawnActor<ALandscape>(ALandscape::StaticClass(), FTransform::Identity, Parameters);
	if (!Landscape)
		return FPipelineError{
			.Code = TEXT("LandscapeSpawnFailed"), .Message = TEXT("Cannot spawn the Landscape actor.")
		};
	Landscape->SetActorLabel(TEXT("Terrain Landscape"));
	Landscape->SetActorTransform(FTransform::Identity);
	Landscape->SetActorScale3D(Scale);
	// Imported vertices span 0..Width-1 / Height-1. Center the fitted grid in X/Y.
	// Reuse the target's vertical transform when its encoding is used.
	Landscape->SetActorLocation(FVector(
		-static_cast<double>(Width - 1) * Scale.X * 0.5,
		-static_cast<double>(Height - 1) * Scale.Y * 0.5,
		OffsetZ));
	TMap<FGuid, TArray<uint16>> HeightData;
	// Import the base heights once. Unreal creates the default edit layer from them.
	HeightData.Add(FGuid(), MoveTemp(Heights));
	TMap<FGuid, TArray<FLandscapeImportLayerInfo>> MaterialLayers;
	MaterialLayers.Add(FGuid());
	Landscape->Import(FGuid::NewGuid(), 0, 0, static_cast<int32>(Width) - 1, static_cast<int32>(Height) - 1,
	                  SectionsPerComponent, QuadsPerSection, HeightData, nullptr, MaterialLayers,
	                  ELandscapeImportAlphamapType::Additive, {});
	// Import has copied the samples into Unreal's Landscape textures.
	HeightData.Empty();
	if (Landscape->LandscapeComponents.IsEmpty())
	{
		World->DestroyActor(Landscape);
		return FPipelineError{
			.Code = TEXT("LandscapeImportFailed"),
			.Message = TEXT("Landscape import did not create terrain components.")
		};
	}
	[[maybe_unused]] bool LandscapeDirty = Landscape->MarkPackageDirty();
	SpawnedLandscape = Landscape;
	LandscapeCRS = Heightmap.Bounds.CoordinateReferenceSystem;
	GeographicOrigin = FVector2D{
		Heightmap.Bounds.MinX + Scale.X / UnitsToCm * 0.5,
		Heightmap.Bounds.MaxY - Scale.Y / UnitsToCm * 0.5};
	// ExpandCentered places the original sample grid at the centered integer offset.
	GeographicToLandscape = FTransform{
		FQuat::Identity,
		FVector{static_cast<double>((Width - Heightmap.Resolution.X) / 2),
			static_cast<double>((Height - Heightmap.Resolution.Y) / 2), 0.0},
		FVector{1.0 / Scale.X, 1.0 / Scale.Y, 1.0}};
	Resolution = FIntPoint{static_cast<int32>(Width), static_cast<int32>(Height)};
	HeightmapResolution = Heightmap.Resolution;
	MinElevationMeters = Heightmap.MinElevationMeters;
	MaxElevationMeters = Heightmap.MaxElevationMeters;
	if (const auto Error = BlendBoundaryHeights(); Error.IsSet()) return Error;
	return CutTargetLandscapeHole();
}
