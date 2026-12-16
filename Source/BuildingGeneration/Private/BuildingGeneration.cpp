#include "BuildingGeneration.h"

#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "IDetailCustomization.h"
#include "PropertyEditorModule.h"
#include "Wall.h"
#include "WallComponent.h"

class FWallDetails final : public IDetailCustomization
{
public:
	void CustomizeDetails(IDetailLayoutBuilder& DetailBuilder) override
	{
		DetailBuilder.EditCategory(TEXT("Wall"), FText::GetEmpty(), ECategoryPriority::Variable).SetSortOrder(-1);
	}
};

void FBuildingGenerationModule::StartupModule()
{
	// Build dependencies alone do not guarantee module startup order.
	FModuleManager::LoadModuleChecked<IModuleInterface>("GDALBridge");

	FPropertyEditorModule& PropertyEditor{FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor")};
	const FOnGetDetailCustomizationInstance CustomizeWall{
		FOnGetDetailCustomizationInstance::CreateLambda([]() -> TSharedRef<IDetailCustomization>
		{
			return MakeShared<FWallDetails>();
		})
	};
	PropertyEditor.RegisterCustomClassLayout(AWall::StaticClass()->GetFName(), CustomizeWall);
	PropertyEditor.RegisterCustomClassLayout(UWallComponent::StaticClass()->GetFName(), CustomizeWall);
	PropertyEditor.NotifyCustomizationModuleChanged();
}

void FBuildingGenerationModule::ShutdownModule()
{
	if (FPropertyEditorModule* PropertyEditor{FModuleManager::GetModulePtr<FPropertyEditorModule>("PropertyEditor")})
	{
		PropertyEditor->UnregisterCustomClassLayout(AWall::StaticClass()->GetFName());
		PropertyEditor->UnregisterCustomClassLayout(UWallComponent::StaticClass()->GetFName());
	}
}

IMPLEMENT_MODULE(FBuildingGenerationModule, BuildingGeneration)
