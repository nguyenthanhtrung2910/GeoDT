#include "BuildingGeneration.h"

#include "Building.h"
#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "IDetailCustomization.h"
#include "PropertyEditorModule.h"
#include "Wall.h"
#include "WallComponent.h"

class FPrioritizedCategoryDetails final : public IDetailCustomization
{
public:
	explicit FPrioritizedCategoryDetails(FName InCategory) : Category{InCategory}
	{
	}

	virtual void CustomizeDetails(IDetailLayoutBuilder& DetailBuilder) override
	{
		DetailBuilder.EditCategory(Category, FText::GetEmpty(), ECategoryPriority::Variable).SetSortOrder(-1);
	}

private:
	FName Category;
};

void FBuildingGenerationModule::StartupModule()
{
	// Build dependencies alone do not guarantee module startup order.
	FModuleManager::LoadModuleChecked<IModuleInterface>("GDALBridge");

	FPropertyEditorModule& PropertyEditor{FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor")};
	const FOnGetDetailCustomizationInstance CustomizeWall{
		FOnGetDetailCustomizationInstance::CreateLambda([]() -> TSharedRef<IDetailCustomization>
		{
			return MakeShared<FPrioritizedCategoryDetails>(FName{TEXT("Wall")});
		})
	};
	PropertyEditor.RegisterCustomClassLayout(AWall::StaticClass()->GetFName(), CustomizeWall);
	PropertyEditor.RegisterCustomClassLayout(UWallComponent::StaticClass()->GetFName(), CustomizeWall);
	PropertyEditor.RegisterCustomClassLayout(ABuilding::StaticClass()->GetFName(),
	                                         FOnGetDetailCustomizationInstance::CreateLambda(
		                                         []() -> TSharedRef<IDetailCustomization>
		                                         {
			                                         return MakeShared<FPrioritizedCategoryDetails>(FName{
				                                         TEXT("Building")
			                                         });
		                                         }));
	PropertyEditor.NotifyCustomizationModuleChanged();
}

void FBuildingGenerationModule::ShutdownModule()
{
	if (FPropertyEditorModule* PropertyEditor{FModuleManager::GetModulePtr<FPropertyEditorModule>("PropertyEditor")})
	{
		PropertyEditor->UnregisterCustomClassLayout(AWall::StaticClass()->GetFName());
		PropertyEditor->UnregisterCustomClassLayout(UWallComponent::StaticClass()->GetFName());
		PropertyEditor->UnregisterCustomClassLayout(ABuilding::StaticClass()->GetFName());
	}
}

IMPLEMENT_MODULE(FBuildingGenerationModule, BuildingGeneration)
