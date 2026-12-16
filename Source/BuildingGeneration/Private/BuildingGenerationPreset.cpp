#include "BuildingGenerationPreset.h"

#include "Building.h"
#include "WallComponent.h"
#include "Engine/StaticMesh.h"

bool UBuildingGenerationPreset::HasModularWalls() const
{
	return !WallLayers.IsEmpty();
}

void UBuildingGenerationPreset::ConfigureWallLayers(ABuilding& Building) const
{
	Building.BuildingHeightCm = 0.0;
	if (WallLayers.IsEmpty())
	{
		Building.ResizeWallLayers(0);
		return;
	}

	TArray<UWallGenerationPreset*> Presets{};
	double TotalHeight{};
	for (const FBuildingWallLayerPreset& Entry : WallLayers)
	{
		UWallGenerationPreset* LayerPreset{Entry.InlinePreset ? Entry.InlinePreset.Get() : Entry.Preset.Get()};
		if (!IsValid(LayerPreset))
		{
			Building.ResizeWallLayers(0);
			return;
		}
		const FWallGenerationSettings& Settings{LayerPreset->Settings};
		UStaticMesh* ReferenceMesh{Settings.WallMeshes.IsEmpty() ? Settings.WallMesh.Get() : Settings.WallMeshes[0].Get()};
		if (!IsValid(ReferenceMesh))
		{
			Building.ResizeWallLayers(0);
			return;
		}
		const double FloorHeight{Settings.WallHeightCm == 0.0
			? ReferenceMesh->GetBoundingBox().GetSize().Z : Settings.WallHeightCm};
		const double Height{FloorHeight * Settings.NumFloors};
		if (Settings.NumFloors < 1 || !FMath::IsFinite(Height) || Height <= 0.0)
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
		// Zero disables the legacy imported-height override: use the preset's floor height.
		Layer.SetImportedPreset(*Presets[Index], IsValid(WallLayers[Index].InlinePreset), 0.0);
	}
}

