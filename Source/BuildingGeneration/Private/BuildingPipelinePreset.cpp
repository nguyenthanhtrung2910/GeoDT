#include "BuildingPipelinePreset.h"
#include "Building.h"
#include "Internationalization/Regex.h"
#include "WallComponent.h"
#include "Engine/StaticMesh.h"

bool UBuildingPipelinePreset::HasModularWalls() const
{
	return !WallLayers.IsEmpty() || (IsValid(WallPreset) ? IsValid(WallPreset->Settings.WallMesh) : IsValid(WallMesh));
}

void UBuildingPipelinePreset::ConfigureWallLayers(ABuilding& Building) const
{
	if (WallLayers.IsEmpty())
	{
		Building.ResizeWallLayers(1);
		ConfigureLegacyWallLayer(*Building.WallLayers[0], Building.BuildingHeightCm);
		return;
	}

	TArray<UWallGenerationPreset*> Presets{};
	TArray<double> Heights{};
	double TotalHeight{};
	for (const FBuildingWallLayerPreset& Entry : WallLayers)
	{
		UWallGenerationPreset* LayerPreset{Entry.InlinePreset ? Entry.InlinePreset.Get() : Entry.Preset.Get()};
		if (!IsValid(LayerPreset) || !IsValid(LayerPreset->Settings.WallMesh))
		{
			Building.ResizeWallLayers(0);
			return;
		}
		const FWallGenerationSettings& Settings{LayerPreset->Settings};
		const double FloorHeight{
			Settings.WallHeightCm == 0.0
				? Settings.WallMesh->GetBoundingBox().GetSize().Z
				: Settings.WallHeightCm
		};
		const double Height{FloorHeight * Settings.NumFloors};
		if (Settings.NumFloors < 1 || !FMath::IsFinite(Height) || Height <= 0.0)
		{
			Building.ResizeWallLayers(0);
			return;
		}
		Presets.Add(LayerPreset);
		Heights.Add(Height);
		TotalHeight += Height;
	}
	if (!FMath::IsFinite(TotalHeight))
	{
		Building.ResizeWallLayers(0);
		return;
	}

	Building.ResizeWallLayers(Presets.Num());
	for (int32 Index = 0; Index < Presets.Num(); ++Index)
	{
		UWallComponent& Layer{*Building.WallLayers[Index]};
		Layer.SetImportedPreset(*Presets[Index], IsValid(WallLayers[Index].InlinePreset),
		                        Building.BuildingHeightCm * (Heights[Index] / TotalHeight));
	}
}

void UBuildingPipelinePreset::ConfigureLegacyWallLayer(UWallComponent& Layer, double BuildingHeightCm) const
{
	Layer.Preset = WallPreset;
	Layer.ImportedTotalHeightCm = BuildingHeightCm;
	if (IsValid(WallPreset)) return;
	Layer.WallMesh = WallMesh;
	Layer.PostMesh = PostMesh;
	Layer.CornerMesh = CornerMesh;
	Layer.FillerMeshes = FillerMeshes;
	Layer.WallLengthCm = WallLengthCm;
	Layer.NumFloors = FMath::Max(1, NumFloors);
	Layer.WallHeightCm = BuildingHeightCm / Layer.NumFloors;
	Layer.FillerGapToleranceCm = FillerGapToleranceCm;
	Layer.CornerMergeDistanceCm = CornerMergeDistanceCm;
	Layer.bDeformCornerMesh = bDeformCornerMesh;
	Layer.CornerSourceYawDegrees = CornerSourceYawDegrees;
	Layer.CornerYawOffsetDegrees = CornerYawOffsetDegrees;
}

TOptional<double> UBuildingPipelinePreset::ParseHeightCm(const FString& Text)
{
	const FString Value{Text.TrimStartAndEnd().ToLower()};
	const FRegexPattern Pattern{TEXT("^([0-9]+(?:\\.[0-9]+)?)\\s*(m|ft|')?$")};
	if (FRegexMatcher Matcher{Pattern, Value}; Matcher.FindNext())
	{
		if (double Number{}; LexTryParseString(Number, *Matcher.GetCaptureGroup(1)))
		{
			const FString Unit{Matcher.GetCaptureGroup(2)};
			if (const double Cm{Number * (Unit == TEXT("ft") || Unit == TEXT("'") ? 30.48 : 100.0)}; FMath::IsFinite(Cm)
				&& Cm > 0.0) return Cm;
		}
	}
	const FRegexPattern Imperial{TEXT("^([0-9]+)\\s*'\\s*([0-9]+(?:\\.[0-9]+)?)\\s*(?:\"|'')$")};
	if (FRegexMatcher FeetInches{Imperial, Value}; FeetInches.FindNext())
	{
		double Feet{};
		if (double Inches{}; LexTryParseString(Feet, *FeetInches.GetCaptureGroup(1))
			&& LexTryParseString(Inches, *FeetInches.GetCaptureGroup(2)) && Inches < 12.0)
		{
			if (const double Cm{Feet * 30.48 + Inches * 2.54}; FMath::IsFinite(Cm) && Cm > 0.0) return Cm;
		}
	}
	return {};
}

TOptional<double> UBuildingPipelinePreset::ReadBuildingLevels(const TMap<FString, FString>& Attributes)
{
	if (const FString* Levels = Attributes.Find(TEXT("building:levels")))
	{
		const FString Value{Levels->TrimStartAndEnd()};
		const FRegexPattern Pattern{TEXT("^[0-9]+$")};
		FRegexMatcher Matcher{Pattern, Value};
		double Count{};
		if (Matcher.FindNext() && LexTryParseString(Count, *Value) && FMath::IsFinite(Count) && Count > 0.0)
			return Count;
	}
	return {};
}

int32 UBuildingPipelinePreset::ResolveNumFloors(const TMap<FString, FString>& Attributes, double WallFloorHeightCm,
                                                int32 DefaultNumFloors)
{
	if (FMath::IsFinite(WallFloorHeightCm) && WallFloorHeightCm > 0.0)
		if (const FString* Height{Attributes.Find(TEXT("height"))})
			if (const auto Cm{ParseHeightCm(*Height)}; Cm.IsSet())
				return FMath::RoundToInt(FMath::Clamp(Cm.GetValue() / WallFloorHeightCm, 1.0,
				                                      static_cast<double>(MAX_int32)));
	if (const auto Levels{ReadBuildingLevels(Attributes)}; Levels.IsSet() && Levels.GetValue() <= MAX_int32)
		return static_cast<int32>(Levels.GetValue());
	return FMath::Max(1, DefaultNumFloors);
}

double UBuildingPipelinePreset::ResolveBuildingHeightCm(const TMap<FString, FString>& Attributes) const
{
	if (const FString* Height{Attributes.Find(TEXT("height"))})
		if (const auto Cm{ParseHeightCm(*Height)}; Cm.IsSet()) return Cm.GetValue();
	if (const auto Levels{ReadBuildingLevels(Attributes)}; Levels.IsSet())
	{
		const double Cm{Levels.GetValue() * FloorHeightCm};
		if (FMath::IsFinite(Cm) && Cm > 0.0) return Cm;
	}
	return DefaultBuildingHeightCm;
}
