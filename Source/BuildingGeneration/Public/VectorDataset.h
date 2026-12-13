#pragma once

#include "GDALDataset.h"

// Move-only owner of a vector dataset. GDALBridge must outlive this owner.
class BUILDINGGENERATION_API FVectorDataset : public FGDALDataset
{
public:
	FVectorDataset() = default;

	explicit FVectorDataset(GDALDataset* Dataset) : FGDALDataset{Dataset}
	{
	}

	virtual ~FVectorDataset() override = default;

	FVectorDataset(const FVectorDataset&) = delete;
	FVectorDataset& operator=(const FVectorDataset&) = delete;
	FVectorDataset(FVectorDataset&& Other) noexcept = default;
	FVectorDataset& operator=(FVectorDataset&& Other) noexcept = default;
};
