#pragma once

#include "CoreMinimal.h"
#include "PCGSettings.h"
#include "PCGExcludePointsInsideSplines.generated.h"

struct FPCGFootprintPolygon;
struct FPCGFootprintIndex;

/** Removes point centers inside any closed spline's world XY footprint, ignoring elevation. */
UCLASS(BlueprintType, ClassGroup = (Procedural))
class BUILDINGGENERATION_API UPCGExcludePointsInsideSplinesSettings : public UPCGSettings
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("ExcludePointsInsideSplines"); }

	virtual FText GetDefaultNodeTitle() const override
	{
		return NSLOCTEXT("BuildingGeneration", "ExcludePointsInsideSplines", "Exclude Points Inside Splines");
	}

	virtual FText GetNodeTooltipText() const override
	{
		return NSLOCTEXT("BuildingGeneration", "ExcludePointsInsideSplinesTooltip",
		                 "Remove points inside or on closed spline footprints in world XY. Elevation is ignored; surviving points keep their properties and metadata. Open or degenerate splines are ignored.");
	}

	virtual EPCGSettingsType GetType() const override { return EPCGSettingsType::Filter; }
#endif
	/** Maximum polyline approximation error in centimeters for curved splines. Linear footprints remain exact. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = Settings,
		meta = (ClampMin = "0.1", Units = "cm", PCG_Overridable))
	double CurveTolerance = 1.0;

	virtual TArray<FPCGPinProperties> InputPinProperties() const override;
	virtual TArray<FPCGPinProperties> OutputPinProperties() const override { return DefaultPointOutputPinProperties(); }

protected:
	virtual FPCGElementPtr CreateElement() const override;
};

class FPCGExcludePointsInsideSplinesElement : public IPCGElement
{
protected:
	virtual bool ExecuteInternal(FPCGContext* Context) const override;
	virtual bool SupportsBasePointDataInputs(FPCGContext* Context) const override { return true; }
};
