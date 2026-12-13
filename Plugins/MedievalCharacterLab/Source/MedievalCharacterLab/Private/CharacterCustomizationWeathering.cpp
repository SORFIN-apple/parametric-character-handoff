#include "CharacterCustomizationComponent.h"

#include "BodyVisibilityMaskData.h"
#include "WoundAnchorData.h"
#include "Dom/JsonObject.h"
#include "Engine/Texture2D.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"
#include "TextureResource.h"

namespace
{
using namespace BodyVisibilityMaskData;
const FName BloodMaskParameter(TEXT("Blood Mask"));
const FName DirtMaskParameter(TEXT("Dirt Mask"));
const FName DrynessParameter(TEXT("Blood Dryness"));

float UnitAmount(float Value)
{
    return FMath::IsFinite(Value) ? FMath::Clamp(Value, 0.0f, 1.0f) : 0.0f;
}

float Noise(uint32 X, uint32 Y, int32 Seed)
{
    uint32 Hash = X * 0x8da6b343u ^ Y * 0xd8163841u ^ static_cast<uint32>(Seed) * 0xcb1ab31fu;
    Hash ^= Hash >> 16;
    Hash *= 0x7feb352du;
    Hash ^= Hash >> 15;
    return (Hash & 0xffffu) / 65535.0f;
}

uint8 MaskValue(float Value)
{
    return static_cast<uint8>(FMath::RoundToInt(255.0f * FMath::Clamp(Value, 0.0f, 1.0f)));
}

void FillZone(TArray<uint8>& Pixels, float Intensity, int32 Seed, const TArray<uint8>& Zones, int32 ZoneBit = 0)
{
    for (int32 Y = 0; Y < Size; ++Y)
    {
        for (int32 X = 0; X < Size; ++X)
        {
            const int32 Index = Y * Size + X;
            if (ZoneBit && (!Zones.IsValidIndex(Index) || Zones[Index] != ZoneBit)) continue;
            const float Breakup = 0.45f + 0.35f * Noise(X / 8, Y / 8, Seed) + 0.20f * Noise(X, Y, Seed);
            Pixels[Index] = FMath::Max(Pixels[Index], MaskValue(Intensity * Breakup));
        }
    }
}

void StampEllipse(TArray<uint8>& Pixels, FVector2f UV, float Radius, const FCharacterWoundStamp& Stamp, bool bZone)
{
    const float RadiusPx = FMath::Clamp(Radius * Size, 2.0f, Size * 0.24f);
    const FVector2f Center = UV * Size;
    const bool bSlash = !bZone && Stamp.Style == EWoundStampStyle::Slash;
    const bool bSplatter = !bZone && Stamp.Style == EWoundStampStyle::Splatter;
    const float Extent = RadiusPx * (bSplatter ? 1.6f : 1.0f);
    float Sin, Cos;
    FMath::SinCos(&Sin, &Cos, FMath::DegreesToRadians(Stamp.AngleDeg));

    FRandomStream Random(Stamp.Seed);
    FVector2f Droplets[5];
    if (bSplatter)
    {
        for (FVector2f& Droplet : Droplets)
        {
            const float Angle = Random.FRandRange(0.0f, 2.0f * PI);
            Droplet = FVector2f(FMath::Cos(Angle), FMath::Sin(Angle)) * Random.FRandRange(0.9f, 1.42f);
        }
    }

    for (int32 Y = FMath::FloorToInt(Center.Y - Extent); Y <= FMath::CeilToInt(Center.Y + Extent); ++Y)
    {
        for (int32 X = FMath::FloorToInt(Center.X - Extent); X <= FMath::CeilToInt(Center.X + Extent); ++X)
        {
            const FVector2f Offset = (FVector2f(X + 0.5f, Y + 0.5f) - Center) / RadiusPx;
            const int32 U = (X + Size) % Size;
            const int32 V = (Y + Size) % Size;
            const float Breakup = 0.65f * Noise(U / 3, V / 3, Stamp.Seed) + 0.35f * Noise(U, V, Stamp.Seed);
            float Coverage;
            if (bSlash)
            {
                const float Along = FMath::Abs(Cos * Offset.X + Sin * Offset.Y);
                const float Across = FMath::Abs(-Sin * Offset.X + Cos * Offset.Y);
                const float HalfWidth = 0.17f * (1.0f - Along) * (0.75f + 0.5f * Breakup);
                Coverage = (HalfWidth - Across) * 17.0f;
            }
            else
            {
                const float Distance = FVector2f(Offset.X, Offset.Y * (bZone ? 1.20f : 1.0f)).Size();
                Coverage = (0.78f + 0.22f * Breakup - Distance) * (bSplatter ? 5.0f : 1.35f);
                Coverage *= 0.62f + 0.38f * Breakup;
                if (bSplatter)
                {
                    for (FVector2f Droplet : Droplets)
                    {
                        Coverage = FMath::Max(Coverage,
                            (0.09f + 0.07f * Breakup - FVector2f::Distance(Offset, Droplet)) * 8.0f);
                    }
                }
            }
            uint8& Pixel = Pixels[V * Size + U];
            Pixel = FMath::Max(Pixel, MaskValue(Stamp.Intensity * FMath::Clamp(Coverage, 0.0f, 1.0f)));
        }
    }
}

bool ReadNumber(const FJsonObject& Object, const TCHAR* Key, double& Value, double Low, double High)
{
    return Object.HasTypedField<EJson::Number>(Key) && Object.TryGetNumberField(Key, Value)
        && FMath::IsFinite(Value) && Value >= Low && Value <= High;
}
}

bool UCharacterCustomizationComponent::LoadWoundAnchors()
{
    if (!WoundBones.IsEmpty()) return true;
    FString Json;
    TSharedPtr<FJsonObject> Root;
    if (WoundAnchorMapPath.IsEmpty()
        || !FFileHelper::LoadFileToString(Json, *(FPaths::ProjectContentDir() / WoundAnchorMapPath))
        || !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Root) || !Root) return false;

    TMap<FName, FWoundAnchor> Bones;
    TMap<FName, FWoundAnchor> FaceZones;
    const auto ReadGroup = [&Root](const TCHAR* Group, TConstArrayView<const TCHAR*> Names, bool bFace,
                                   bool bZone, TMap<FName, FWoundAnchor>& Out)
    {
        const TSharedPtr<FJsonObject>* Entries = nullptr;
        if (!Root->TryGetObjectField(Group, Entries)) return false;
        for (const TCHAR* Name : Names)
        {
            const TSharedPtr<FJsonObject>* Entry = nullptr;
            FString Target;
            double U, V, Scale;
            if (!(*Entries)->TryGetObjectField(Name, Entry) || !(*Entry)->TryGetStringField(TEXT("target"), Target)
                || Target != (bFace ? TEXT("face") : TEXT("body"))
                || !ReadNumber(**Entry, TEXT("u"), U, 0.0, 1.0) || U >= 1.0
                || !ReadNumber(**Entry, TEXT("v"), V, 0.0, 1.0) || V >= 1.0
                || !ReadNumber(**Entry, bZone ? TEXT("uv_radius") : TEXT("uv_per_cm"), Scale, UE_SMALL_NUMBER, 1.0))
            {
                return false;
            }
            Out.Add(Name, {FVector2f(U, V), static_cast<float>(Scale), bFace});
        }
        return true;
    };
    using namespace WoundAnchorData;
    if (!ReadGroup(TEXT("bones"), BodyBones, false, false, Bones)
        || !ReadGroup(TEXT("bones"), FaceBones, true, false, Bones)
        || !ReadGroup(TEXT("face_zones"), WoundAnchorData::FaceZones, true, true, FaceZones)) return false;
    WoundBones = MoveTemp(Bones);
    WoundFaceZones = MoveTemp(FaceZones);
    return true;
}

void UCharacterCustomizationComponent::AddBloodAtZone(EWoundZone Zone, float Intensity, int32 Seed)
{
    FCharacterWoundStamp Stamp;
    Stamp.Zone = Zone;
    Stamp.Intensity = UnitAmount(Intensity);
    Stamp.Seed = Seed;
    AddWeatheringStamp(Stamp);
}

bool UCharacterCustomizationComponent::AddWoundAtBone(FName BoneName, float Intensity, float RadiusCm,
    EWoundStampStyle Style, float AngleDeg, int32 Seed)
{
    if (!LoadRegistry(false) || !LoadWoundAnchors() || !WoundBones.Contains(BoneName)
        || UnitAmount(Intensity) <= 0.0f || !FMath::IsFinite(RadiusCm) || RadiusCm <= 0.0f
        || !FMath::IsFinite(AngleDeg) || Style > EWoundStampStyle::Graze) return false;

    FCharacterWoundStamp Stamp;
    Stamp.Bone = BoneName;
    Stamp.Style = Style;
    Stamp.Intensity = UnitAmount(Intensity);
    Stamp.RadiusCm = RadiusCm;
    Stamp.AngleDeg = FMath::Fmod(AngleDeg, 360.0f);
    Stamp.Seed = Seed;
    AddWeatheringStamp(Stamp);
    return true;
}

void UCharacterCustomizationComponent::AddDirtAtZone(EWoundZone Zone, float Intensity, int32 Seed)
{
    FCharacterWoundStamp Stamp;
    Stamp.Zone = Zone;
    Stamp.Intensity = UnitAmount(Intensity);
    Stamp.Seed = Seed;
    Stamp.bDirt = true;
    AddWeatheringStamp(Stamp);
}

void UCharacterCustomizationComponent::AddWeatheringStamp(const FCharacterWoundStamp& Stamp)
{
    if (Stamp.Zone > EWoundZone::All || Stamp.Intensity <= 0.0f || !LoadRegistry(false)) return;
    FCharacterWoundStamp* Previous = State.Weathering.Stamps.FindByPredicate([&Stamp](const FCharacterWoundStamp& Entry)
    {
        return Entry.Bone == Stamp.Bone && Entry.Zone == Stamp.Zone && Entry.Style == Stamp.Style
            && Entry.RadiusCm == Stamp.RadiusCm && Entry.AngleDeg == Stamp.AngleDeg
            && Entry.Seed == Stamp.Seed && Entry.bDirt == Stamp.bDirt;
    });
    if (Previous)
    {
        if (Previous->Intensity >= Stamp.Intensity) return;
        Previous->Intensity = Stamp.Intensity;
    }
    else State.Weathering.Stamps.Add(Stamp);
    RefreshWeathering();
}

void UCharacterCustomizationComponent::SetSkinBlood(float Amount)
{
    Amount = UnitAmount(Amount);
    if (Amount == State.Weathering.Blood) return;
    State.Weathering.Blood = Amount;
    RefreshWeathering();
}

void UCharacterCustomizationComponent::SetSkinBloodDryness(float Dryness)
{
    Dryness = UnitAmount(Dryness);
    if (Dryness == State.Weathering.Dryness) return;
    State.Weathering.Dryness = Dryness;
    if (HasActiveBloodOrDirt()) RefreshWeathering(false);
}

void UCharacterCustomizationComponent::SetSkinDirt(float Amount)
{
    Amount = UnitAmount(Amount);
    if (Amount == State.Weathering.Dirt) return;
    State.Weathering.Dirt = Amount;
    RefreshWeathering();
}

bool UCharacterCustomizationComponent::HasActiveBloodOrDirt() const
{
    const FCharacterWeatheringState& Weathering = State.Weathering;
    return Weathering.Blood > 0.0f || Weathering.Dirt > 0.0f || !Weathering.Stamps.IsEmpty();
}

void UCharacterCustomizationComponent::WashOff(float Amount)
{
    Amount = UnitAmount(Amount);
    if (Amount <= 0.0f || !HasActiveBloodOrDirt()) return;
    FCharacterWeatheringState& Weathering = State.Weathering;
    Weathering.Blood = FMath::Max(0.0f, Weathering.Blood - Amount);
    Weathering.Dirt = FMath::Max(0.0f, Weathering.Dirt - Amount);
    Weathering.Stamps.RemoveAll([Amount](FCharacterWoundStamp& Stamp)
    {
        Stamp.Intensity -= Amount;
        return Stamp.Intensity <= 0.0f;
    });
    RefreshWeathering();
}

void UCharacterCustomizationComponent::ClearBlood()
{
    State.Weathering.Blood = 0.0f;
    State.Weathering.Dryness = 0.0f;
    State.Weathering.Stamps.RemoveAll([](const FCharacterWoundStamp& Stamp) { return !Stamp.bDirt; });
    RefreshWeathering();
}

void UCharacterCustomizationComponent::ClearDirt()
{
    State.Weathering.Dirt = 0.0f;
    State.Weathering.Stamps.RemoveAll([](const FCharacterWoundStamp& Stamp) { return Stamp.bDirt; });
    RefreshWeathering();
}

void UCharacterCustomizationComponent::ClearWounds()
{
    State.Weathering = FCharacterWeatheringState();
    RefreshWeathering();
}

void UCharacterCustomizationComponent::RefreshWeathering(bool bMasksChanged)
{
    bWeatheringMasksDirty |= bMasksChanged;
    if (LoadRegistry(false) && (BodyMesh || FaceMesh)) ApplySkinAndEyeMaterials();
    BroadcastChanged(TEXT("wounds"));
}

void UCharacterCustomizationComponent::UpdateWeatheringMasks()
{
    if (!bWeatheringMasksDirty) return;
    const FCharacterWeatheringState& Weathering = State.Weathering;
    if (!Weathering.Stamps.IsEmpty())
    {
        LoadWoundAnchors();
        EnsureBodyVisibilityZoneMap();
    }

    const auto RenderMask = [this, &Weathering](TObjectPtr<UTexture2D>& Texture, bool bFace, bool bDirt)
    {
        TArray<uint8> Pixels;
        Pixels.SetNumZeroed(TexelCount);
        const float Global = bDirt ? Weathering.Dirt : Weathering.Blood;
        if (Global > 0.0f) FillZone(Pixels, Global, bDirt ? 4 : 7, BodyVisibilityZoneMap);

        for (const FCharacterWoundStamp& Stamp : Weathering.Stamps)
        {
            if (Stamp.bDirt != bDirt) continue;
            if (!Stamp.Bone.IsNone())
            {
                if (const FWoundAnchor* Anchor = WoundBones.Find(Stamp.Bone); Anchor && Anchor->bFace == bFace)
                {
                    StampEllipse(Pixels, Anchor->UV, Anchor->Scale * Stamp.RadiusCm, Stamp, false);
                }
                continue;
            }

            const EWoundZone Zone = Stamp.Zone;
            if (Zone == EWoundZone::All || Zone == (bFace ? EWoundZone::Face : EWoundZone::AllBody))
            {
                FillZone(Pixels, Stamp.Intensity, Stamp.Seed, BodyVisibilityZoneMap);
            }
            else if (!bFace && Zone >= EWoundZone::Torso && Zone <= EWoundZone::Feet)
            {
                const int32 Bit = 1 << (static_cast<int32>(Zone) - static_cast<int32>(EWoundZone::Torso));
                FillZone(Pixels, Stamp.Intensity, Stamp.Seed, BodyVisibilityZoneMap, Bit);
            }
            else if (bFace && Zone >= EWoundZone::Forehead && Zone <= EWoundZone::Neck)
            {
                const int32 First = static_cast<int32>(Zone) - static_cast<int32>(EWoundZone::Forehead)
                    + (Zone == EWoundZone::Neck ? 1 : 0);
                const int32 Count = Zone == EWoundZone::JawChin ? 2 : 1;
                for (int32 I = First; I < First + Count; ++I)
                {
                    if (const FWoundAnchor* Anchor = WoundFaceZones.Find(WoundAnchorData::FaceZones[I]))
                    {
                        StampEllipse(Pixels, Anchor->UV, Anchor->Scale, Stamp, true);
                    }
                }
            }
        }

        if (!Texture)
        {
            if (!Pixels.ContainsByPredicate([](uint8 Pixel) { return Pixel != 0; })) return;
            Texture = UTexture2D::CreateTransient(Size, Size, PF_G8, NAME_None, Pixels);
            if (!Texture) return;
            Texture->SRGB = false;
            Texture->CompressionSettings = TC_Masks;
            Texture->AddressX = TA_Wrap;
            Texture->AddressY = TA_Wrap;
            Texture->NeverStream = true;
        }
        else
        {
            FTexture2DMipMap& Mip = Texture->GetPlatformData()->Mips[0];
            void* Data = Mip.BulkData.Lock(LOCK_READ_WRITE);
            const bool bChanged = FMemory::Memcmp(Data, Pixels.GetData(), TexelCount) != 0;
            if (bChanged) FMemory::Memcpy(Data, Pixels.GetData(), TexelCount);
            Mip.BulkData.Unlock();
            if (!bChanged) return;
        }
        Texture->UpdateResource();
    };

    RenderMask(FaceBloodMask, true, false);
    RenderMask(BodyBloodMask, false, false);
    RenderMask(FaceDirtMask, true, true);
    RenderMask(BodyDirtMask, false, true);
    bWeatheringMasksDirty = false;
}

void UCharacterCustomizationComponent::BindWeatheringMasks(UMaterialInstanceDynamic* MID, bool bFace)
{
    for (const bool bDirt : {false, true})
    {
        UTexture2D* Mask = bDirt ? (bFace ? FaceDirtMask : BodyDirtMask) : (bFace ? FaceBloodMask : BodyBloodMask);
        if (Mask) MID->SetTextureParameterValue(bDirt ? DirtMaskParameter : BloodMaskParameter, Mask);
    }
    MID->SetScalarParameterValue(DrynessParameter, State.Weathering.Dryness);
}

void UCharacterCustomizationComponent::ValidateWeatheringMaterial(const FString& Path, const UMaterialInterface* Parent,
    TArray<FString>& Issues)
{
    const UMaterialInstanceConstant* Variant = Cast<UMaterialInstanceConstant>(LoadCachedMaterial(Path));
    bool bSwitches = true;
#if WITH_EDITORONLY_DATA
    if (Variant)
    {
        for (const FName Switch : {FName(TEXT("Use Blood")), FName(TEXT("Use Dirt"))})
        {
            bool bEnabled = false;
            FGuid ExpressionId;
            bSwitches &= Variant->GetStaticSwitchParameterValue(Switch, bEnabled, ExpressionId) && bEnabled;
        }
    }
#endif
    UTexture* Blood = nullptr;
    UTexture* Dirt = nullptr;
    float Dryness;
    if (!Variant || !Parent || Variant->Parent != Parent || !bSwitches
        || !Variant->GetTextureParameterValue(BloodMaskParameter, Blood) || !Blood
        || !Variant->GetTextureParameterValue(DirtMaskParameter, Dirt) || !Dirt
        || !Variant->GetScalarParameterValue(DrynessParameter, Dryness))
    {
        Issues.Add(FString::Printf(TEXT("Invalid weathering material: %s (parent %s)"), *Path, *GetNameSafe(Parent)));
    }
}

void UCharacterCustomizationComponent::WriteWeatheringJson(FJsonObject& Root) const
{
    if (!HasActiveBloodOrDirt()) return;
    const FCharacterWeatheringState& Weathering = State.Weathering;
    const TSharedRef<FJsonObject> Wounds = MakeShared<FJsonObject>();
    Wounds->SetNumberField(TEXT("skin_blood"), Weathering.Blood);
    Wounds->SetNumberField(TEXT("skin_blood_dryness"), Weathering.Dryness);
    Wounds->SetNumberField(TEXT("skin_dirt"), Weathering.Dirt);
    if (!Weathering.Stamps.IsEmpty())
    {
        TArray<TSharedPtr<FJsonValue>> Stamps;
        for (const FCharacterWoundStamp& Stamp : Weathering.Stamps)
        {
            const TSharedRef<FJsonObject> Entry = MakeShared<FJsonObject>();
            Entry->SetNumberField(TEXT("intensity"), Stamp.Intensity);
            Entry->SetNumberField(TEXT("seed"), Stamp.Seed);
            if (Stamp.Bone.IsNone())
            {
                Entry->SetNumberField(TEXT("zone"), static_cast<uint8>(Stamp.Zone));
                if (Stamp.bDirt) Entry->SetBoolField(TEXT("dirt"), true);
            }
            else
            {
                Entry->SetStringField(TEXT("bone"), Stamp.Bone.ToString());
                Entry->SetNumberField(TEXT("style"), static_cast<uint8>(Stamp.Style));
                Entry->SetNumberField(TEXT("radius_cm"), Stamp.RadiusCm);
                Entry->SetNumberField(TEXT("angle_deg"), Stamp.AngleDeg);
            }
            Stamps.Add(MakeShared<FJsonValueObject>(Entry));
        }
        Wounds->SetArrayField(TEXT("stamps"), MoveTemp(Stamps));
    }
    Root.SetObjectField(TEXT("wounds"), Wounds);
}

bool UCharacterCustomizationComponent::ReadWeatheringJson(const FJsonObject& Root, FCharacterWeatheringState& Loaded) const
{
    const TSharedPtr<FJsonObject>* Wounds = nullptr;
    if (!Root.TryGetObjectField(TEXT("wounds"), Wounds)) return false;
    const auto ReadAmount = [&Wounds](const TCHAR* Key, float& Amount)
    {
        double Value;
        if (ReadNumber(**Wounds, Key, Value, 0.0, 1.0)) Amount = Value;
    };
    ReadAmount(TEXT("skin_blood"), Loaded.Blood);
    ReadAmount(TEXT("skin_blood_dryness"), Loaded.Dryness);
    ReadAmount(TEXT("skin_dirt"), Loaded.Dirt);

    const TArray<TSharedPtr<FJsonValue>>* Stamps = nullptr;
    if (!(*Wounds)->TryGetArrayField(TEXT("stamps"), Stamps)) return true;
    for (const TSharedPtr<FJsonValue>& Value : *Stamps)
    {
        const TSharedPtr<FJsonObject>* Entry = nullptr;
        double Intensity, Seed;
        if (!Value->TryGetObject(Entry) || !ReadNumber(**Entry, TEXT("intensity"), Intensity, 0.0, 1.0) || Intensity <= 0.0
            || !ReadNumber(**Entry, TEXT("seed"), Seed, MIN_int32, MAX_int32) || FMath::TruncToDouble(Seed) != Seed) continue;

        FCharacterWoundStamp Stamp;
        Stamp.Intensity = Intensity;
        Stamp.Seed = static_cast<int32>(Seed);
        FString Bone;
        if ((*Entry)->TryGetStringField(TEXT("bone"), Bone))
        {
            double Style, Radius, Angle;
            if (!WoundBones.Contains(FName(*Bone, FNAME_Find))
                || !ReadNumber(**Entry, TEXT("style"), Style, 0.0, static_cast<uint8>(EWoundStampStyle::Graze))
                || FMath::TruncToDouble(Style) != Style || !ReadNumber(**Entry, TEXT("radius_cm"), Radius, 0.0, MAX_flt)
                || Radius <= 0.0 || !ReadNumber(**Entry, TEXT("angle_deg"), Angle, -360.0, 360.0)) continue;
            Stamp.Bone = FName(*Bone);
            Stamp.Style = static_cast<EWoundStampStyle>(static_cast<uint8>(Style));
            Stamp.RadiusCm = Radius;
            Stamp.AngleDeg = Angle;
        }
        else
        {
            double Zone;
            if (!ReadNumber(**Entry, TEXT("zone"), Zone, 0.0, static_cast<uint8>(EWoundZone::All))
                || FMath::TruncToDouble(Zone) != Zone) continue;
            Stamp.Zone = static_cast<EWoundZone>(static_cast<uint8>(Zone));
            (*Entry)->TryGetBoolField(TEXT("dirt"), Stamp.bDirt);
        }
        Loaded.Stamps.Add(Stamp);
    }
    return true;
}
