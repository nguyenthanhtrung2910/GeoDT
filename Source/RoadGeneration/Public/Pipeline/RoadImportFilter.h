#pragma once

#include "CoreMinimal.h"

ROADGENERATION_API FString GroundRoadHighwayPattern();
ROADGENERATION_API bool IsGroundRoad(const TMap<FString, FString>& Attributes);
ROADGENERATION_API bool IsActiveRoadStructureTag(const FString& Value);
