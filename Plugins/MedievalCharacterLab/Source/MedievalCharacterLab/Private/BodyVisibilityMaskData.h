#pragma once

#include "CoreMinimal.h"

namespace BodyVisibilityMaskData
{
    // Headerless UV0 map in texture row order, one zone bit per texel. Zero is unassigned.
    constexpr int32 Size = 256;
    constexpr int32 TexelCount = Size * Size;
    constexpr int32 AllZones = 0xFF;
    constexpr uint8 Protected = 3;

    inline bool IsZone(uint8 Index)
    {
        return Index != 0 && (Index & (Index - 1)) == 0;
    }
}
