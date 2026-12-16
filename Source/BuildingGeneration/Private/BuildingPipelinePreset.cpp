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
		const double FloorHeight{Settings.WallHeightCm == 0.0
			? Settings.WallMesh->GetBoundingBox().GetSize().Z : Settings.WallHeightCm};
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
	FRegexMatcher Matcher{Pattern, Value};
	if (Matcher.FindNext())
	{
		double Number{};
		if (LexTryParseString(Number, *Matcher.GetCaptureGroup(1)))
		{
			const FString Unit{Matcher.GetCaptureGroup(2)};
			const double Cm{Number * (Unit == TEXT("ft") || Unit == TEXT("'") ? 30.48 : 100.0)};
			if (FMath::IsFinite(Cm) && Cm > 0.0) return Cm;
		}
	}
	const FRegexPattern Imperial{TEXT("^([0-9]+)\\s*'\\s*([0-9]+(?:\\.[0-9]+)?)\\s*(?:\"|'')$")};
	FRegexMatcher FeetInches{Imperial, Value};
	if (FeetInches.FindNext())
	{
		double Feet{}, Inches{};
		if (LexTryParseString(Feet, *FeetInches.GetCaptureGroup(1))
			&& LexTryParseString(Inches, *FeetInches.GetCaptureGroup(2)) && Inches < 12.0)
		{
			const double Cm{Feet * 30.48 + Inches * 2.54};
			if (FMath::IsFinite(Cm) && Cm > 0.0) return Cm;
		}
	}
	return {};
}

double UBuildingPipelinePreset::ResolveBuildingHeightCm(const TMap<FString, FString>& Attributes) const
{
	if (const FString* Height = Attributes.Find(TEXT("height")))
		if (const auto Cm = ParseHeightCm(*Height); Cm.IsSet()) return Cm.GetValue();
	if (const FString* Levels = Attributes.Find(TEXT("building:levels")))
	{
		const FString Value{Levels->TrimStartAndEnd()};
		const FRegexPattern Pattern{TEXT("^[0-9]+$")};
		FRegexMatcher Matcher{Pattern, Value};
		double Count{};
		if (Matcher.FindNext() && LexTryParseString(Count, *Value) && Count > 0.0)
		{
			const double Cm{Count * FloorHeightCm};
			if (FMath::IsFinite(Cm) && Cm > 0.0) return Cm;
		}
	}
	return DefaultBuildingHeightCm;
}
