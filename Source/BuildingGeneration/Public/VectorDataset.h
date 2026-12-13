#pragma once

#include "CoreMinimal.h"

class GDALDataset;

// Move-only owner of a vector dataset. GDALWrapper must outlive this owner.
class BUILDINGGENERATION_API FVectorDataset
{
public:
	FVectorDataset() = default;
	// Takes sole ownership of a newly created/opened dataset, or nullptr.
	explicit FVectorDataset(GDALDataset* Dataset);
	~FVectorDataset();

	FVectorDataset(const FVectorDataset&) = delete;
	FVectorDataset& operator=(const FVectorDataset&) = delete;
	FVectorDataset(FVectorDataset&& Other) noexcept;
	FVectorDataset& operator=(FVectorDataset&& Other) noexcept;

	// Borrowed pointers; ownership remains with this object.
	GDALDataset* GetDataset() { return OwnedDataset; }
	const GDALDataset* GetDataset() const { return OwnedDataset; }

	// Empties the owner even on failure. Closing an empty owner succeeds.
	// Call explicitly when the caller needs to check GDAL close errors.
	bool Close();

private:
	GDALDataset* OwnedDataset = nullptr;
};
