#include "BuildingPipeline.h"
#include "BuildingPipelinePreset.h"
#include "Misc/Paths.h"

TOptional<FPipelineError> FBuildingPipeline::Configure(const UDataAsset& Preset)
{
	const UBuildingPipelinePreset* Settings{Cast<UBuildingPipelinePreset>(&Preset)};
	if (!Settings)
		return FPipelineError{.Code = TEXT("InvalidPreset"), .Message = TEXT("A BuildingPipelinePreset is required.")};
	ClosePreparedDataset();
	Output.Reset();
	Params = FBuildingImportParams{
		.FilePath = Settings->OSMFile.FilePath.IsEmpty() ? FString{} : FPaths::ConvertRelativePathToFull(FPaths::ProjectDir(), Settings->OSMFile.FilePath),
		.LayerName = Settings->LayerName, .AttributeFilter = Settings->AttributeFilter,
		.TargetCRS = Settings->TargetCRS, .Origin = Settings->Origin,
		.bInvertY = Settings->bInvertY, .ElevationCm = Settings->ElevationCm};
	return {};
}

