#ifndef __SILVER_PALACE_MATERIAL_H__
#define __SILVER_PALACE_MATERIAL_H__

#include "SilverPalaceMaterialSpec.h"

class UUnrealMaterial;

// Resolve and cache the effective Silver Palace material specification for a
// material (Materials/Instances chain). Returns NULL for non-SP materials.
const FSPMaterialSpec* SPResolveMaterial(const UUnrealMaterial* Mat);
void SPGetParentPath(const UUnrealMaterial* Mat, FString& OutPath);
void SPResetMaterialCache();

#endif // __SILVER_PALACE_MATERIAL_H__
