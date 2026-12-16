#include "BuildingPipelinePreset.h"
#include "Internationalization/Regex.h"
#include "WallComponent.h"

void UBuildingPipelinePreset::ConfigureWallLayer(UWallComponent& Layer, double BuildingHeightCm) const
{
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
