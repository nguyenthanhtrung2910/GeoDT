#include "WallGenerationPreset.h"

void UWallGenerationPreset::PostLoad()
{
	Super::PostLoad();
	if (Settings.WallMeshes.IsEmpty())
	{
		if (Settings.WallMesh) Settings.WallMeshes.Add(Settings.WallMesh);
		for (const auto& Mesh : Settings.WallMeshVariants)
			if (Mesh) Settings.WallMeshes.AddUnique(Mesh);
	}
	Settings.WallMeshVariants.Reset();
	Settings.WallMesh = Settings.WallMeshes.IsEmpty() ? nullptr : Settings.WallMeshes[0];
}

#if WITH_EDITOR
void UWallGenerationPreset::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Settings.WallMesh = Settings.WallMeshes.IsEmpty() ? nullptr : Settings.WallMeshes[0];
	Super::PostEditChangeProperty(PropertyChangedEvent);
}
#endif
