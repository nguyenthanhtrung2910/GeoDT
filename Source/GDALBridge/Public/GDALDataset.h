#pragma once
#include "CoreMinimal.h"

class GDALDataset;

// Move-only owner of either a raster or vector dataset. GDALBridge must outlive it.
class GDALBRIDGE_API FGDALDataset
{
public:
    FGDALDataset() = default;
    explicit FGDALDataset(GDALDataset* Dataset);
    virtual ~FGDALDataset();
    FGDALDataset(const FGDALDataset&) = delete;
    FGDALDataset& operator=(const FGDALDataset&) = delete;
    FGDALDataset(FGDALDataset&& Other) noexcept;
    FGDALDataset& operator=(FGDALDataset&& Other) noexcept;

    GDALDataset* GetDataset() { return OwnedDataset; }
    const GDALDataset* GetDataset() const { return OwnedDataset; }
    // Releases ownership even on close failure. Closing an empty owner succeeds.
    virtual bool Close();
private:
    GDALDataset* OwnedDataset = nullptr;
};
