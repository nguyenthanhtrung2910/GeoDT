#include "BuildingGenerationPreset.h"

#include "Building.h"
#include "WallComponent.h"
#include "Engine/StaticMesh.h"

bool UBuildingGenerationPreset::HasModularWalls() const
{
	return !WallLayers.IsEmpty();
}

UWallGenerationPreset* UBuildingGenerationPreset::GetWallPreset(const int32 Index) const
{
	if (!WallLayers.IsValidIndex(Index)) return nullptr;
	const auto& [Preset, InlinePreset]{WallLayers[Index]};
	return IsValid(InlinePreset) ? InlinePreset.Get() : Preset.Get();
}

double UBuildingGenerationPreset::GetWallFloorHeightCm(int32 Index) const
{
	const UWallGenerationPreset* Preset{GetWallPreset(Index)};
	if (!IsValid(Preset)) return 0.0;
	const FWallGenerationSettings& Settings{Preset->Settings};
	const UStaticMesh* Mesh{Settings.WallMeshes.IsEmpty() ? Settings.WallMesh.Get() : Settings.WallMeshes[0].Get()};
	if (!IsValid(Mesh)) return 0.0;
	return Settings.WallHeightCm == 0.0 ? Mesh->GetBoundingBox().GetSize().Z : Settings.WallHeightCm;
}

void UBuildingGenerationPreset::ConfigureWallLayers(ABuilding& Building) const
{
	if (WallLayers.IsEmpty())
	{
		Building.ResizeWallLayers(0);
		return;
	}
	Building.BuildingHeightCm = 0.0;

	TArray<UWallGenerationPreset*> Presets{};
	double TotalHeight{};
	for (int32 Index = 0; Index < WallLayers.Num(); ++Index)
	{
		UWallGenerationPreset* LayerPreset{GetWallPreset(Index)};
		if (!IsValid(LayerPreset))
		{
			Building.ResizeWallLayers(0);
			return;
		}
		const int32 FloorCount{
			Index == Building.ImportedWallPresetIndex ? Building.ImportedNumFloors : LayerPreset->Settings.NumFloors
		};
		const double Height{GetWallFloorHeightCm(Index) * FloorCount};
		if (FloorCount < 1 || !FMath::IsFinite(Height) || Height <= 0.0)
		{
			Building.ResizeWallLayers(0);
			return;
		}
		Presets.Add(LayerPreset);
		TotalHeight += Height;
	}
	if (!FMath::IsFinite(TotalHeight))
	{
		Building.ResizeWallLayers(0);
		return;
	}

	Building.ResizeWallLayers(Presets.Num());
	Building.BuildingHeightCm = TotalHeight;
	for (int32 Index = 0; Index < Presets.Num(); ++Index)
	{
		UWallComponent& Layer{*Building.WallLayers[Index]};
		const int32 FloorOverride{Index == Building.ImportedWallPresetIndex ? Building.ImportedNumFloors : 0};
		// Keep the preset's floor height. Apply the imported floor count only to the selected layer.
		Layer.SetImportedPreset(*Presets[Index], IsValid(WallLayers[Index].InlinePreset), 0.0, FloorOverride);
	}
}
