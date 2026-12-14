#include "Pipeline/RoadImportFilter.h"
#include "Internationalization/Regex.h"

FString GroundRoadHighwayPattern()
{
	return TEXT(
		"^(motorway|motorway_link|trunk|trunk_link|primary|primary_link|secondary|secondary_link|tertiary|tertiary_link|unclassified|residential|living_street|service|track|road)$");
}

bool IsActiveRoadStructureTag(const FString& Value)
{
	const FString Normalized{Value.TrimStartAndEnd().ToLower()};
	return !Normalized.IsEmpty() && Normalized != TEXT("no") && Normalized != TEXT("false") && Normalized != TEXT("0");
}

bool IsGroundRoad(const TMap<FString, FString>& Attributes)
{
	const FRegexPattern Pattern{GroundRoadHighwayPattern()};
	const FString Class{Attributes.FindRef(TEXT("highway"))};
	FRegexMatcher Highway{Pattern, Class};
	return Highway.FindNext() && !IsActiveRoadStructureTag(Attributes.FindRef(TEXT("bridge")))
		&& !IsActiveRoadStructureTag(Attributes.FindRef(TEXT("tunnel")));
}
