#include "LandscapeGenerator.h"
#include "AssetToolsModule.h"
#include "IAssetTools.h"
#include "AssetImportTask.h"
#include "Factories/TextureFactory.h"
#include "Factories/MaterialInstanceConstantFactoryNew.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Engine/Texture2D.h"
#include "Landscape.h"
#include "Editor.h"
#include "Subsystems/EditorAssetSubsystem.h"
#include "Misc/Paths.h"
#include "ScopedTransaction.h"
#include "UObject/UnrealType.h"

TOptional<FImagePipelineError> ALandscapeGenerator::ApplyImageryMaterial(
	const FImageryResult& Image, const FIntPoint& HeightmapSize, const FIntPoint& LandscapeSize)
{
	check(IsInGameThread());
	ALandscape* Landscape = SpawnedLandscape.Get();
	if (!Landscape || !GEditor || !FPaths::FileExists(Image.FilePath))
		return FImagePipelineError{
			.Code = TEXT("InvalidImageryImport"),
			.Message = TEXT("Applying imagery requires a generated Landscape and a saved image.")
		};
	auto* Parent = LoadObject<UMaterialInterface>(nullptr, TEXT("/GeoSim/M_LandscapeImagery.M_LandscapeImagery"));
	if (!Parent)
		return FImagePipelineError{
			.Code = TEXT("MissingImageryMaterial"), .Message = TEXT("Cannot load /GeoSim/M_LandscapeImagery.")
		};
	const FMaterialParameterInfo TextureParameter{TEXT("Imagery")};
	const FMaterialParameterInfo HeightParameter{TEXT("Heightmap Resolution")};
	const FMaterialParameterInfo LandscapeParameter{TEXT("Landscape Resolution")};
	TArray<FMaterialParameterInfo> Textures{};
	TArray<FGuid> TextureIds{};
	Parent->GetAllTextureParameterInfo(Textures, TextureIds);
	FLinearColor HeightValue{}, LandscapeValue{};
	if (!Textures.Contains(TextureParameter) || !Parent->GetVectorParameterValue(HeightParameter, HeightValue)
		|| !Parent->GetVectorParameterValue(LandscapeParameter, LandscapeValue))
		return FImagePipelineError{
			.Code = TEXT("MissingImageryParameters"),
			.Message = TEXT("Material needs Imagery, Heightmap Resolution and Landscape Resolution parameters.")
		};
	// Only R/B are changed; preserve the parent's other channels.
	HeightValue.R = HeightmapSize.X;
	HeightValue.G = HeightmapSize.Y;
	LandscapeValue.R = LandscapeSize.X;
	LandscapeValue.G = LandscapeSize.Y;
	IAssetTools& AssetTools = FModuleManager::LoadModuleChecked<FAssetToolsModule>(TEXT("AssetTools")).Get();
	FString TexturePackage{}, TextureName{};
	AssetTools.CreateUniqueAssetName(
		TEXT("/Game/GeoSim/Generated/T_LandscapeImagery"), TEXT(""), TexturePackage, TextureName);
	auto* Import = NewObject<UAssetImportTask>();
	Import->Filename = Image.FilePath;
	Import->DestinationPath = FPaths::GetPath(TexturePackage);
	Import->DestinationName = TextureName;
	Import->bAutomated = true;
	Import->bReplaceExisting = false;
	Import->bAsync = false;
	Import->bSave = false;
	Import->Factory = NewObject<UTextureFactory>();
	AssetTools.ImportAssetTasks({Import});
	UTexture2D* Texture{};
	for (UObject* Object : Import->GetObjects()) if ((Texture = Cast<UTexture2D>(Object))) break;
	if (!Texture)
		return FImagePipelineError{
			.Code = TEXT("ImageryImportFailed"), .Message = TEXT("Cannot import the saved imagery as a Texture2D.")
		};
	Texture->Modify();
	Texture->SRGB = true;
	Texture->CompressionSettings = TC_Default;
	Texture->AddressX = TA_Clamp;
	Texture->AddressY = TA_Clamp;
	Texture->PostEditChange();
	FString MaterialPackage{}, MaterialName{};
	AssetTools.CreateUniqueAssetName(
		TEXT("/Game/GeoSim/Generated/MI_LandscapeImagery"), TEXT(""), MaterialPackage, MaterialName);
	auto* Factory = NewObject<UMaterialInstanceConstantFactoryNew>();
	Factory->InitialParent = Parent;
	auto* Instance = Cast<UMaterialInstanceConstant>(AssetTools.CreateAsset(
		MaterialName, FPaths::GetPath(MaterialPackage),
		UMaterialInstanceConstant::StaticClass(), Factory));
	if (!Instance)
		return FImagePipelineError{
			.Code = TEXT("ImageryInstanceFailed"),
			.Message = TEXT("Cannot create a Landscape imagery Material Instance.")
		};
	Instance->SetTextureParameterValueEditorOnly(TextureParameter, Texture);
	Instance->SetVectorParameterValueEditorOnly(HeightParameter, HeightValue);
	Instance->SetVectorParameterValueEditorOnly(LandscapeParameter, LandscapeValue);
	Instance->PostEditChange();
	if (auto* Assets = GEditor->GetEditorSubsystem<UEditorAssetSubsystem>(); !Assets || !Assets->
		SaveLoadedAsset(Texture, false) || !Assets->SaveLoadedAsset(Instance, false))
		return FImagePipelineError{
			.Code = TEXT("ImageryAssetSaveFailed"),
			.Message = TEXT("Cannot save the generated texture or Material Instance.")
		};
	const FScopedTransaction Transaction(NSLOCTEXT("TerrainDownloader", "ApplyImagery", "Apply Landscape imagery"));
	Landscape->Modify();
	Landscape->LandscapeMaterial = Instance;
	FPropertyChangedEvent Changed{
		FindFProperty<FProperty>(ALandscape::StaticClass(), GET_MEMBER_NAME_CHECKED(ALandscape, LandscapeMaterial))
	};
	Landscape->PostEditChangeProperty(Changed);
	Landscape->MarkPackageDirty();
	ImportedImagery = Texture;
	ImageryMaterial = Instance;
	return {};
}
