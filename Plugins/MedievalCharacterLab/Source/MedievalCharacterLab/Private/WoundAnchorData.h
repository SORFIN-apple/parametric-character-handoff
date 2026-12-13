#pragma once

#include "CoreMinimal.h"

namespace WoundAnchorData
{
    constexpr const TCHAR* BodyBones[] = {
        TEXT("pelvis"), TEXT("spine_01"), TEXT("spine_02"), TEXT("spine_03"), TEXT("spine_04"), TEXT("spine_05"),
        TEXT("clavicle_l"), TEXT("clavicle_r"), TEXT("upperarm_l"), TEXT("upperarm_r"),
        TEXT("lowerarm_l"), TEXT("lowerarm_r"), TEXT("hand_l"), TEXT("hand_r"),
        TEXT("thigh_l"), TEXT("thigh_r"), TEXT("calf_l"), TEXT("calf_r"), TEXT("foot_l"), TEXT("foot_r")
    };
    constexpr const TCHAR* FaceBones[] = { TEXT("neck_01"), TEXT("neck_02"), TEXT("head") };
    constexpr const TCHAR* FaceZones[] = {
        TEXT("forehead"), TEXT("cheek_l"), TEXT("cheek_r"), TEXT("nose"), TEXT("jaw"), TEXT("chin"), TEXT("neck")
    };
}
