#pragma once

#include "Modules/ModuleManager.h"

class ROADGENERATION_API FRoadGenerationModule : public IModuleInterface
{
public:
    virtual void StartupModule() override;
};
