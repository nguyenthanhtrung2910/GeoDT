#include "LandscapeGenerator.h"
#include "ImagePipelinePreset.h"
#include "Pipeline/ImagePipeline.h"
#include "Components/SceneComponent.h"
#include "Misc/Paths.h"
#include "Landscape.h"
#include "LandscapeInfo.h"
#include "LandscapeProxy.h"
#include "LandscapeEdit.h"
#include "LandscapeEditLayer.h"
#include "LandscapeLayerInfoObject.h"
#include "LandscapeDataAccess.h"
#include "ScopedTransaction.h"
#include "Misc/ScopeExit.h"
#include "Engine/World.h"
#include "Engine/Texture2D.h"
#include "Materials/MaterialInstanceConstant.h"
#include "UObject/UnrealType.h"
#include "Editor.h"
#include "Subsystems/EditorAssetSubsystem.h"

DEFINE_LOG_CATEGORY_STATIC(LogLandscapeGenerator, Log, All);

ALandscapeGenerator::ALandscapeGenerator()
{
	PrimaryActorTick.bCanEverTick = false;
	SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("Root")));
}

TOptional<FPipelineError> ALandscapeGenerator::BlendBoundaryHeights()
{
	check(IsInGameThread());
	if (!TargetLandscape) return {};
	if (!FMath::IsFinite(BoundaryBlendWidthCm) || BoundaryBlendWidthCm < 0.0)
		return FPipelineError{.Code = TEXT("InvalidBlendWidth"), .Message = TEXT("Boundary blend width must be finite and nonnegative.")};
	if (BoundaryBlendWidthCm == 0.0) return {};
	ALandscape* Small{SpawnedLandscape.Get()};
	if (!IsValid(Small) || !IsValid(TargetLandscape) || TargetLandscape == Small || TargetLandscape->GetWorld() != GetWorld())
		return FPipelineError{.Code = TEXT("InvalidBlendTarget"), .Message = TEXT("Boundary blending requires a different target landscape in this world.")};
	const FTransform SmallTransform{Small->LandscapeActorToWorld()}, LargeTransform{TargetLandscape->LandscapeActorToWorld()};
	const FRotator Rotation{LargeTransform.Rotator()};
	if (!FMath::IsNearlyZero(Rotation.Pitch) || !FMath::IsNearlyZero(Rotation.Roll)
		|| LargeTransform.GetScale3D().GetAbsMin() <= SMALL_NUMBER)
		return FPipelineError{.Code = TEXT("InvalidBlendTarget"), .Message = TEXT("Target must have a valid scale and no pitch or roll.")};
	TargetLandscape->ForceUpdateLayersContent();
	Small->ForceUpdateLayersContent();
	const FIntRect Rect{Small->GetBoundingRect()};
	ULandscapeInfo* LargeInfo{TargetLandscape->GetLandscapeInfo()};
	FIntRect LargeRect{};
	if (!LargeInfo || !LargeInfo->GetLandscapeExtent(LargeRect))
		return FPipelineError{.Code = TEXT("InvalidBlendTarget"), .Message = TEXT("Target landscape components must be loaded.")};
	FBox SampleBounds{ForceInit};
	for (int32 Corner = 0; Corner < 4; ++Corner)
		SampleBounds += LargeTransform.InverseTransformPosition(SmallTransform.TransformPosition(FVector{
			static_cast<double>((Corner & 1) ? Rect.Max.X : Rect.Min.X),
			static_cast<double>((Corner & 2) ? Rect.Max.Y : Rect.Min.Y), 0.0}));
	const int32 LX1{FMath::Max(LargeRect.Min.X, FMath::FloorToInt32(SampleBounds.Min.X))};
	const int32 LY1{FMath::Max(LargeRect.Min.Y, FMath::FloorToInt32(SampleBounds.Min.Y))};
	const int32 LX2{FMath::Min(LargeRect.Max.X, FMath::FloorToInt32(SampleBounds.Max.X) + 1)};
	const int32 LY2{FMath::Min(LargeRect.Max.Y, FMath::FloorToInt32(SampleBounds.Max.Y) + 1)};
	if (LX2 <= LX1 || LY2 <= LY1)
		return FPipelineError{.Code = TEXT("MissingBlendSamples"), .Message = TEXT("Replacement does not overlap loaded target heights.")};
	TMap<FIntPoint, uint16> LargeHeights{}, SmallHeights{};
	{
		// Invalid layer GUID reads the merged surface, including the target's existing edits.
		FLandscapeEditDataInterface ReadLarge{LargeInfo, FGuid{}};
		ReadLarge.GetHeightDataFast(LX1, LY1, LX2, LY2, LargeHeights);
		FLandscapeEditDataInterface ReadSmall{Small->GetLandscapeInfo(), FGuid{}};
		ReadSmall.GetHeightDataFast(Rect.Min.X, Rect.Min.Y, Rect.Max.X, Rect.Max.Y, SmallHeights);
	}
	const int32 Width{Rect.Max.X - Rect.Min.X + 1}, Height{Rect.Max.Y - Rect.Min.Y + 1};
	if (static_cast<int64>(Width) * Height > MAX_int32)
		return FPipelineError{.Code = TEXT("BlendTooLarge"), .Message = TEXT("Boundary blend raster is too large.")};
	TArray<uint16> Deltas{};
	Deltas.Init(32768, Width * Height);
	const FVector Scale{SmallTransform.GetScale3D().GetAbs()};
	for (int32 Y = Rect.Min.Y; Y <= Rect.Max.Y; ++Y)
		for (int32 X = Rect.Min.X; X <= Rect.Max.X; ++X)
		{
			const double Distance{FMath::Min(FMath::Min(X - Rect.Min.X, Rect.Max.X - X) * Scale.X,
				FMath::Min(Y - Rect.Min.Y, Rect.Max.Y - Y) * Scale.Y)};
			if (Distance >= BoundaryBlendWidthCm) continue;
			const uint16* Original{SmallHeights.Find(FIntPoint{X, Y})};
			if (!Original) return FPipelineError{.Code = TEXT("MissingBlendSamples"), .Message = TEXT("Missing replacement height samples.")};
			const FVector World{SmallTransform.TransformPosition(FVector{static_cast<double>(X), static_cast<double>(Y), LandscapeDataAccess::GetLocalHeight(*Original)})};
			const FVector P{LargeTransform.InverseTransformPosition(World)};
			if (P.X < LargeRect.Min.X || P.X > LargeRect.Max.X || P.Y < LargeRect.Min.Y || P.Y > LargeRect.Max.Y)
				return FPipelineError{.Code = TEXT("MissingBlendSamples"), .Message = TEXT("Entire replacement border must lie within the loaded target landscape.")};
			const int32 AX{FMath::Min(FMath::FloorToInt32(P.X), LargeRect.Max.X - 1)};
			const int32 AY{FMath::Min(FMath::FloorToInt32(P.Y), LargeRect.Max.Y - 1)};
			const uint16* H00{LargeHeights.Find(FIntPoint{AX, AY})};
			const uint16* H10{LargeHeights.Find(FIntPoint{AX + 1, AY})};
			const uint16* H01{LargeHeights.Find(FIntPoint{AX, AY + 1})};
			const uint16* H11{LargeHeights.Find(FIntPoint{AX + 1, AY + 1})};
			if (!H00 || !H10 || !H01 || !H11)
				return FPipelineError{.Code = TEXT("MissingBlendSamples"), .Message = TEXT("Load target components covering the replacement border before generating.")};
			const double U{P.X - AX}, V{P.Y - AY};
			// Follow the target quad's two triangles, split along (0,0) to (1,1).
			const double Encoded{U >= V ? (1.0 - U) * *H00 + (U - V) * *H10 + V * *H11
				: (1.0 - V) * *H00 + (V - U) * *H01 + U * *H11};
			const double TargetZ{LargeTransform.TransformPosition(FVector{P.X, P.Y, (Encoded - 32768.0) * LANDSCAPE_ZSCALE}).Z};
			const double T{FMath::Clamp(Distance / BoundaryBlendWidthCm, 0.0, 1.0)};
			const double Weight{1.0 - T * T * (3.0 - 2.0 * T)};
			const double Delta{(TargetZ - World.Z) * Weight / SmallTransform.GetScale3D().Z * LANDSCAPE_INV_ZSCALE};
			if (!FMath::IsFinite(Delta) || Delta < -32768.0 || Delta > 32767.0 || *Original + Delta < 0.0 || *Original + Delta > 65535.0)
				return FPipelineError{.Code = TEXT("BlendHeightOutOfRange"), .Message = TEXT("Boundary adjustment exceeds the smaller landscape's height range; increase its vertical range.")};
			Deltas[(Y - Rect.Min.Y) * Width + X - Rect.Min.X] = static_cast<uint16>(FMath::RoundToInt32(32768.0 + Delta));
		}
	const FScopedTransaction Transaction{NSLOCTEXT("LandscapeGeneration", "BlendBoundaryHeights", "Blend landscape boundary heights")};
	Small->Modify();
	const int32 LayerIndex{Small->CreateLayer(TEXT("BoundaryBlend"))};
	ULandscapeEditLayerBase* Layer{Small->GetEditLayer(LayerIndex)};
	if (!Layer) return FPipelineError{.Code = TEXT("BlendLayerFailed"), .Message = TEXT("Cannot create boundary height edit layer.")};
	Small->ForceUpdateLayersContent();
	const FGuid PreviousLayer{Small->GetEditingLayer()};
	Small->SetEditingLayer(Layer->GetGuid());
	ON_SCOPE_EXIT { Small->SetEditingLayer(PreviousLayer); };
	{
		FLandscapeEditDataInterface Edit{Small->GetLandscapeInfo(), Layer->GetGuid()};
		Edit.SetHeightData(Rect.Min.X, Rect.Min.Y, Rect.Max.X, Rect.Max.Y, Deltas.GetData(), 0, true);
		Edit.Flush();
	}
	Small->RequestLayersContentUpdateForceAll(ELandscapeLayerUpdateMode::Update_All, true);
	Small->ForceUpdateLayersContent();
	Small->MarkPackageDirty();
	return {};
}

TOptional<FPipelineError> ALandscapeGenerator::CutTargetLandscapeHole()
{
	check(IsInGameThread());
	if (!TargetLandscape) return {};
	ALandscape* Small{SpawnedLandscape.Get()};
	ULandscapeInfo* Info{IsValid(TargetLandscape) ? TargetLandscape->GetLandscapeInfo() : nullptr};
	if (!IsValid(Small) || !Info || TargetLandscape == Small || TargetLandscape->GetWorld() != GetWorld())
		return FPipelineError{.Code = TEXT("InvalidHoleTarget"), .Message = TEXT("Choose a different landscape in the current editor world as the hole target.")};
	const FRotator Rotation{TargetLandscape->GetActorRotation()};
	if (!FMath::IsNearlyZero(Rotation.Pitch) || !FMath::IsNearlyZero(Rotation.Roll))
		return FPipelineError{.Code = TEXT("InvalidHoleTarget"), .Message = TEXT("Hole target must have no pitch or roll.")};
	FIntRect TargetRect{};
	if (!Info->GetLandscapeExtent(TargetRect))
		return FPipelineError{.Code = TEXT("InvalidHoleTarget"), .Message = TEXT("Hole target has no loaded landscape components.")};
	const FIntRect SmallRect{Small->GetBoundingRect()};
	const FTransform TargetTransform{TargetLandscape->LandscapeActorToWorld()};
	const FTransform SmallTransform{Small->LandscapeActorToWorld()};
	FBox GridBounds{ForceInit};
	for (int32 Corner = 0; Corner < 4; ++Corner)
	{
		const FVector Local{static_cast<double>((Corner & 1) ? SmallRect.Max.X : SmallRect.Min.X),
			static_cast<double>((Corner & 2) ? SmallRect.Max.Y : SmallRect.Min.Y), 0.0};
		GridBounds += TargetTransform.InverseTransformPosition(SmallTransform.TransformPosition(Local));
	}
	const int32 X1{FMath::Max(TargetRect.Min.X, FMath::FloorToInt32(GridBounds.Min.X))};
	const int32 Y1{FMath::Max(TargetRect.Min.Y, FMath::FloorToInt32(GridBounds.Min.Y))};
	const int32 X2{FMath::Min(TargetRect.Max.X, FMath::CeilToInt32(GridBounds.Max.X))};
	const int32 Y2{FMath::Min(TargetRect.Max.Y, FMath::CeilToInt32(GridBounds.Max.Y))};
	const int64 Count{(static_cast<int64>(X2) - X1 + 1) * (static_cast<int64>(Y2) - Y1 + 1)};
	if (X2 <= X1 || Y2 <= Y1 || Count > MAX_int32)
		return FPipelineError{.Code = TEXT("InvalidHoleBounds"), .Message = TEXT("Generated landscape does not overlap the loaded target, or the mask is too large.")};
	TArray<uint8> Mask{};
	Mask.Init(0, static_cast<int32>(Count));
	bool bHasHole{};
	for (int32 Y = Y1; Y <= Y2; ++Y)
		for (int32 X = X1; X <= X2; ++X)
		{
			const FVector Point{SmallTransform.InverseTransformPosition(TargetTransform.TransformPosition(
				FVector{static_cast<double>(X), static_cast<double>(Y), 0.0}))};
			const bool bInside{Point.X >= SmallRect.Min.X && Point.X <= SmallRect.Max.X
				&& Point.Y >= SmallRect.Min.Y && Point.Y <= SmallRect.Max.Y};
			if (bInside) { Mask[(Y - Y1) * (X2 - X1 + 1) + X - X1] = 255; bHasHole = true; }
		}
	if (!bHasHole)
		return FPipelineError{.Code = TEXT("InvalidHoleBounds"), .Message = TEXT("Generated footprint is too small to cut a hole at the target's grid resolution.")};
	UMaterialInterface* HoleParent{LoadObject<UMaterialInterface>(nullptr,
		TEXT("/GeoSim/Materials/M_LandscapeHoleImagery.M_LandscapeHoleImagery"))};
	if (!HoleParent)
		return FPipelineError{.Code = TEXT("MissingHoleMaterial"), .Message = TEXT("Cannot load /GeoSim/Materials/M_LandscapeHoleImagery.")};
	const FScopedTransaction Transaction{NSLOCTEXT("LandscapeGeneration", "CutTargetHole", "Cut landscape visibility hole")};
	Modify();
	TargetLandscape->Modify();
	RemoveTargetLandscapeHole();
	HoleLandscape = TargetLandscape;
	PreviousTargetHoleMaterial = TargetLandscape->LandscapeHoleMaterial;
	// This instance belongs to the generator and is serialized with the level.
	TargetHoleMaterial = NewObject<UMaterialInstanceConstant>(this, NAME_None, RF_Transactional);
	TargetHoleMaterial->SetParentEditorOnly(HoleParent);
	if (UMaterialInterface* Source = TargetLandscape->LandscapeMaterial)
		TargetHoleMaterial->CopyMaterialUniformParametersEditorOnly(Source, false);
	TargetHoleMaterial->PostEditChange();
	TargetLandscape->LandscapeHoleMaterial = TargetHoleMaterial;
	FPropertyChangedEvent MaterialChanged{FindFProperty<FProperty>(ALandscapeProxy::StaticClass(),
		GET_MEMBER_NAME_CHECKED(ALandscapeProxy, LandscapeHoleMaterial))};
	TargetLandscape->PostEditChangeProperty(MaterialChanged);
	const int32 LayerIndex{TargetLandscape->CreateLayer(MakeUniqueObjectName(this, ALandscapeGenerator::StaticClass(), TEXT("GeneratedLandscapeHole")))};
	ULandscapeEditLayerBase* Layer{TargetLandscape->GetEditLayer(LayerIndex)};
	if (!Layer)
	{
		RemoveTargetLandscapeHole();
		return FPipelineError{.Code = TEXT("HoleLayerFailed"), .Message = TEXT("Cannot create a visibility edit layer on the target landscape.")};
	}
	HoleLandscape = TargetLandscape;
	HoleLayerGuid = Layer->GetGuid();
	TargetLandscape->ForceUpdateLayersContent();
	if (!TargetLandscape->HasTargetLayer(ALandscapeProxy::VisibilityLayer))
		TargetLandscape->AddTargetLayer(ALandscapeProxy::VisibilityLayer->GetLayerName(),
			FLandscapeTargetLayerSettings{ALandscapeProxy::VisibilityLayer});
	if (!Info->Layers.ContainsByPredicate([](const FLandscapeInfoLayerSettings& Settings)
		{ return Settings.LayerInfoObj == ALandscapeProxy::VisibilityLayer; }))
	{
		Info->Modify();
		Info->Layers.Add(FLandscapeInfoLayerSettings{ALandscapeProxy::VisibilityLayer, TargetLandscape});
	}
	bool bStored{};
	{
		const FGuid PreviousLayer{TargetLandscape->GetEditingLayer()};
		TargetLandscape->SetEditingLayer(HoleLayerGuid);
		ON_SCOPE_EXIT { TargetLandscape->SetEditingLayer(PreviousLayer); };
		FLandscapeEditDataInterface Edit{Info, HoleLayerGuid};
		Edit.SetAlphaData(ALandscapeProxy::VisibilityLayer, X1, Y1, X2, Y2, Mask.GetData(), 0,
			ELandscapeLayerPaintingRestriction::None);
		Edit.Flush();
		TArray<uint8> Stored{};
		Stored.Init(0, Mask.Num());
		Edit.GetWeightDataFast(ALandscapeProxy::VisibilityLayer, X1, Y1, X2, Y2, Stored.GetData(), 0);
		bStored = Stored == Mask;
	}
	if (!bStored)
	{
		RemoveTargetLandscapeHole();
		return FPipelineError{.Code = TEXT("VisibilityHoleFailed"),
			.Message = TEXT("Target did not retain the visibility mask. Set up a Landscape visibility/hole material, then regenerate.")};
	}
	TargetLandscape->RequestLayersContentUpdateForceAll(ELandscapeLayerUpdateMode::Update_All, true);
	TargetLandscape->MarkPackageDirty();
	return {};
}

void ALandscapeGenerator::RemoveTargetLandscapeHole()
{
	if (ALandscape* Landscape = HoleLandscape.Get())
	{
		Landscape->Modify();
		const int32 Index{HoleLayerGuid.IsValid() ? Landscape->GetLayerIndex(HoleLayerGuid) : INDEX_NONE};
		if (Index != INDEX_NONE) Landscape->DeleteLayer(Index);
		if (TargetHoleMaterial && Landscape->LandscapeHoleMaterial == TargetHoleMaterial)
		{
			Landscape->LandscapeHoleMaterial = PreviousTargetHoleMaterial;
			FPropertyChangedEvent Changed{FindFProperty<FProperty>(ALandscapeProxy::StaticClass(),
				GET_MEMBER_NAME_CHECKED(ALandscapeProxy, LandscapeHoleMaterial))};
			Landscape->PostEditChangeProperty(Changed);
		}
		Landscape->RequestLayersContentUpdateForceAll(ELandscapeLayerUpdateMode::Update_All, true);
		Landscape->MarkPackageDirty();
	}
	HoleLandscape.Reset();
	HoleLayerGuid.Invalidate();
	TargetHoleMaterial = nullptr;
	PreviousTargetHoleMaterial = nullptr;
}

void ALandscapeGenerator::GenerateLandscape()
{
	check(IsInGameThread());
	if (bIsRunning)
		return;
	if (!FMath::IsFinite(BoundaryBlendWidthCm) || BoundaryBlendWidthCm < 0.0)
	{
		Status = TEXT("Boundary blend width must be finite and nonnegative.");
		return;
	}
	if (TargetLandscape && TargetLandscape == SpawnedLandscape.Get())
	{
		Status = TEXT("Target Landscape must be an existing landscape separate from this generator's result.");
		return;
	}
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
    // Validate/configure first so invalid settings cannot remove the previous result.
    if (!DeleteGeneratedContent()) return;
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
    if (bDeleteGeneratedWhenFinished)
    {
        bDeleteGeneratedWhenFinished = false;
        DeleteGeneratedLandscape();
        return;
    }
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

void ALandscapeGenerator::DeleteGeneratedLandscape()
{
    check(IsInGameThread());
    if (bIsRunning)
    {
        bDeleteGeneratedWhenFinished = true;
        CancelDownload();
        Status = TEXT("Cancelling generation before deleting generated Landscape and assets");
        return;
    }
    DeleteGeneratedContent();
}

bool ALandscapeGenerator::DeleteGeneratedContent()
{
    check(IsInGameThread());
    UWorld* World = GetWorld();
    auto* Assets = GEditor ? GEditor->GetEditorSubsystem<UEditorAssetSubsystem>() : nullptr;
    if (!World || World->WorldType != EWorldType::Editor || !Assets)
    {
        Status = TEXT("Deleting generated content requires an editor world");
        return false;
    }
    Modify();

    if (ALandscape* Landscape = SpawnedLandscape.Get())
    {
        // Recover references for Landscapes saved before the generator retained its assets.
        if (!ImageryMaterial)
        {
            auto* Instance = Cast<UMaterialInstanceConstant>(Landscape->LandscapeMaterial);
            if (Instance && Instance->GetPathName().StartsWith(TEXT("/Game/GeoSim/Generated/")))
                ImageryMaterial = Instance;
        }
        if (!ImportedImagery && ImageryMaterial)
        {
            UTexture* Texture{};
            if (ImageryMaterial->GetTextureParameterValue(FMaterialParameterInfo{TEXT("Imagery")}, Texture)
                && Texture && Texture->GetPathName().StartsWith(TEXT("/Game/GeoSim/Generated/")))
                ImportedImagery = Cast<UTexture2D>(Texture);
        }
        // Gather first: destroying a proxy changes the LandscapeInfo collection.
        TArray<ALandscapeProxy*> Proxies{};
        if (ULandscapeInfo* Info = Landscape->GetLandscapeInfo())
            Info->ForEachLandscapeProxy([&Proxies, Landscape](ALandscapeProxy* Proxy)
            {
                if (Proxy && Proxy != Landscape) Proxies.Add(Proxy);
                return true;
            });
        for (ALandscapeProxy* Proxy : Proxies)
        {
            if (!World->EditorDestroyActor(Proxy, true))
            {
                Status = TEXT("Cannot delete a generated Landscape proxy; retry deletion");
                return false;
            }
        }
        if (!World->EditorDestroyActor(Landscape, true))
        {
            Status = TEXT("Cannot delete the generated Landscape; retry deletion");
            return false;
        }
    }
    SpawnedLandscape.Reset();
	RemoveTargetLandscapeHole();

    // Drop this generator's references before asking the editor to delete the assets.
    if (UMaterialInstanceConstant* Instance = ImageryMaterial.Get())
    {
        ImageryMaterial = nullptr;
        if (!Assets->DeleteLoadedAsset(Instance))
        {
            if (IsValid(Instance)) ImageryMaterial = Instance;
            Status = TEXT("Landscape deleted; cannot delete the generated Material Instance");
            return false;
        }
    }
    if (UTexture2D* Texture = ImportedImagery.Get())
    {
        ImportedImagery = nullptr;
        if (!Assets->DeleteLoadedAsset(Texture))
        {
            if (IsValid(Texture)) ImportedImagery = Texture;
            Status = TEXT("Landscape deleted; cannot delete the generated texture");
            return false;
        }
    }
    Resolution = HeightmapResolution = ImageryResolution = FIntPoint{};
    MinElevationMeters = MaxElevationMeters = 0;
    SavedFilePath.Empty();
    ImagerySavedFilePath.Empty();
    LandscapeCRS.Empty();
    GeographicOrigin = FVector2D{};
    GeographicToLandscape = FTransform::Identity;
    Progress = 0;
    Status = TEXT("Deleted generated Landscape and assets");
    return true;
}
