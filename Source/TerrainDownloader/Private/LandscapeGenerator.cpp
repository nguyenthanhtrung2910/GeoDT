#include "LandscapeGenerator.h"
#include "ImagePipelinePreset.h"
#include "Pipeline/ImagePipeline.h"
#include "Components/SceneComponent.h"
#include "Misc/Paths.h"

DEFINE_LOG_CATEGORY_STATIC(LogLandscapeGenerator, Log, All);

ALandscapeGenerator::ALandscapeGenerator()
{
	PrimaryActorTick.bCanEverTick = false;
	SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("Root")));
}

void ALandscapeGenerator::GenerateLandscape()
{
	check(IsInGameThread());
	if (bIsRunning)
		return;
    if (!HeightmapPreset || HeightmapPreset->OutputType != EImagePipelineOutputType::Heightmap)
    {
        Status = TEXT("Assign a preset with Heightmap output.");
        return;
    }
    if (ImageryPreset && ImageryPreset->OutputType != EImagePipelineOutputType::Imagery)
    {
        Status = TEXT("The optional imagery preset must use Imagery output.");
        return;
    }
    const auto IsValidPreset = [](const UImagePipelinePreset& Settings)
    {
        return Settings.GetBounds().IsValid() && !Settings.TileUrlTemplate.IsEmpty()
            && (!(Settings.bSavePNGToFile || Settings.OutputType == EImagePipelineOutputType::Imagery) || !Settings.OutputFilePath.IsEmpty())
            && Settings.ZoomLevel >= 0 && Settings.ZoomLevel <= 30 && Settings.MaxConcurrentRequests > 0
            && Settings.MaxRetries >= 0 && FMath::IsFinite(Settings.TimeoutSeconds) && Settings.TimeoutSeconds > 0
            && Settings.MaxDownloadedMiB > 0;
    };
    if (!IsValidPreset(*HeightmapPreset) || (ImageryPreset && !IsValidPreset(*ImageryPreset)))
    {
        Status = TEXT("Invalid pipeline preset: check bounds, URL, output path and download limits.");
        return;
    }
	const bool bSave = HeightmapPreset->bSavePNGToFile;
	const auto HeightPipeline = MakeShared<FImagePipeline, ESPMode::ThreadSafe>();
	if (auto Error = HeightPipeline->Configure(*HeightmapPreset); Error.IsSet())
    {
        FinishRun(EPipelineResultStatus::Failure, &Error.GetValue());
        return;
    }
	const FString HeightPath = FPaths::IsRelative(HeightmapPreset->OutputFilePath)
		                           ? FPaths::ConvertRelativePathToFull(
			                           FPaths::ProjectSavedDir() / HeightmapPreset->OutputFilePath)
		                           : HeightmapPreset->OutputFilePath;
	TSharedPtr<FImagePipeline, ESPMode::ThreadSafe> ImagePipeline;
	if (ImageryPreset)
	{
		ImagePipeline = MakeShared<FImagePipeline, ESPMode::ThreadSafe>();
		if (auto Error = ImagePipeline->Configure(*ImageryPreset); Error.IsSet())
        {
            FinishRun(EPipelineResultStatus::Failure, &Error.GetValue());
            return;
        }
	}
	const int32 StageCount = ImagePipeline ? 15 : 8;
	const bool bTrim = bTrimLandscapePadding;
	bIsRunning = true;
	Progress = 0;
	Status = TEXT("Preparing heightmap");
	Resolution = ImageryResolution = HeightmapResolution = FIntPoint{};
	ImportedImagery = nullptr;
	ImageryMaterial = nullptr;
	SavedFilePath.Empty();
	ImagerySavedFilePath.Empty();
	MinElevationMeters = MaxElevationMeters = 0;
	ActiveCancellation.Emplace();
	const auto Cancellation = ActiveCancellation->GetToken();
	const TWeakObjectPtr<ALandscapeGenerator> WeakThis{this};
	const auto OnProgress = FProgressCallback::CreateLambda(
		[WeakThis](const double Fraction, const FString& Message)
		{
			if (auto* Actor = WeakThis.Get(); Actor && Actor->bIsRunning && !Actor->IsActorBeingDestroyed())
			{
				Actor->Progress = Fraction;
				Actor->Status = Message;
			}
		});
	const auto HeightProgress = FProgressCallback::CreateLambda(
		[OnProgress, StageCount](const double Fraction, const FString& Message)
		{
			OnProgress.ExecuteIfBound(Fraction * 7.0 / StageCount, Message);
		});
	HeightPipeline->AsyncRun({.Cancellation = Cancellation, .Progress = FStageProgressReporter{HeightProgress, 0, 1}},
	                         [WeakThis, Cancellation, bTrim, bSave, HeightPath, StageCount, OnProgress, ImagePipeline,
		                         HeightPipeline](
		                         const FImagePipeline::FResult& Result)
	                         {
		                         check(IsInGameThread());
		                         auto* Actor = WeakThis.Get();
		                         if (!Actor || Actor->IsActorBeingDestroyed()) return;
		                         if (Result.GetStatus() != EPipelineResultStatus::Success)
		                         {
			                         Actor->FinishRun(Result.GetStatus(),
			                                          Result.GetStatus() == EPipelineResultStatus::Failure
				                                          ? &Result.GetError()
				                                          : nullptr);
			                         return;
		                         }
		                         const auto Heightmap = MoveTemp(HeightPipeline->Heightmap.GetValue());
		                         HeightPipeline->Heightmap.Reset();
		                         if (Cancellation.IsCancellationRequested())
		                         {
			                         Actor->FinishRun(EPipelineResultStatus::Cancelled);
			                         return;
		                         }
		                         if (auto Error = Actor->SpawnLandscape(Heightmap, bTrim); Error.IsSet())
		                         {
			                         Actor->FinishRun(EPipelineResultStatus::Failure, &Error.GetValue());
			                         return;
		                         }
		                         OnProgress.ExecuteIfBound(8.0 / StageCount,
		                                                   TEXT("Created Landscape from height samples"));
		                         if (bSave) Actor->SavedFilePath = HeightPath;
		                         Actor->Status = TEXT("Created Landscape");
		                         if (!ImagePipeline)
		                         {
			                         Actor->FinishRun(EPipelineResultStatus::Success);
			                         return;
		                         }
		                         Actor->Status = TEXT("Created Landscape; downloading imagery");
		                         const auto ImageProgress = FProgressCallback::CreateLambda(
			                         [OnProgress](const double Fraction, const FString& Message)
			                         {
				                         OnProgress.ExecuteIfBound((8.0 + Fraction * 7.0) / 15.0, Message);
			                         });
		                         ImagePipeline->AsyncRun({
			                                                 .Cancellation = Cancellation,
			                                                 .Progress = FStageProgressReporter{ImageProgress, 0, 1}
		                                                 },
		                                                 [WeakThis, ImagePipeline, HeightmapSize = Heightmap.Resolution, LandscapeSize = Actor->Resolution](
			                                                 const FImagePipeline::FResult& ImageResult)
		                                                 {
			                                                 check(IsInGameThread());
			                                                 auto* Generator = WeakThis.Get();
			                                                 if (!Generator || Generator->IsActorBeingDestroyed())
				                                                 return;
			                                                 if (ImageResult.GetStatus() ==
				                                                 EPipelineResultStatus::Success)
			                                                 {
				                                                 const auto Image = MoveTemp(
					                                                 ImagePipeline->Imagery.GetValue());
				                                                 ImagePipeline->Imagery.Reset();
				                                                 Generator->ImageryResolution = Image.Resolution;
				                                                 Generator->ImagerySavedFilePath = Image.FilePath;
				                                                 Generator->Status = TEXT(
					                                                 "Importing imagery and creating Landscape material");
				                                                 if (auto Error = Generator->ApplyImageryMaterial(
					                                                 Image, HeightmapSize,
					                                                 LandscapeSize); Error.IsSet())
				                                                 {
					                                                 Generator->FinishRun(
						                                                 EPipelineResultStatus::Failure,
						                                                 &Error.GetValue());
					                                                 return;
				                                                 }

				                                                 Generator->Status = TEXT(
					                                                 "Created Landscape and applied imagery material");
			                                                 }
			                                                 Generator->FinishRun(
				                                                 ImageResult.GetStatus(),
				                                                 ImageResult.GetStatus() ==
				                                                 EPipelineResultStatus::Failure
					                                                 ? &ImageResult.GetError()
					                                                 : nullptr);
		                                                 });
	                         });
}

void ALandscapeGenerator::FinishRun(const EPipelineResultStatus ResultStatus, const FPipelineError* Error)
{
	ActiveCancellation.Reset();
	bIsRunning = false;
	if (ResultStatus == EPipelineResultStatus::Success) Progress = 1;
	else if (ResultStatus == EPipelineResultStatus::Cancelled) Status = TEXT("Cancelled");
	else if (Error)
	{
		Status = Error->Code.ToString() + TEXT(": ") + Error->Message;
		UE_LOG(LogLandscapeGenerator, Error, TEXT("%s"), *Status);
	}
}

void ALandscapeGenerator::CancelDownload()
{
	if (ActiveCancellation.IsSet())
	{
		ActiveCancellation->Cancel();
		Status = TEXT("Cancelling generation");
	}
}

void ALandscapeGenerator::Destroyed()
{
	CancelDownload();
	Super::Destroyed();
}

void ALandscapeGenerator::BeginDestroy()
{
	if (ActiveCancellation.IsSet()) ActiveCancellation->Cancel();
	Super::BeginDestroy();
}
