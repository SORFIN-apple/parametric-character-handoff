#include "CharacterCustomizationComponent.h"
#include "BodyVisibilityMaskData.h"
#include "MetaHumanFaceFollowAnimInstance.h"

#include "Algo/AnyOf.h"
#include "Algo/Find.h"
#include "Components/CapsuleComponent.h"
#include "Components/MeshComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Dom/JsonObject.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/Texture2D.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GroomAsset.h"
#include "GroomBindingAsset.h"
#include "GroomComponent.h"
#include "Kismet/GameplayStatics.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "TextureResource.h"

namespace
{
constexpr int32 GCurrentCustomizationSchemaVersion = 1;
const TCHAR* GDefaultBakedGroomTexturePath = TEXT("/MetaHumanCharacter/Lookdev_UHM/Skin/Textures/T_BakedGroomDefault.T_BakedGroomDefault");
const FName SkinTintParameter(TEXT("Basecolor Global Multiply"));
const FName BodyHideMaskParameter(TEXT("HideMaskTexture"));
const FName FrecklesAmountParameter(TEXT("Freckles"));
const FName FrecklesMaskParameter(TEXT("FrecklesMask"));
const TCHAR* HiddenBodyZonesField = TEXT("hidden_body_zones");

float ClampSkinTintChannel(double Value)
{
    return FMath::IsFinite(Value) ? static_cast<float>(FMath::Clamp(Value, 0.0, 2.0)) : 1.0f;
}

FLinearColor SanitizeSkinTint(const FLinearColor& Tint)
{
    return FLinearColor(ClampSkinTintChannel(Tint.R), ClampSkinTintChannel(Tint.G), ClampSkinTintChannel(Tint.B), 1.0f);
}

bool ReadHiddenBodyZones(const FJsonObject& Root, int32& Mask)
{
    double Value = 0.0;
    if (!Root.HasTypedField<EJson::Number>(HiddenBodyZonesField)
        || !Root.TryGetNumberField(HiddenBodyZonesField, Value) || !FMath::IsFinite(Value)
        || FMath::TruncToDouble(Value) != Value)
    {
        return false;
    }
    // Reduce before converting so large JSON integers cannot overflow int32.
    Mask = static_cast<int32>(FMath::Fmod(Value, 256.0)) & BodyVisibilityMaskData::AllZones;
    return true;
}

bool LoadBodyVisibilityZoneMap(const FString& RelativePath, TArray<uint8>& Map)
{
    using namespace BodyVisibilityMaskData;
    if (RelativePath.IsEmpty()
        || !FFileHelper::LoadFileToArray(Map, *(FPaths::ProjectContentDir() / RelativePath))
        || Map.Num() != TexelCount)
    {
        Map.Reset();
        return false;
    }

    uint8 Zones = 0;
    bool bHasProtectedTexels = false;
    for (uint8 Index : Map)
    {
        if (IsZone(Index)) Zones |= Index;
        else if (Index == Protected) bHasProtectedTexels = true;
        else if (Index != 0)
        {
            Map.Reset();
            return false;
        }
    }
    if (Zones == AllZones && bHasProtectedTexels) return true;
    Map.Reset();
    return false;
}


ECustomizationParamTarget ParseTarget(const FString& Str)
{
    if (Str.Equals(TEXT("FaceMorph"), ESearchCase::IgnoreCase)) return ECustomizationParamTarget::FaceMorph;
    if (Str.Equals(TEXT("ActorScale"), ESearchCase::IgnoreCase)) return ECustomizationParamTarget::ActorScale;
    if (Str.Equals(TEXT("HairMaterial"), ESearchCase::IgnoreCase)) return ECustomizationParamTarget::HairMaterial;
    if (Str.Equals(TEXT("EyeMaterial"), ESearchCase::IgnoreCase)) return ECustomizationParamTarget::EyeMaterial;
    if (Str.Equals(TEXT("SkinMaterial"), ESearchCase::IgnoreCase)) return ECustomizationParamTarget::SkinMaterial;
    if (Str.Equals(TEXT("FaceSkinMaterial"), ESearchCase::IgnoreCase)) return ECustomizationParamTarget::FaceSkinMaterial;
    if (Str.Equals(TEXT("TeethMaterial"), ESearchCase::IgnoreCase)) return ECustomizationParamTarget::TeethMaterial;
    return ECustomizationParamTarget::BodyMorph;
}

ECharacterGender ParseGender(const FString& Str)
{
    return Str.Equals(TEXT("female"), ESearchCase::IgnoreCase) ? ECharacterGender::Female : ECharacterGender::Male;
}

FString GenderToString(ECharacterGender Gender)
{
    return Gender == ECharacterGender::Female ? TEXT("female") : TEXT("male");
}

ECustomizationUnderwearMode ParseUnderwearMode(const FString& Str)
{
    if (Str.Equals(TEXT("top_and_bottom"), ESearchCase::IgnoreCase)) return ECustomizationUnderwearMode::TopAndBottom;
    if (Str.Equals(TEXT("bottom_only"), ESearchCase::IgnoreCase)) return ECustomizationUnderwearMode::BottomOnly;
    if (Str.Equals(TEXT("hidden"), ESearchCase::IgnoreCase)) return ECustomizationUnderwearMode::Hidden;
    return ECustomizationUnderwearMode::AutoBySex;
}

FString UnderwearModeToString(ECustomizationUnderwearMode Mode)
{
    switch (Mode)
    {
    case ECustomizationUnderwearMode::TopAndBottom: return TEXT("top_and_bottom");
    case ECustomizationUnderwearMode::BottomOnly:   return TEXT("bottom_only");
    case ECustomizationUnderwearMode::Hidden:       return TEXT("hidden");
    default:                                        return TEXT("auto");
    }
}

const FName StyleSlots[] = { TEXT("skin"), TEXT("hair"), TEXT("beard"), TEXT("mustache"), TEXT("eyebrows"), TEXT("eyelashes") };

ECustomizationSection GetScalarSection(const FCharacterParameterDef& Def)
{
    if (Def.Category == TEXT("Body") || Def.Target == ECustomizationParamTarget::SkinMaterial)
        return ECustomizationSection::Body;
    if (Def.Target == ECustomizationParamTarget::FaceMorph || Def.Target == ECustomizationParamTarget::EyeMaterial
        || Def.Target == ECustomizationParamTarget::FaceSkinMaterial || Def.Target == ECustomizationParamTarget::TeethMaterial)
        return ECustomizationSection::Face;
    if (Def.Target == ECustomizationParamTarget::HairMaterial) return ECustomizationSection::HairAndStyle;
    return ECustomizationSection::Full;
}

ECharacterGender GenderFromBodySex(float Value)
{
    return Value < 0.0f ? ECharacterGender::Female : ECharacterGender::Male;
}

}

UCharacterCustomizationComponent::UCharacterCustomizationComponent()
{
    PrimaryComponentTick.bCanEverTick = false;
}

void UCharacterCustomizationComponent::BeginPlay()
{
    Super::BeginPlay();
    LoadRegistry(false);
}

bool UCharacterCustomizationComponent::LoadRegistry(bool bForceReload)
{
    if (bRegistryLoaded && !bForceReload)
    {
        return true;
    }

    const FString FullPath = FPaths::ProjectContentDir() / RegistryRelativePath;
    FString JsonText;
    if (!FFileHelper::LoadFileToString(JsonText, *FullPath))
    {
        UE_LOG(LogTemp, Error, TEXT("CustomizationRegistry not found at: %s"), *FullPath);
        return false;
    }

    TSharedPtr<FJsonObject> Root;
    if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(JsonText), Root) || !Root.IsValid())
    {
        UE_LOG(LogTemp, Error, TEXT("Failed to parse CustomizationRegistry JSON: %s"), *FullPath);
        return false;
    }

    Parameters.Reset();
    ParamIndexById.Reset();
    FaceBases.Reset();
    SlotOptions.Reset();
    Presets.Reset();
    CloudyEyeMaterialPaths.Reset();

    Root->TryGetStringField(TEXT("wound_anchor_map"), WoundAnchorMapPath);
    WoundBones.Reset();
    WoundFaceZones.Reset();
    bWeatheringMasksDirty = true;

    FString ZoneMapPath;
    Root->TryGetStringField(TEXT("body_visibility_zone_map"), ZoneMapPath);
    if (ZoneMapPath != BodyVisibilityZoneMapPath)
    {
        BodyVisibilityZoneMapPath = MoveTemp(ZoneMapPath);
        BodyVisibilityZoneMap.Reset();
        CachedBodyVisibilityMasks.Reset();
    }

    if (const TSharedPtr<FJsonObject>* MeshesObj = nullptr; Root->TryGetObjectField(TEXT("meshes"), MeshesObj) && MeshesObj)
    {
        (*MeshesObj)->TryGetStringField(TEXT("body"), BodyMeshPath);
        (*MeshesObj)->TryGetStringField(TEXT("body_clothed"), BodyClothedMeshPath);
        (*MeshesObj)->TryGetStringField(TEXT("face"), FaceMeshPath);
    }

    if (const TSharedPtr<FJsonObject>* CloudyMaterials = nullptr; Root->TryGetObjectField(TEXT("cloudy_eye_materials"), CloudyMaterials))
    {
        for (const auto& Entry : (*CloudyMaterials)->Values)
        {
            FString Path;
            if (Entry.Value->TryGetString(Path))
            {
                CloudyEyeMaterialPaths.Add(FName(*Entry.Key), MoveTemp(Path));
            }
        }
    }

    if (const TArray<TSharedPtr<FJsonValue>>* BasesArr = nullptr; Root->TryGetArrayField(TEXT("face_bases"), BasesArr))
    {
        for (const auto& Val : *BasesArr)
        {
            const TSharedPtr<FJsonObject> Obj = Val->AsObject();
            if (!Obj) continue;
            FCharacterAssetOption Opt;
            FString Id, Label, Desc, Morph, GenderHint;
            Obj->TryGetStringField(TEXT("id"), Id);
            Obj->TryGetStringField(TEXT("label"), Label);
            Obj->TryGetStringField(TEXT("description"), Desc);
            Obj->TryGetStringField(TEXT("morph"), Morph);
            Obj->TryGetStringField(TEXT("gender_hint"), GenderHint);
            Opt.Id = FName(*Id);
            Opt.DisplayName = FText::FromString(Label);
            Opt.Description = FText::FromString(Desc);
            Opt.MorphName = FName(*Morph);
            Opt.GenderHint = FName(*GenderHint);
            if (!Opt.Id.IsNone())
            {
                FaceBases.Add(MoveTemp(Opt));
            }
        }
    }

    if (const TArray<TSharedPtr<FJsonValue>>* SkinsArr = nullptr; Root->TryGetArrayField(TEXT("skins"), SkinsArr))
    {
        TArray<FCharacterAssetOption>& SkinList = SlotOptions.FindOrAdd(TEXT("skin"));
        for (const auto& Val : *SkinsArr)
        {
            const TSharedPtr<FJsonObject> Obj = Val->AsObject();
            if (!Obj) continue;
            FCharacterAssetOption Opt;
            FString Id, Label, Desc;
            Obj->TryGetStringField(TEXT("id"), Id);
            Obj->TryGetStringField(TEXT("label"), Label);
            Obj->TryGetStringField(TEXT("description"), Desc);
            Obj->TryGetStringField(TEXT("face_material"), Opt.PrimaryAssetPath);
            Obj->TryGetStringField(TEXT("body_material"), Opt.SecondaryAssetPath);
            Obj->TryGetStringField(TEXT("weathering_face_material"), Opt.WeatheringFaceMaterialPath);
            Obj->TryGetStringField(TEXT("weathering_body_material"), Opt.WeatheringBodyMaterialPath);
            if (const TSharedPtr<FJsonObject>* CalObj = nullptr; Obj->TryGetObjectField(TEXT("body_calibration"), CalObj) && CalObj)
            {
                for (const auto& Entry : (*CalObj)->Values)
                {
                    double Num = 0.0;
                    if (Entry.Value->TryGetNumber(Num))
                    {
                        Opt.MaterialScalars.Add(FName(*Entry.Key), static_cast<float>(Num));
                    }
                }
            }
            Opt.Id = FName(*Id);
            Opt.DisplayName = FText::FromString(Label);
            Opt.Description = FText::FromString(Desc);
            if (!Opt.Id.IsNone())
            {
                SkinList.Add(MoveTemp(Opt));
            }
        }
    }

    if (const TSharedPtr<FJsonObject>* GroomsObj = nullptr; Root->TryGetObjectField(TEXT("grooms"), GroomsObj) && GroomsObj)
    {
        for (const auto& SlotEntry : (*GroomsObj)->Values)
        {
            const TArray<TSharedPtr<FJsonValue>>* Items = nullptr;
            if (!SlotEntry.Value->TryGetArray(Items)) continue;
            TArray<FCharacterAssetOption>& List = SlotOptions.FindOrAdd(FName(*SlotEntry.Key));
            for (const auto& ItemVal : *Items)
            {
                const TSharedPtr<FJsonObject> Obj = ItemVal->AsObject();
                if (!Obj) continue;
                FCharacterAssetOption Opt;
                FString Id, Label;
                Obj->TryGetStringField(TEXT("id"), Id);
                Obj->TryGetStringField(TEXT("label"), Label);
                Obj->TryGetStringField(TEXT("groom"), Opt.PrimaryAssetPath);
                Obj->TryGetStringField(TEXT("binding"), Opt.SecondaryAssetPath);
                Obj->TryGetStringField(TEXT("baked_texture"), Opt.TertiaryAssetPath);
                Opt.Id = FName(*Id);
                Opt.DisplayName = FText::FromString(Label);
                // Note: FName("none") evaluates to NAME_None in UE, so check raw string !Id.IsEmpty() to keep "none" options!
                if (!Id.IsEmpty())
                {
                    List.Add(MoveTemp(Opt));
                }
            }
        }
    }

    if (const TArray<TSharedPtr<FJsonValue>>* ParamsArr = nullptr; Root->TryGetArrayField(TEXT("parameters"), ParamsArr))
    {
        for (const auto& Val : *ParamsArr)
        {
            const TSharedPtr<FJsonObject> Obj = Val->AsObject();
            if (!Obj) continue;
            FCharacterParameterDef Def;
            FString Id, Label, Desc, Cat, TargetStr, PosStr, NegStr, CoupledPosStr, CoupledNegStr;
            Obj->TryGetStringField(TEXT("id"), Id);
            Obj->TryGetStringField(TEXT("label"), Label);
            Obj->TryGetStringField(TEXT("description"), Desc);
            Obj->TryGetStringField(TEXT("category"), Cat);
            Obj->TryGetStringField(TEXT("target"), TargetStr);
            Obj->TryGetStringField(TEXT("morph_pos"), PosStr);
            Obj->TryGetStringField(TEXT("morph_neg"), NegStr);
            Obj->TryGetStringField(TEXT("coupled_face_morph_pos"), CoupledPosStr);
            Obj->TryGetStringField(TEXT("coupled_face_morph_neg"), CoupledNegStr);
            FString EyeMaterialSlot, MaterialScalar, MaterialSlot, MaterialVector, MaterialSwitch;
            Obj->TryGetStringField(TEXT("eye_material_slot"), EyeMaterialSlot);
            Obj->TryGetStringField(TEXT("material_scalar"), MaterialScalar);
            Obj->TryGetStringField(TEXT("material_slot"), MaterialSlot);
            Obj->TryGetStringField(TEXT("material_vector"), MaterialVector);
            Obj->TryGetStringField(TEXT("material_switch"), MaterialSwitch);
            double MaterialScalarScale = 1.0;
            Obj->TryGetNumberField(TEXT("material_scalar_scale"), MaterialScalarScale);
            double MinV = -1.0, MaxV = 1.0, DefV = 0.0, StepV = 0.01, CoupledScaleV = 1.0;
            Obj->TryGetNumberField(TEXT("min"), MinV);
            Obj->TryGetNumberField(TEXT("max"), MaxV);
            Obj->TryGetNumberField(TEXT("default"), DefV);
            Obj->TryGetNumberField(TEXT("step"), StepV);
            Obj->TryGetNumberField(TEXT("coupled_face_scale"), CoupledScaleV);

            Def.Id = FName(*Id);
            Def.DisplayName = FText::FromString(Label);
            Def.Description = FText::FromString(Desc);
            Def.Category = FName(*Cat);
            Def.Target = ParseTarget(TargetStr);
            Def.EyeMaterialSlot = FName(*EyeMaterialSlot);
            Def.MaterialScalar = FName(*MaterialScalar);
            Def.MaterialSlot = FName(*MaterialSlot);
            Def.MaterialVector = FName(*MaterialVector);
            Def.MaterialSwitch = FName(*MaterialSwitch);
            Def.MaterialScalarScale = static_cast<float>(MaterialScalarScale);
            Def.MorphPositive = PosStr.IsEmpty() ? NAME_None : FName(*PosStr);
            Def.MorphNegative = NegStr.IsEmpty() ? NAME_None : FName(*NegStr);
            Def.CoupledFaceMorphPositive = CoupledPosStr.IsEmpty() ? NAME_None : FName(*CoupledPosStr);
            Def.CoupledFaceMorphNegative = CoupledNegStr.IsEmpty() ? NAME_None : FName(*CoupledNegStr);
            Def.CoupledFaceMorphScale = static_cast<float>(CoupledScaleV);
            Def.MinValue = static_cast<float>(MinV);
            Def.MaxValue = static_cast<float>(MaxV);
            Def.DefaultValue = static_cast<float>(DefV);
            Def.StepSize = static_cast<float>(StepV);

            if (const TArray<TSharedPtr<FJsonValue>>* DepArr = nullptr; Obj->TryGetArrayField(TEXT("dependencies"), DepArr))
            {
                for (const auto& DepVal : *DepArr)
                {
                    FString DepStr;
                    if (DepVal->TryGetString(DepStr) && !DepStr.IsEmpty())
                    {
                        Def.Dependencies.Add(FName(*DepStr));
                    }
                }
            }
            if (!Def.Id.IsNone())
            {
                ParamIndexById.Add(Def.Id, Parameters.Num());
                Parameters.Add(MoveTemp(Def));
            }
        }
    }

    if (const TArray<TSharedPtr<FJsonValue>>* PresetsArr = nullptr; Root->TryGetArrayField(TEXT("presets"), PresetsArr))
    {
        for (const auto& Val : *PresetsArr)
        {
            const TSharedPtr<FJsonObject> Obj = Val->AsObject();
            if (!Obj) continue;
            FCharacterPresetDef Preset;
            FString Id, Label, GenderStr;
            Obj->TryGetStringField(TEXT("id"), Id);
            Obj->TryGetStringField(TEXT("label"), Label);
            Obj->TryGetStringField(TEXT("gender"), GenderStr);
            Preset.Id = FName(*Id);
            Preset.DisplayName = FText::FromString(Label);
            Preset.Gender = ParseGender(GenderStr);

            if (const TSharedPtr<FJsonObject>* BasesObj = nullptr; Obj->TryGetObjectField(TEXT("face_bases"), BasesObj) && BasesObj)
            {
                for (const auto& E : (*BasesObj)->Values)
                {
                    double W = 0.0;
                    if (E.Value->TryGetNumber(W)) Preset.FaceBases.Add(FName(*E.Key), static_cast<float>(W));
                }
            }
            if (const TSharedPtr<FJsonObject>* SlotsObj = nullptr; Obj->TryGetObjectField(TEXT("slots"), SlotsObj) && SlotsObj)
            {
                for (const auto& E : (*SlotsObj)->Values)
                {
                    FString S;
                    if (E.Value->TryGetString(S)) Preset.Slots.Add(FName(*E.Key), FName(*S));
                }
            }
            if (const TSharedPtr<FJsonObject>* ScalarsObj = nullptr; Obj->TryGetObjectField(TEXT("scalars"), ScalarsObj) && ScalarsObj)
            {
                for (const auto& E : (*ScalarsObj)->Values)
                {
                    double V = 0.0;
                    if (E.Value->TryGetNumber(V)) Preset.Scalars.Add(FName(*E.Key), static_cast<float>(V));
                }
            }
            if (!Preset.Id.IsNone())
            {
                Presets.Add(MoveTemp(Preset));
            }
        }
    }

    bRegistryLoaded = !Parameters.IsEmpty() && !FaceBases.IsEmpty();

    // Populate missing state keys with registry defaults
    if (bRegistryLoaded)
    {
        PopulateMissingStateDefaults(State);
    }

    UE_LOG(LogTemp, Display, TEXT("CUSTOMIZATION_REGISTRY loaded=%d params=%d bases=%d presets=%d"),
        bRegistryLoaded, Parameters.Num(), FaceBases.Num(), Presets.Num());
    return bRegistryLoaded;
}

bool UCharacterCustomizationComponent::InitializeOnMesh(USkeletalMeshComponent* InBodyMesh, bool bApplyDefaultAppearance)
{
    if (!InBodyMesh || !GetOwner())
    {
        return false;
    }
    if (!LoadRegistry(false))
    {
        return false;
    }

    if (!InBodyMesh->GetSkeletalMeshAsset() && !BodyMeshPath.IsEmpty())
    {
        if (USkeletalMesh* BodyAsset = LoadObject<USkeletalMesh>(nullptr, *BodyMeshPath))
        {
            InBodyMesh->SetSkeletalMeshAsset(BodyAsset);
        }
    }
    InBodyMesh->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;

    USkeletalMeshComponent* NewFace = NewObject<USkeletalMeshComponent>(GetOwner(), TEXT("CustomizationFaceMesh"));
    NewFace->SetupAttachment(InBodyMesh);
    NewFace->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    NewFace->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
    NewFace->bEnableUpdateRateOptimizations = false;
    if (!FaceMeshPath.IsEmpty())
    {
        if (USkeletalMesh* FaceAsset = LoadObject<USkeletalMesh>(nullptr, *FaceMeshPath))
        {
            NewFace->SetSkeletalMeshAsset(FaceAsset);
        }
    }
    NewFace->SetAnimationMode(EAnimationMode::AnimationBlueprint);
    NewFace->SetAnimInstanceClass(UMetaHumanFaceFollowAnimInstance::StaticClass());
    NewFace->RegisterComponent();

    auto MakeGroom = [this, NewFace](const TCHAR* CompName) -> UGroomComponent*
    {
        UGroomComponent* G = NewObject<UGroomComponent>(GetOwner(), CompName);
        G->SetupAttachment(NewFace);
        G->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        G->RegisterComponent();
        return G;
    };

    const bool bOk = BindComponents(
        InBodyMesh,
        NewFace,
        MakeGroom(TEXT("CustomizationHairGroom")),
        MakeGroom(TEXT("CustomizationBeardGroom")),
        MakeGroom(TEXT("CustomizationMustacheGroom")),
        MakeGroom(TEXT("CustomizationEyebrowsGroom")),
        MakeGroom(TEXT("CustomizationEyelashesGroom")));

    if (bOk && bApplyDefaultAppearance)
    {
        ApplyAll();
    }
    return bOk;
}

bool UCharacterCustomizationComponent::BindComponents(
    USkeletalMeshComponent* InBodyMesh,
    USkeletalMeshComponent* InFaceMesh,
    UGroomComponent* InHairGroom,
    UGroomComponent* InBeardGroom,
    UGroomComponent* InMustacheGroom,
    UGroomComponent* InEyebrowsGroom,
    UGroomComponent* InEyelashesGroom)
{
    LoadRegistry(false);
    const bool bBodyChanged = BodyMesh != InBodyMesh;
    BodyMesh = InBodyMesh;
    if (bBodyChanged)
    {
        for (const auto& Entry : OutfitSlots)
        {
            if (USkeletalMeshComponent* Outfit = Entry.Value.Component.Get())
            {
                if (BodyMesh)
                {
                    Outfit->AttachToComponent(BodyMesh, FAttachmentTransformRules::KeepRelativeTransform);
                }
                else
                {
                    Outfit->DetachFromComponent(FDetachmentTransformRules::KeepRelativeTransform);
                }
                Outfit->SetLeaderPoseComponent(BodyMesh);
            }
        }
    }
    if (FaceMesh != InFaceMesh)
    {
        InactiveEyeMIDs.Reset();
    }
    FaceMesh = InFaceMesh;
    if (BodyMesh && FaceMesh)
    {
        // Guarantee BodyMesh (including ABP_Body_PostProcess RBF shoulder bones) finishes BEFORE FaceMesh runs CopyPoseFromMesh!
        FaceMesh->AddTickPrerequisiteComponent(BodyMesh);
    }
    GroomComponents.Reset();
    if (InHairGroom) GroomComponents.Add(TEXT("hair"), InHairGroom);
    if (InBeardGroom) GroomComponents.Add(TEXT("beard"), InBeardGroom);
    if (InMustacheGroom) GroomComponents.Add(TEXT("mustache"), InMustacheGroom);
    if (InEyebrowsGroom) GroomComponents.Add(TEXT("eyebrows"), InEyebrowsGroom);
    if (InEyelashesGroom) GroomComponents.Add(TEXT("eyelashes"), InEyelashesGroom);
    for (auto It = MaterialMIDsBySlot.CreateIterator(); It; ++It)
    {
        const UObject* Owner = It.Key()->GetOuter();
        if (Owner != InBodyMesh && Owner != InFaceMesh && Owner != InHairGroom && Owner != InBeardGroom
            && Owner != InMustacheGroom && Owner != InEyebrowsGroom && Owner != InEyelashesGroom)
        {
            It.RemoveCurrent();
        }
    }
    if (InBodyMesh)
    {
        if (USkeletalMesh* BodyAsset = InBodyMesh->GetSkeletalMeshAsset())
        {
            if (USkeleton* Skel = BodyAsset->GetSkeleton())
            {
                const int32 PelvisIdx = Skel->GetReferenceSkeleton().FindBoneIndex(TEXT("pelvis"));
                if (PelvisIdx != INDEX_NONE)
                {
                    const EBoneTranslationRetargetingMode::Type OldMode = Skel->GetBoneTranslationRetargetingMode(PelvisIdx);
                    if (OldMode != EBoneTranslationRetargetingMode::Animation)
                    {
                        Skel->SetBoneTranslationRetargetingMode(PelvisIdx, EBoneTranslationRetargetingMode::Animation, false);
                        UE_LOG(LogTemp, Display, TEXT("CUSTOMIZATION_SKEL pelvis retarget mode %d -> Animation"), static_cast<int32>(OldMode));
                    }
                }
            }
        }
    }
    if (!OutfitSlots.IsEmpty())
    {
        RefreshOutfitAppearance();
    }
    return BodyMesh != nullptr && FaceMesh != nullptr;
}

void UCharacterCustomizationComponent::SetMorphFollowerMeshes(const TArray<USkeletalMeshComponent*>& Followers)
{
    MorphFollowers.Reset();
    for (USkeletalMeshComponent* Comp : Followers)
    {
        if (Comp)
        {
            MorphFollowers.Add(Comp);
        }
    }
    ApplyBodyAndFaceMorphs();
}

TArray<FCharacterParameterDef> UCharacterCustomizationComponent::GetParametersByCategory(FName Category) const
{
    TArray<FCharacterParameterDef> Out;
    for (const FCharacterParameterDef& Def : Parameters)
    {
        if (Def.Category == Category)
        {
            Out.Add(Def);
        }
    }
    return Out;
}

TArray<FName> UCharacterCustomizationComponent::GetParameterCategories() const
{
    TArray<FName> Out;
    for (const FCharacterParameterDef& Def : Parameters)
    {
        Out.AddUnique(Def.Category);
    }
    return Out;
}

bool UCharacterCustomizationComponent::FindParameter(FName ParamId, FCharacterParameterDef& OutDef) const
{
    if (const FCharacterParameterDef* Found = FindParamDefPtr(ParamId))
    {
        OutDef = *Found;
        return true;
    }
    return false;
}

TArray<FCharacterAssetOption> UCharacterCustomizationComponent::GetAssetOptions(FName SlotId) const
{
    if (const TArray<FCharacterAssetOption>* Found = SlotOptions.Find(SlotId))
    {
        return *Found;
    }
    return {};
}

const FCharacterParameterDef* UCharacterCustomizationComponent::FindParamDefPtr(FName ParamId) const
{
    if (const int32* Idx = ParamIndexById.Find(ParamId))
    {
        return Parameters.IsValidIndex(*Idx) ? &Parameters[*Idx] : nullptr;
    }
    return nullptr;
}

const FCharacterAssetOption* UCharacterCustomizationComponent::FindOptionPtr(FName SlotId, FName AssetId) const
{
    if (const TArray<FCharacterAssetOption>* List = SlotOptions.Find(SlotId))
    {
        for (const FCharacterAssetOption& Opt : *List)
        {
            if (Opt.Id == AssetId)
            {
                return &Opt;
            }
        }
    }
    return nullptr;
}

UGroomComponent* UCharacterCustomizationComponent::ResolveGroomComponent(FName SlotId) const
{
    if (const TObjectPtr<UGroomComponent>* Found = GroomComponents.Find(SlotId))
    {
        return Found->Get();
    }
    return nullptr;
}

bool UCharacterCustomizationComponent::SetScalarParameter(FName ParamId, float Value)
{
    LoadRegistry(false);
    const FCharacterParameterDef* Def = FindParamDefPtr(ParamId);
    if (!Def || !FMath::IsFinite(Value))
    {
        return false;
    }
    const float Clamped = FMath::Clamp(Value, Def->MinValue, Def->MaxValue);
    State.Scalars.Add(ParamId, Clamped);

    switch (Def->Target)
    {
    case ECustomizationParamTarget::ActorScale:
        ApplyHeightScale(Clamped);
        break;
    case ECustomizationParamTarget::BodyMorph:
    case ECustomizationParamTarget::FaceMorph:
        ApplyBodyAndFaceMorphs();
        if (ParamId == TEXT("body_sex"))
        {
            State.Gender = Clamped < 0.0f ? ECharacterGender::Female : ECharacterGender::Male;
            ApplySkinAndEyeMaterials();
        }
        break;
    case ECustomizationParamTarget::HairMaterial:
        ApplyGroomMaterials();
        break;
    case ECustomizationParamTarget::EyeMaterial:
        ApplySkinAndEyeMaterials();
        break;
    case ECustomizationParamTarget::SkinMaterial:
    case ECustomizationParamTarget::FaceSkinMaterial:
    case ECustomizationParamTarget::TeethMaterial:
        ApplySurfaceMaterialParameter(*Def);
        break;
    }

    BroadcastChanged(ParamId);
    return true;
}

float UCharacterCustomizationComponent::GetScalarParameter(FName ParamId) const
{
    if (const float* Found = State.Scalars.Find(ParamId))
    {
        return *Found;
    }
    if (const FCharacterParameterDef* Def = FindParamDefPtr(ParamId))
    {
        return Def->DefaultValue;
    }
    return 0.0f;
}

bool UCharacterCustomizationComponent::SetGender(ECharacterGender NewGender, bool bApplyGenderDefaults)
{
    LoadRegistry(false);
    State.Gender = NewGender;
    const bool bFemale = NewGender == ECharacterGender::Female;
    State.Scalars.Add(TEXT("body_sex"), bFemale ? -0.90f : 0.85f);

    if (bApplyGenderDefaults)
    {
        // Pick matching gender face base if current dominant base belongs to the opposite gender
        FName DominantBase = NAME_None;
        float BestW = -1.f;
        for (const auto& E : State.FaceBaseWeights)
        {
            if (E.Value > BestW) { BestW = E.Value; DominantBase = E.Key; }
        }
        const FName WantedHint = bFemale ? FName(TEXT("female")) : FName(TEXT("male"));
        bool bNeedsBaseSwitch = true;
        for (const FCharacterAssetOption& Base : FaceBases)
        {
            if (Base.Id == DominantBase && Base.GenderHint == WantedHint)
            {
                bNeedsBaseSwitch = false;
                break;
            }
        }
        if (bNeedsBaseSwitch)
        {
            State.FaceBaseWeights.Reset();
            State.FaceBaseWeights.Add(bFemale ? TEXT("lark") : TEXT("iron"), 1.0f);
        }

        State.Slots.Add(TEXT("eyebrows"), bFemale ? TEXT("slight_arch") : TEXT("natural"));
        State.Slots.Add(TEXT("eyelashes"), bFemale ? TEXT("slight_curl") : TEXT("fine"));
        if (bFemale)
        {
            State.Slots.Add(TEXT("beard"), TEXT("none"));
            State.Slots.Add(TEXT("mustache"), TEXT("none"));
        }
    }

    ApplyAll();
    BroadcastChanged(TEXT("gender"));
    return true;
}

float UCharacterCustomizationComponent::GetHeightScaleMultiplier() const
{
    return 1.0f + 0.10f * FMath::Clamp(GetScalarParameter(TEXT("height")), -1.0f, 1.0f);
}

void UCharacterCustomizationComponent::SetUnderwearMode(ECustomizationUnderwearMode NewMode)
{
    if (State.UnderwearMode == NewMode)
    {
        return;
    }
    State.UnderwearMode = NewMode;
    ApplySkinAndEyeMaterials();
    BroadcastChanged(TEXT("underwear_mode"));
}

void UCharacterCustomizationComponent::SetShowUnderwear(bool bShowTop, bool bShowBottom)
{
    if (!bShowBottom)
    {
        SetUnderwearMode(ECustomizationUnderwearMode::Hidden);
    }
    else
    {
        SetUnderwearMode(bShowTop ? ECustomizationUnderwearMode::TopAndBottom : ECustomizationUnderwearMode::BottomOnly);
    }
}

bool UCharacterCustomizationComponent::SetFaceBaseWeights(const TMap<FName, float>& Weights)
{
    LoadRegistry(false);
    TMap<FName, float> Valid;
    double Sum = 0.0;
    for (const auto& Entry : Weights)
    {
        if (!FMath::IsFinite(Entry.Value) || Entry.Value <= 0.0001f) continue;
        const bool bExists = FaceBases.ContainsByPredicate([Key = Entry.Key](const FCharacterAssetOption& B) { return B.Id == Key; });
        if (!bExists) return false;
        Valid.Add(Entry.Key, Entry.Value);
        Sum += Entry.Value;
    }
    if (Sum > 1.0)
    {
        for (auto& Entry : Valid)
        {
            Entry.Value = static_cast<float>(Entry.Value / Sum);
        }
    }
    State.FaceBaseWeights = MoveTemp(Valid);
    ApplyBodyAndFaceMorphs();
    BroadcastChanged(TEXT("face_bases"));
    return true;
}

bool UCharacterCustomizationComponent::SetFaceBaseBlend(FName BaseA, FName BaseB, float Alpha)
{
    Alpha = FMath::Clamp(Alpha, 0.0f, 1.0f);
    TMap<FName, float> Weights;
    if (!BaseA.IsNone() && (1.0f - Alpha) > 0.001f)
    {
        Weights.FindOrAdd(BaseA) += (1.0f - Alpha);
    }
    if (!BaseB.IsNone() && Alpha > 0.001f)
    {
        Weights.FindOrAdd(BaseB) += Alpha;
    }
    return SetFaceBaseWeights(Weights);
}

bool UCharacterCustomizationComponent::SetAssetSlot(FName SlotId, FName AssetId)
{
    LoadRegistry(false);
    if (!FindOptionPtr(SlotId, AssetId))
    {
        return false;
    }
    State.Slots.Add(SlotId, AssetId);
    if (SlotId == TEXT("skin"))
    {
        ApplySkinAndEyeMaterials();
    }
    else
    {
        ApplyGroomSlot(SlotId);
    }
    BroadcastChanged(SlotId);
    return true;
}

FName UCharacterCustomizationComponent::GetAssetSlot(FName SlotId) const
{
    if (const FName* Found = State.Slots.Find(SlotId))
    {
        return *Found;
    }
    return NAME_None;
}

FName UCharacterCustomizationComponent::CycleAssetSlot(FName SlotId, int32 Delta)
{
    LoadRegistry(false);
    const TArray<FCharacterAssetOption>* List = SlotOptions.Find(SlotId);
    if (!List || List->IsEmpty())
    {
        return NAME_None;
    }
    const FName Current = GetAssetSlot(SlotId);
    int32 CurIdx = 0;
    for (int32 i = 0; i < List->Num(); ++i)
    {
        if ((*List)[i].Id == Current)
        {
            CurIdx = i;
            break;
        }
    }
    const int32 NextIdx = (CurIdx + Delta % List->Num() + List->Num()) % List->Num();
    SetAssetSlot(SlotId, (*List)[NextIdx].Id);
    return (*List)[NextIdx].Id;
}

void UCharacterCustomizationComponent::SetHairColor(FLinearColor Color)
{
    const FLinearColor HSV = Color.LinearRGBToHSV();
    const float Luma = FMath::Clamp(0.299f * Color.R + 0.587f * Color.G + 0.114f * Color.B, 0.f, 1.f);
    const bool bGrey = HSV.G < 0.16f && Luma > 0.35f;
    const float Melanin = bGrey ? 0.45f : FMath::Clamp(1.0f - FMath::Pow(Luma, 0.65f) * 0.85f, 0.12f, 0.96f);
    const float Redness = bGrey ? 0.12f : FMath::Clamp((Color.R - Color.B) * 1.4f, 0.05f, 0.80f);
    const float White = bGrey ? FMath::Clamp((Luma - 0.30f) * 1.4f, 0.25f, 0.88f) : 0.0f;

    State.Scalars.Add(TEXT("hair_melanin"), Melanin);
    State.Scalars.Add(TEXT("hair_redness"), Redness);
    State.Scalars.Add(TEXT("hair_white"), White);
    ApplyGroomMaterials();
    BroadcastChanged(TEXT("hair_color"));
}

void UCharacterCustomizationComponent::SetFacialHairColorOverrideEnabled(bool bEnabled)
{
    State.bOverrideFacialHairColor = bEnabled;
    ApplyGroomMaterials();
    BroadcastChanged(TEXT("override_facial_hair_color"));
}

void UCharacterCustomizationComponent::SetEyebrowColorOverrideEnabled(bool bEnabled)
{
    State.bOverrideEyebrowColor = bEnabled;
    ApplyGroomMaterials();
    BroadcastChanged(TEXT("override_eyebrow_color"));
}

void UCharacterCustomizationComponent::SetEyeColor(FLinearColor Color)
{
    const FLinearColor HSV = Color.LinearRGBToHSV();
    // MetaHuman M_EyeRefractive Iris Primary Color Hue is shifted relative to RGB HSV (~0.14 blue, ~0.34 green, ~0.55 brown)
    const float MHHue = FMath::Fmod(1.0f - (HSV.R / 360.f) + 0.68f, 1.0f);
    State.Scalars.Add(TEXT("eye_hue"), FMath::Clamp(MHHue, 0.f, 1.f));
    State.Scalars.Add(TEXT("eye_value"), FMath::Clamp(HSV.B * 0.85f, 0.12f, 0.78f));
    ApplySkinAndEyeMaterials();
    BroadcastChanged(TEXT("eye_color"));
}

bool UCharacterCustomizationComponent::SetRightEyeColor(float Hue, float Value)
{
    LoadRegistry(false);
    const FCharacterParameterDef* HueDef = FindParamDefPtr(TEXT("eye_right_hue"));
    const FCharacterParameterDef* ValueDef = FindParamDefPtr(TEXT("eye_right_value"));
    if (!HueDef || !ValueDef || !FMath::IsFinite(Hue) || !FMath::IsFinite(Value))
    {
        return false;
    }
    State.Scalars.Add(HueDef->Id, FMath::Clamp(Hue, HueDef->MinValue, HueDef->MaxValue));
    State.Scalars.Add(ValueDef->Id, FMath::Clamp(Value, ValueDef->MinValue, ValueDef->MaxValue));
    SetRightEyeColorOverrideEnabled(true);
    return true;
}

void UCharacterCustomizationComponent::SetRightEyeColorOverrideEnabled(bool bEnabled)
{
    State.bOverrideRightEyeColor = bEnabled;
    ApplySkinAndEyeMaterials();
    BroadcastChanged(TEXT("override_right_eye_color"));
}

void UCharacterCustomizationComponent::SetHiddenBodyZonesMask(int32 ZoneBitmask)
{
    ZoneBitmask &= BodyVisibilityMaskData::AllZones;
    if (State.HiddenBodyZonesMask == ZoneBitmask) return;

    State.HiddenBodyZonesMask = ZoneBitmask;
    if (BodyMesh)
    {
        if (UMaterialInstanceDynamic* BodyMID = Cast<UMaterialInstanceDynamic>(BodyMesh->GetMaterial(0)))
        {
            ApplyBodyVisibilityMask(BodyMID);
        }
        else if (ZoneBitmask != 0 && !BodyVisibilityZoneMapPath.IsEmpty())
        {
            ApplySkinAndEyeMaterials();
        }
    }
    BroadcastChanged(HiddenBodyZonesField);
}

void UCharacterCustomizationComponent::SetBodyZoneHidden(EBodyVisibilityZone Zone, bool bHidden)
{
    const int32 Bits = static_cast<int32>(Zone);
    SetHiddenBodyZonesMask(bHidden ? State.HiddenBodyZonesMask | Bits : State.HiddenBodyZonesMask & ~Bits);
}

bool UCharacterCustomizationComponent::IsBodyZoneHidden(EBodyVisibilityZone Zone) const
{
    const int32 Bits = static_cast<int32>(Zone);
    return Bits != 0 && (State.HiddenBodyZonesMask & Bits) == Bits;
}

void UCharacterCustomizationComponent::ClearHiddenBodyZones()
{
    SetHiddenBodyZonesMask(0);
}

USkeletalMeshComponent* UCharacterCustomizationComponent::AttachOutfitSlot(FName SlotId, USkeletalMesh* Mesh,
    int32 HiddenBodyZonesMask, bool bHideTopUnderwear, bool bHideHair)
{
    AActor* Owner = GetOwner();
    if (SlotId.IsNone() || !BodyMesh || !Owner)
    {
        return nullptr;
    }
    if (!Mesh)
    {
        DetachOutfitSlot(SlotId);
        return nullptr;
    }

    FOutfitSlot& Slot = OutfitSlots.FindOrAdd(SlotId);
    USkeletalMeshComponent* Outfit = Slot.Component.Get();
    if (!Outfit)
    {
        Outfit = NewObject<USkeletalMeshComponent>(Owner, NAME_None, RF_Transient);
        Outfit->SetupAttachment(BodyMesh);
        Outfit->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Outfit->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
        Outfit->bEnableUpdateRateOptimizations = false;
        Slot.Component = Outfit;
    }
    Slot.HiddenBodyZonesMask = HiddenBodyZonesMask;
    Slot.bHideTopUnderwear = bHideTopUnderwear;
    Slot.bHideHair = bHideHair;
    Outfit->SetSkeletalMeshAsset(Mesh);
    Outfit->SetLeaderPoseComponent(BodyMesh);
    if (!Outfit->IsRegistered())
    {
        Outfit->RegisterComponent();
    }
    ApplyBodyAndFaceMorphs();
    RefreshOutfitAppearance();
    BroadcastChanged(SlotId);
    return GetOutfitSlotMeshComponent(SlotId);
}

bool UCharacterCustomizationComponent::DetachOutfitSlot(FName SlotId)
{
    FOutfitSlot Slot;
    if (!OutfitSlots.RemoveAndCopyValue(SlotId, Slot))
    {
        return false;
    }
    if (USkeletalMeshComponent* Outfit = Slot.Component.Get())
    {
        MorphFollowers.Remove(Outfit);
        Outfit->SetLeaderPoseComponent(nullptr);
        Outfit->SetSkeletalMeshAsset(nullptr);
        Outfit->SetVisibility(false);
        Outfit->DestroyComponent();
    }
    RefreshOutfitAppearance();
    BroadcastChanged(SlotId);
    return true;
}

void UCharacterCustomizationComponent::ClearOutfitSlots()
{
    TArray<FName> SlotIds;
    OutfitSlots.GetKeys(SlotIds);
    for (FName SlotId : SlotIds)
    {
        DetachOutfitSlot(SlotId);
    }
}

USkeletalMeshComponent* UCharacterCustomizationComponent::GetOutfitSlotMeshComponent(FName SlotId) const
{
    const FOutfitSlot* Slot = OutfitSlots.Find(SlotId);
    return Slot ? Slot->Component.Get() : nullptr;
}

int32 UCharacterCustomizationComponent::GetEffectiveHiddenBodyZonesMask() const
{
    int32 Mask = State.HiddenBodyZonesMask;
    for (const auto& Entry : OutfitSlots)
    {
        if (Entry.Value.Component.IsValid())
        {
            Mask |= Entry.Value.HiddenBodyZonesMask;
        }
    }
    return Mask & BodyVisibilityMaskData::AllZones;
}

bool UCharacterCustomizationComponent::ShouldHideOutfitHair() const
{
    return Algo::AnyOf(OutfitSlots, [](const auto& Entry)
    {
        return Entry.Value.bHideHair && Entry.Value.Component.IsValid();
    });
}

void UCharacterCustomizationComponent::RefreshOutfitAppearance()
{
    ApplySkinAndEyeMaterials();
    if (UGroomComponent* Hair = ResolveGroomComponent(TEXT("hair")))
    {
        Hair->SetVisibility(Hair->GroomAsset != nullptr && !ShouldHideOutfitHair());
    }
}

void UCharacterCustomizationComponent::SetSkinTint(FLinearColor Tint)
{
    State.SkinTint = SanitizeSkinTint(Tint);
    ApplySkinAndEyeMaterials();
    BroadcastChanged(TEXT("skin_tint"));
}

bool UCharacterCustomizationComponent::ApplyPreset(FName PresetId)
{
    LoadRegistry(false);
    const FCharacterPresetDef* Found = Presets.FindByPredicate([PresetId](const FCharacterPresetDef& P) { return P.Id == PresetId; });
    if (!Found)
    {
        return false;
    }

    // Reset all scalars to registry defaults first so previous character's tweaks don't leak
    for (const FCharacterParameterDef& Def : Parameters)
    {
        State.Scalars.Add(Def.Id, Def.DefaultValue);
    }
    State.Gender = Found->Gender;
    State.FaceBaseWeights = Found->FaceBases;
    for (const auto& Entry : Found->Slots)
    {
        State.Slots.Add(Entry.Key, Entry.Value);
    }
    for (const auto& Entry : Found->Scalars)
    {
        if (const FCharacterParameterDef* Def = FindParamDefPtr(Entry.Key))
        {
            State.Scalars.Add(Entry.Key, FMath::Clamp(Entry.Value, Def->MinValue, Def->MaxValue));
        }
    }
    State.SkinTint = FLinearColor::White;
    State.Weathering = FCharacterWeatheringState();
    State.HiddenBodyZonesMask = 0;
    State.bOverrideFacialHairColor = false;
    State.bOverrideEyebrowColor = false;
    State.bOverrideRightEyeColor = false;
    ApplyAll();
    BroadcastChanged(PresetId);
    return true;
}

void UCharacterCustomizationComponent::ResetToDefaults()
{
    LoadRegistry(false);
    State = FCharacterCustomizationState();
    State.Gender = ECharacterGender::Male;
    PopulateMissingStateDefaults(State);
    ApplyAll();
    BroadcastChanged(TEXT("reset"));
}

void UCharacterCustomizationComponent::ResetCategory(FName Category)
{
    LoadRegistry(false);
    for (const FCharacterParameterDef& Def : Parameters)
    {
        if (Def.Category == Category)
        {
            State.Scalars.Add(Def.Id, Def.DefaultValue);
        }
    }
    if (Category == TEXT("FacialHairColor")) State.bOverrideFacialHairColor = false;
    if (Category == TEXT("EyebrowColor")) State.bOverrideEyebrowColor = false;
    if (Category == TEXT("RightEyeColor")) State.bOverrideRightEyeColor = false;
    ApplyAll();
    BroadcastChanged(Category);
}

bool UCharacterCustomizationComponent::ResetRegion(FName RegionId)
{
    if (!LoadRegistry(false)) return false;
    if (RegionId == TEXT("face"))
    {
        ResetFace();
        return true;
    }
    if (RegionId == TEXT("Body"))
    {
        ResetBody();
        return true;
    }
    if (RegionId == TEXT("hair"))
    {
        ApplySectionScalars(ECustomizationSection::HairAndStyle, nullptr);
        State.bOverrideFacialHairColor = false;
        State.bOverrideEyebrowColor = false;
        ApplyGroomMaterials();
        BroadcastChanged(RegionId);
        return true;
    }

    static const TMap<FName, FName> Aliases = {
        { TEXT("eyes"), TEXT("FaceEyes") }, { TEXT("brows"), TEXT("FaceBrows") },
        { TEXT("nose"), TEXT("FaceNose") }, { TEXT("mouth"), TEXT("FaceMouth") },
        { TEXT("contour"), TEXT("FaceContour") }
    };
    const FName* Alias = Aliases.Find(RegionId);
    const FName Category = Alias ? *Alias : RegionId;
    if (!Parameters.ContainsByPredicate([Category](const FCharacterParameterDef& Def) { return Def.Category == Category; }))
    {
        return false;
    }
    ResetCategory(Category);
    return true;
}

void UCharacterCustomizationComponent::ResetFace()
{
    if (!LoadRegistry(false)) return;
    ApplySectionScalars(ECustomizationSection::Face, nullptr);
    for (const FCharacterParameterDef& Def : Parameters)
    {
        if (Def.Target == ECustomizationParamTarget::SkinMaterial)
            State.Scalars.Add(Def.Id, Def.DefaultValue);
    }
    State.FaceBaseWeights.Reset();
    NormalizeFaceBases(State);
    State.bOverrideRightEyeColor = false;
    ApplyBodyAndFaceMorphs();
    ApplySkinAndEyeMaterials();
    BroadcastChanged(TEXT("face"));
}

void UCharacterCustomizationComponent::ResetBody()
{
    if (!LoadRegistry(false)) return;
    State.HiddenBodyZonesMask = 0;
    ApplySectionScalars(ECustomizationSection::Body, nullptr);
    ApplyHeightScale(GetScalarParameter(TEXT("height")));
    ApplyBodyAndFaceMorphs();
    ApplySkinAndEyeMaterials();
    BroadcastChanged(TEXT("body"));
}

bool UCharacterCustomizationComponent::ApplyFacePreset(FName PresetId)
{
    return ApplySectionPreset(PresetId, ECustomizationSection::Face);
}

bool UCharacterCustomizationComponent::ApplyBodyPreset(FName PresetId)
{
    return ApplySectionPreset(PresetId, ECustomizationSection::Body);
}

bool UCharacterCustomizationComponent::ApplySectionPreset(FName PresetId, ECustomizationSection Section)
{
    if (!LoadRegistry(false)) return false;
    const FCharacterPresetDef* Preset = Presets.FindByPredicate([PresetId](const FCharacterPresetDef& P) { return P.Id == PresetId; });
    if (!Preset) return false;

    ApplySectionScalars(Section, Preset);
    if (Section == ECustomizationSection::Face)
    {
        State.FaceBaseWeights = Preset->FaceBases;
        NormalizeFaceBases(State);
        State.bOverrideRightEyeColor = Preset->Scalars.Contains(TEXT("eye_right_hue"))
            || Preset->Scalars.Contains(TEXT("eye_right_value"));
    }
    else
    {
        ApplyHeightScale(GetScalarParameter(TEXT("height")));
    }
    ApplyBodyAndFaceMorphs();
    ApplySkinAndEyeMaterials();
    BroadcastChanged(PresetId);
    return true;
}

void UCharacterCustomizationComponent::ApplySectionScalars(ECustomizationSection Section, const FCharacterPresetDef* Preset)
{
    for (const FCharacterParameterDef& Def : Parameters)
    {
        if (GetScalarSection(Def) != Section) continue;
        const float* PresetValue = Preset ? Preset->Scalars.Find(Def.Id) : nullptr;
        float Value = PresetValue && FMath::IsFinite(*PresetValue) ? *PresetValue : Def.DefaultValue;
        if (Def.Id == TEXT("body_sex") && !PresetValue)
        {
            Value = State.Gender == ECharacterGender::Female ? -0.90f : 0.85f;
        }
        Value = FMath::Clamp(Value, Def.MinValue, Def.MaxValue);
        State.Scalars.Add(Def.Id, Value);
        if (Def.Id == TEXT("body_sex") && PresetValue)
        {
            State.Gender = GenderFromBodySex(Value);
        }
    }
}

bool UCharacterCustomizationComponent::RandomizeAppearance(int32 Seed, ECharacterGender Gender, EMedievalNpcArchetype Archetype)
{
    if (!LoadRegistry(false)) return false;

    FRandomStream Stream(Seed);
    if (Archetype == EMedievalNpcArchetype::Any)
    {
        Archetype = static_cast<EMedievalNpcArchetype>(Stream.RandRange(
            static_cast<int32>(EMedievalNpcArchetype::Peasant), static_cast<int32>(EMedievalNpcArchetype::Bandit)));
    }
    const bool bFemale = Gender == ECharacterGender::Female;
    const bool bElder = Archetype == EMedievalNpcArchetype::Elder;
    const bool bMonk = Archetype == EMedievalNpcArchetype::Monk;
    const bool bNoble = Archetype == EMedievalNpcArchetype::Noble;

    struct FBodyProfile
    {
        float WeightLow, WeightHigh, Muscle, Shoulders, Height, Abdomen;
    };
    static constexpr FBodyProfile Profiles[] = {
        { -0.42f, 0.48f,  0.18f,  0.04f, -0.08f, 0.05f }, // Peasant
        { -0.14f, 0.30f,  0.52f,  0.40f,  0.24f, -0.10f }, // Guard
        {  0.02f, 0.52f,  0.04f,  0.02f,  0.08f, 0.20f }, // Noble
        { -0.40f, 0.02f, -0.30f, -0.17f, -0.21f, 0.15f }, // Elder
        { -0.08f, 0.53f, -0.06f, -0.02f, -0.05f, 0.22f }, // Monk
        { -0.48f, 0.04f,  0.29f,  0.05f, -0.03f, -0.15f } // Bandit
    };
    const int32 ProfileIndex = static_cast<int32>(Archetype) - static_cast<int32>(EMedievalNpcArchetype::Peasant);
    if (ProfileIndex < 0 || ProfileIndex >= UE_ARRAY_COUNT(Profiles)
        || (Gender != ECharacterGender::Male && Gender != ECharacterGender::Female))
    {
        return false;
    }
    const FBodyProfile& Profile = Profiles[ProfileIndex];

    FCharacterCustomizationState Generated;
    Generated.Gender = Gender;
    Generated.UnderwearMode = State.UnderwearMode;
    Generated.HiddenBodyZonesMask = State.HiddenBodyZonesMask;
    TArray<FName> BasePool;
    const FName GenderHint(bFemale ? TEXT("female") : TEXT("male"));
    for (const FCharacterAssetOption& Base : FaceBases)
    {
        if (Base.GenderHint == GenderHint) BasePool.Add(Base.Id);
    }
    if (BasePool.IsEmpty()) return false;
    const FName ElderBase(bFemale ? TEXT("rowan") : TEXT("ash"));
    const FName FirstBase = bElder && BasePool.Contains(ElderBase) && Stream.FRand() < 0.75f
        ? ElderBase : BasePool[Stream.RandRange(0, BasePool.Num() - 1)];
    BasePool.RemoveSingle(FirstBase);
    float SecondWeight = 0.0f;
    if (!BasePool.IsEmpty() && Stream.FRand() < 0.65f)
    {
        const FName SecondBase = BasePool[Stream.RandRange(0, BasePool.Num() - 1)];
        SecondWeight = Stream.FRandRange(0.15f, 0.45f);
        Generated.FaceBaseWeights.Add(SecondBase, SecondWeight);
    }
    Generated.FaceBaseWeights.Add(FirstBase, 1.0f - SecondWeight);

    const auto Set = [&Generated](FName Id, float Value) { Generated.Scalars.Add(Id, Value); };
    for (const FCharacterParameterDef& Def : Parameters)
    {
        if (Def.Target == ECustomizationParamTarget::FaceMorph)
            Set(Def.Id, Stream.FRandRange(-0.55f, Def.Id == TEXT("cheekbones") ? 0.45f : 0.55f));
        else if (Def.Category == TEXT("Body") && Def.Target == ECustomizationParamTarget::BodyMorph)
            Set(Def.Id, Stream.FRandRange(-0.23f, 0.23f));
    }
    Set(TEXT("body_sex"), Stream.FRandRange(0.55f, 1.0f) * (bFemale ? -1.0f : 1.0f));
    Set(TEXT("weight"), Stream.FRandRange(Profile.WeightLow, Profile.WeightHigh));
    Set(TEXT("height"), Profile.Height + Stream.FRandRange(-0.39f, 0.39f));
    Set(TEXT("muscle"), Profile.Muscle + Stream.FRandRange(-0.16f, 0.16f));
    Set(TEXT("shoulders"), Profile.Shoulders + Stream.FRandRange(-0.18f, 0.18f));
    Set(TEXT("abdomen"), Profile.Abdomen + Stream.FRandRange(-0.12f, 0.12f));

    const auto Pick = [this, &Stream](FName Slot, std::initializer_list<const TCHAR*> Candidates, FName& Selected)
    {
        TArray<FName> Available;
        for (const TCHAR* Candidate : Candidates)
        {
            if (const FCharacterAssetOption* Option = FindOptionPtr(Slot, FName(Candidate)))
                Available.Add(Option->Id);
        }
        if (Available.IsEmpty()) return false;
        Selected = Available[Stream.RandRange(0, Available.Num() - 1)];
        return true;
    };

    FName Hair, Beard, Mustache, Brows, Lashes, Skin;
    bool bHasHair = false;
    if (bFemale)
    {
        bHasHair = Pick(TEXT("hair"), { TEXT("long_straight"), TEXT("low_ponytail"), TEXT("updo"), TEXT("updo_braids"),
            TEXT("bob_straight"), TEXT("bob_messy"), TEXT("bob_curly"), TEXT("layered_mid"),
            TEXT("twisted_braids"), TEXT("cornrows"), TEXT("afro_curly") }, Hair);
    }
    else
    {
        if (bMonk)
            bHasHair = Pick(TEXT("hair"), { TEXT("hair_loss"), TEXT("hair_loss"), TEXT("balding_stubble"), TEXT("none"), TEXT("bob_layered") }, Hair);
        else if (bElder && Stream.FRand() < 0.8f)
            bHasHair = Pick(TEXT("hair"), { TEXT("recede_messy"), TEXT("hair_loss"), TEXT("balding_stubble"),
                TEXT("none"), TEXT("layered_mid"), TEXT("low_ponytail") }, Hair);
        else if (bNoble && Stream.FRand() < 0.8f)
            bHasHair = Pick(TEXT("hair"), { TEXT("slick_back"), TEXT("layered_mid"), TEXT("bob_straight"),
                TEXT("low_ponytail"), TEXT("short_messy") }, Hair);
        if (!bHasHair && !bMonk)
            bHasHair = Pick(TEXT("hair"), { TEXT("short_messy"), TEXT("layered_mid"), TEXT("long_straight"), TEXT("messy_clumps"),
                TEXT("low_ponytail"), TEXT("bob_straight"), TEXT("bob_messy"), TEXT("bob_curly"), TEXT("bob_layered"),
                TEXT("slick_back"), TEXT("recede_messy"), TEXT("hair_loss"), TEXT("balding_stubble"), TEXT("buzz_cut"),
                TEXT("afro_curly"), TEXT("twisted_braids"), TEXT("none") }, Hair);
    }
    bool bHasBeard = false;
    if (bFemale)
        bHasBeard = Pick(TEXT("beard"), { TEXT("none") }, Beard);
    else if (bMonk)
        bHasBeard = Pick(TEXT("beard"), { TEXT("none"), TEXT("none"), TEXT("stubble_short") }, Beard);
    else if (bNoble)
        bHasBeard = Pick(TEXT("beard"), { TEXT("none"), TEXT("none"), TEXT("full_short"), TEXT("goatee_pointed") }, Beard);
    else
        bHasBeard = Pick(TEXT("beard"), { TEXT("none"), TEXT("stubble_short"), TEXT("stubble_med"), TEXT("full_short"),
            TEXT("full_long"), TEXT("messy_long"), TEXT("uneven"), TEXT("curly_med"), TEXT("goatee_pointed"),
            TEXT("goatee_wavy"), TEXT("goatee_scraggly") }, Beard);

    bool bHasMustache = false;
    if (bFemale || (bMonk && Beard.IsNone()))
        bHasMustache = Pick(TEXT("mustache"), { TEXT("none") }, Mustache);
    else if (bNoble)
        bHasMustache = Pick(TEXT("mustache"), { TEXT("none"), TEXT("handlebar") }, Mustache);
    else if (Beard.IsNone() || Beard == TEXT("stubble_short") || Beard == TEXT("stubble_med") || Beard == TEXT("uneven"))
        bHasMustache = Pick(TEXT("mustache"), { TEXT("none"), TEXT("stubble") }, Mustache);
    else if (Beard == TEXT("messy_long") || Beard == TEXT("goatee_scraggly"))
        bHasMustache = Pick(TEXT("mustache"), { TEXT("messy"), TEXT("scraggly"), TEXT("stubble"), TEXT("none") }, Mustache);
    else
        bHasMustache = Pick(TEXT("mustache"), { TEXT("full"), TEXT("wavy"), TEXT("stubble"), TEXT("none") }, Mustache);

    const auto* Skins = SlotOptions.Find(TEXT("skin"));
    if (!bHasHair || !bHasBeard || !bHasMustache || !Skins || Skins->IsEmpty()
        || !Pick(TEXT("eyebrows"), { TEXT("natural"), TEXT("thick"), TEXT("fine"), TEXT("unruly"), TEXT("slight_arch") }, Brows)
        || !Pick(TEXT("eyelashes"), { TEXT("fine"), TEXT("slight_curl") }, Lashes))
    {
        return false;
    }
    Skin = (*Skins)[Stream.RandRange(0, Skins->Num() - 1)].Id;
    if (bElder && FindOptionPtr(TEXT("skin"), TEXT("weathered")) && Stream.FRand() < 0.70f)
        Skin = TEXT("weathered");
    Generated.Slots = { { TEXT("skin"), Skin }, { TEXT("hair"), Hair }, { TEXT("beard"), Beard },
        { TEXT("mustache"), Mustache }, { TEXT("eyebrows"), Brows }, { TEXT("eyelashes"), Lashes } };

    const float Melanin = Stream.FRandRange(0.16f, 0.98f);
    const float Redness = Stream.FRand() < 0.12f ? Stream.FRandRange(0.46f, 0.68f) : Stream.FRandRange(0.08f, 0.37f);
    const float White = bElder ? Stream.FRandRange(0.55f, 0.95f) : Stream.FRandRange(0.0f, 0.07f);
    Set(TEXT("hair_melanin"), Melanin);
    Set(TEXT("hair_redness"), Redness);
    Set(TEXT("hair_white"), White);
    Set(TEXT("hair_roughness"), Stream.FRandRange(0.34f, 0.65f));
    if (!bFemale && (!Beard.IsNone() || !Mustache.IsNone()) && Stream.FRand() < 0.22f)
    {
        Generated.bOverrideFacialHairColor = true;
        Set(TEXT("facial_hair_melanin"), Melanin + Stream.FRandRange(-0.08f, 0.08f));
        Set(TEXT("facial_hair_redness"), Redness + Stream.FRandRange(0.06f, 0.19f));
        Set(TEXT("facial_hair_white"), White + Stream.FRandRange(0.03f, bElder ? 0.15f : 0.10f));
    }

    static constexpr float EyeHues[] = { 0.14f, 0.34f, 0.55f };
    const auto SetIris = [&Stream, &Set](int32 Color, FName HueId, FName ValueId)
    {
        Set(HueId, EyeHues[Color] + Stream.FRandRange(-0.025f, 0.025f));
        Set(ValueId, Color == 2 ? Stream.FRandRange(0.16f, 0.40f) : Stream.FRandRange(0.40f, 0.65f));
    };
    const int32 IrisColor = Stream.RandRange(0, 2);
    SetIris(IrisColor, TEXT("eye_hue"), TEXT("eye_value"));
    if (Stream.FRand() < 0.05f)
    {
        Generated.bOverrideRightEyeColor = true;
        SetIris((IrisColor + Stream.RandRange(1, 2)) % 3, TEXT("eye_right_hue"), TEXT("eye_right_value"));
    }

    const bool bWeatheredEyes = bElder || Archetype == EMedievalNpcArchetype::Bandit;
    const bool bIrritatedEyes = bWeatheredEyes && Stream.FRand() < 0.30f;
    for (const TCHAR* Side : { TEXT("eye_left_"), TEXT("eye_right_") })
    {
        const FString Prefix(Side);
        Set(FName(*(Prefix + TEXT("iris_size"))), Stream.FRandRange(0.156f, 0.174f));
        Set(FName(*(Prefix + TEXT("pupil_dilation"))), Stream.FRandRange(0.85f, 1.06f));
        Set(FName(*(Prefix + TEXT("iris_saturation"))), Stream.FRandRange(1.15f, 1.72f));
        if (bIrritatedEyes)
        {
            Set(FName(*(Prefix + TEXT("sclera_redness"))), Stream.FRandRange(0.19f, 0.28f));
            Set(FName(*(Prefix + TEXT("sclera_veins"))), Stream.FRandRange(0.04f, 0.18f));
            Set(FName(*(Prefix + TEXT("sclera_yellowing"))), Stream.FRandRange(0.03f, 0.18f));
        }
    }
    if (bWeatheredEyes && Stream.FRand() < 0.125f)
    {
        const FName CloudyEye = Stream.RandRange(0, 1) == 0 ? TEXT("eye_left_cloudiness") : TEXT("eye_right_cloudiness");
        Set(CloudyEye, Stream.FRandRange(0.12f, 0.38f));
    }

    const bool bWornTeeth = bWeatheredEyes || Archetype == EMedievalNpcArchetype::Peasant;
    Set(TEXT("teeth_yellowing"), Stream.FRandRange(bWornTeeth ? 0.25f : 0.03f, bNoble ? 0.18f : 0.65f));
    Set(TEXT("teeth_wear"), Stream.FRandRange(bWornTeeth ? 0.04f : 0.01f, bNoble ? 0.04f : 0.12f));

    PopulateMissingStateDefaults(Generated);
    State = MoveTemp(Generated);
    ApplyAll();
    BroadcastChanged(TEXT("randomize"));
    return true;
}

void UCharacterCustomizationComponent::NormalizeFaceBases(FCharacterCustomizationState& TargetState) const
{
    TMap<FName, float> CleanBases;
    double BaseSum = 0.0;
    for (const auto& Entry : TargetState.FaceBaseWeights)
    {
        if (!FMath::IsFinite(Entry.Value) || Entry.Value <= 0.0001f)
        {
            continue;
        }
        const bool bValidBase = FaceBases.ContainsByPredicate([Key = Entry.Key](const FCharacterAssetOption& B) { return B.Id == Key; });
        if (!bValidBase)
        {
            UE_LOG(LogTemp, Warning, TEXT("Customization state references unknown face base '%s'; ignoring."), *Entry.Key.ToString());
            continue;
        }
        CleanBases.Add(Entry.Key, Entry.Value);
        BaseSum += Entry.Value;
    }
    if (BaseSum > 1.0)
    {
        for (auto& Entry : CleanBases)
        {
            Entry.Value = static_cast<float>(Entry.Value / BaseSum);
        }
    }
    if (CleanBases.IsEmpty() && !FaceBases.IsEmpty())
    {
        const FName PreferredId = (TargetState.Gender == ECharacterGender::Female) ? FName(TEXT("lark")) : FName(TEXT("iron"));
        const bool bHasPreferred = FaceBases.ContainsByPredicate([PreferredId](const FCharacterAssetOption& B) { return B.Id == PreferredId; });
        CleanBases.Add(bHasPreferred ? PreferredId : FaceBases[0].Id, 1.0f);
    }
    TargetState.FaceBaseWeights = MoveTemp(CleanBases);
}

void UCharacterCustomizationComponent::PopulateMissingStateDefaults(FCharacterCustomizationState& TargetState) const
{
    TargetState.SchemaVersion = GCurrentCustomizationSchemaVersion;

    // 1. Clamp & fill all registered scalar parameters
    for (const FCharacterParameterDef& Def : Parameters)
    {
        const float* Existing = TargetState.Scalars.Find(Def.Id);
        const float Raw = (Existing && FMath::IsFinite(*Existing)) ? *Existing : Def.DefaultValue;
        TargetState.Scalars.Add(Def.Id, FMath::Clamp(Raw, Def.MinValue, Def.MaxValue));
    }

    NormalizeFaceBases(TargetState);

    // 3. Validate & backfill all registered asset slots
    auto EnsureValidSlot = [this, &TargetState](FName SlotId, FName PreferredFallback)
    {
        if (const FName* Existing = TargetState.Slots.Find(SlotId))
        {
            if (FindOptionPtr(SlotId, *Existing))
            {
                return;
            }
            UE_LOG(LogTemp, Warning, TEXT("Customization slot '%s' has unknown/removed asset '%s'; falling back to default."),
                *SlotId.ToString(), *Existing->ToString());
        }
        if (FindOptionPtr(SlotId, PreferredFallback))
        {
            TargetState.Slots.Add(SlotId, PreferredFallback);
        }
        else if (const TArray<FCharacterAssetOption>* List = SlotOptions.Find(SlotId); List && !List->IsEmpty())
        {
            TargetState.Slots.Add(SlotId, (*List)[0].Id);
        }
    };
    EnsureValidSlot(TEXT("skin"), TEXT("fair"));
    EnsureValidSlot(TEXT("hair"), TEXT("short_messy"));
    EnsureValidSlot(TEXT("beard"), TEXT("none"));
    EnsureValidSlot(TEXT("mustache"), TEXT("none"));
    EnsureValidSlot(TEXT("eyebrows"), TEXT("natural"));
    EnsureValidSlot(TEXT("eyelashes"), TEXT("fine"));

    TargetState.SkinTint = SanitizeSkinTint(TargetState.SkinTint);
    TargetState.HiddenBodyZonesMask &= BodyVisibilityMaskData::AllZones;
}

bool UCharacterCustomizationComponent::ApplyState(const FCharacterCustomizationState& NewState)
{
    LoadRegistry(false);
    State = NewState;
    PopulateMissingStateDefaults(State);
    ApplyAll();
    BroadcastChanged(TEXT("state"));
    return true;
}

void UCharacterCustomizationComponent::ApplyAll()
{
    bWeatheringMasksDirty = true;
    ApplyHeightScale(GetScalarParameter(TEXT("height")));
    ApplyBodyAndFaceMorphs();
    for (const FName SlotId : { FName(TEXT("hair")), FName(TEXT("beard")), FName(TEXT("mustache")), FName(TEXT("eyebrows")), FName(TEXT("eyelashes")) })
    {
        ApplyGroomSlot(SlotId, false);
    }
    ApplySkinAndEyeMaterials();
    ApplyGroomMaterials();
}

void UCharacterCustomizationComponent::ComputeEffectiveBodyScalars(
    const TMap<FName, float>& RawScalars,
    TMap<FName, float>& OutEffectiveScalars)
{
    OutEffectiveScalars = RawScalars;
    auto GetRaw = [&RawScalars](FName Key) -> float
    {
        return FMath::Clamp(RawScalars.FindRef(Key), -1.0f, 1.0f);
    };

    const float Weight = GetRaw(TEXT("weight"));
    const float Muscle = GetRaw(TEXT("muscle"));
    const float Chest = GetRaw(TEXT("chest"));
    const float Waist = GetRaw(TEXT("waist"));
    const float Abdomen = GetRaw(TEXT("abdomen"));
    const float Neck = GetRaw(TEXT("neck"));
    const float Shoulders = GetRaw(TEXT("shoulders"));
    const float BodySex = GetRaw(TEXT("body_sex"));

    const float WPos = FMath::Max(0.f, Weight);
    const float WNeg = FMath::Max(0.f, -Weight);
    const float MPos = FMath::Max(0.f, Muscle);
    float MNeg = FMath::Max(0.f, -Muscle);
    const float ShPos = FMath::Max(0.f, Shoulders);
    const float ShNeg = FMath::Max(0.f, -Shoulders);

    // 1. Midsection positive budget: prevent weight + waist + abdomen from triple-stacking into a horizontal disc
    if (Waist > 0.f || Abdomen > 0.f)
    {
        const float WaPos = FMath::Max(0.f, Waist);
        const float AbPos = FMath::Max(0.f, Abdomen);
        const float ExtraMid = WaPos + AbPos;
        const float MaxExtra = FMath::Lerp(1.30f, 0.72f, WPos);
        if (ExtraMid > MaxExtra && ExtraMid > 1e-4f)
        {
            const float Scale = MaxExtra / ExtraMid;
            if (Waist > 0.f) OutEffectiveScalars.Add(TEXT("waist"), WaPos * Scale);
            if (Abdomen > 0.f) OutEffectiveScalars.Add(TEXT("abdomen"), AbPos * Scale);
        }
    }

    // 2. Midsection negative budget: prevent concave skeletal pinch when weight + waist + abdomen are all at -1.0
    if (Waist < 0.f || Abdomen < 0.f)
    {
        const float WaNeg = FMath::Max(0.f, -Waist);
        const float AbNeg = FMath::Max(0.f, -Abdomen);
        const float ExtraNeg = WaNeg + AbNeg;
        const float MaxExtraNeg = FMath::Lerp(1.25f, 0.65f, WNeg);
        if (ExtraNeg > MaxExtraNeg && ExtraNeg > 1e-4f)
        {
            const float Scale = MaxExtraNeg / ExtraNeg;
            if (Waist < 0.f) OutEffectiveScalars.Add(TEXT("waist"), -(WaNeg * Scale));
            if (Abdomen < 0.f) OutEffectiveScalars.Add(TEXT("abdomen"), -(AbNeg * Scale));
        }
    }

    // 3a. Upper torso / chest positive budget: keep moderate combos untouched (e.g. W=0.65 M=0.58 Ch=0.54)
    //     while preventing extreme weight + muscle + chest (and heavy female bust) from folding/ballooning
    if (Chest > 0.f)
    {
        float MaxChest = FMath::Clamp(1.80f - 0.55f * WPos - 0.55f * MPos, 0.48f, 1.0f);
        const float Fem = FMath::Clamp(-BodySex, 0.f, 1.f);
        if (Fem > 0.05f && WPos > 0.15f)
        {
            MaxChest = FMath::Min(MaxChest, FMath::Lerp(1.0f, 0.55f, Fem * WPos));
        }
        OutEffectiveScalars.Add(TEXT("chest"), FMath::Min(Chest, MaxChest));
    }

    // 3b. Upper torso / chest negative budget: prevent sternum/ribcage caving concave when weight + muscle + chest are all at -1.0!
    //     Keep moderate smoke combos (W=-0.69, M=-0.54 -> sum=1.23) completely untouched!
    if (MNeg > 0.f && (WNeg + MNeg) > 1.45f)
    {
        MNeg = FMath::Max(0.f, 1.45f - WNeg);
        OutEffectiveScalars.Add(TEXT("muscle"), -MNeg);
    }
    if (Chest < 0.f)
    {
        const float MaxChestNeg = FMath::Clamp(1.10f - 0.55f * WNeg - 0.45f * MNeg - 0.15f * ShNeg, 0.22f, 1.0f);
        OutEffectiveScalars.Add(TEXT("chest"), -FMath::Min(-Chest, MaxChestNeg));
    }
    if (ShNeg > 0.f && (WNeg + MNeg) > 0.90f)
    {
        const float MaxShNeg = FMath::Clamp(1.30f - 0.35f * WNeg - 0.25f * MNeg, 0.55f, 1.0f);
        OutEffectiveScalars.Add(TEXT("shoulders"), -FMath::Min(ShNeg, MaxShNeg));
    }

    // 4. Neck / traps budget: avoid swollen "collar bulge" when weight + muscle + shoulders + neck are all cranked up
    if (Neck > 0.f)
    {
        const float MaxNeck = FMath::Clamp(1.35f - 0.35f * WPos - 0.30f * MPos - 0.15f * ShPos, 0.50f, 1.0f);
        OutEffectiveScalars.Add(TEXT("neck"), FMath::Min(Neck, MaxNeck));
    }
}

void UCharacterCustomizationComponent::ApplyBodyAndFaceMorphs()
{
    auto SetMorphSafe = [](USkeletalMeshComponent* Comp, FName MorphName, float Value)
    {
        if (!Comp || MorphName.IsNone()) return;
        if (const USkeletalMesh* Mesh = Comp->GetSkeletalMeshAsset())
        {
            if (Mesh->FindMorphTarget(MorphName))
            {
                Comp->SetMorphTarget(MorphName, Value, false);
            }
        }
    };

    // 1. Face anatomy base weights (SKM_ParametricFace)
    for (const FCharacterAssetOption& Base : FaceBases)
    {
        const float W = State.FaceBaseWeights.FindRef(Base.Id);
        SetMorphSafe(FaceMesh, Base.MorphName, W);
    }

    // Compute anatomically bounded effective body morph weights (same values applied to Body, Face seam, and Clothing!)
    TMap<FName, float> RawBodyScalars;
    for (const FCharacterParameterDef& Def : Parameters)
    {
        if (Def.Target == ECustomizationParamTarget::BodyMorph)
        {
            RawBodyScalars.Add(Def.Id, GetScalarParameter(Def.Id));
        }
    }
    TMap<FName, float> EffectiveBodyScalars;
    ComputeEffectiveBodyScalars(RawBodyScalars, EffectiveBodyScalars);

    // 2. Body morphs (applied to BodyMesh, synchronized neck-seam on FaceMesh, AND any clothing MorphFollowers)
    //    and Face regional morphs (applied to FaceMesh)
    for (const FCharacterParameterDef& Def : Parameters)
    {
        if (Def.Target != ECustomizationParamTarget::BodyMorph && Def.Target != ECustomizationParamTarget::FaceMorph)
        {
            continue;
        }
        const float RawVal = GetScalarParameter(Def.Id);
        const float Val = (Def.Target == ECustomizationParamTarget::BodyMorph)
            ? EffectiveBodyScalars.FindRef(Def.Id)
            : RawVal;
        const float Pos = FMath::Max(0.0f, Val);
        const float Neg = FMath::Max(0.0f, -Val);

        if (Def.Target == ECustomizationParamTarget::BodyMorph)
        {
            SetMorphSafe(BodyMesh, Def.MorphPositive, Pos);
            SetMorphSafe(BodyMesh, Def.MorphNegative, Neg);
            // Neck-seam synchronization morphs on SKM_ParametricFace share identical body morph names
            SetMorphSafe(FaceMesh, Def.MorphPositive, Pos);
            SetMorphSafe(FaceMesh, Def.MorphNegative, Neg);
            // Optional anatomically coupled soft-tissue morphs on SKM_ParametricFace (e.g. weight -> face_weight_pos/neg)
            SetMorphSafe(FaceMesh, Def.CoupledFaceMorphPositive, FMath::Max(0.0f, RawVal) * Def.CoupledFaceMorphScale);
            SetMorphSafe(FaceMesh, Def.CoupledFaceMorphNegative, FMath::Max(0.0f, -RawVal) * Def.CoupledFaceMorphScale);
            for (USkeletalMeshComponent* Follower : MorphFollowers)
            {
                SetMorphSafe(Follower, Def.MorphPositive, Pos);
                SetMorphSafe(Follower, Def.MorphNegative, Neg);
            }
            for (const auto& Entry : OutfitSlots)
            {
                USkeletalMeshComponent* Outfit = Entry.Value.Component.Get();
                SetMorphSafe(Outfit, Def.MorphPositive, Pos);
                SetMorphSafe(Outfit, Def.MorphNegative, Neg);
            }
        }
        else
        {
            SetMorphSafe(FaceMesh, Def.MorphPositive, Pos);
            SetMorphSafe(FaceMesh, Def.MorphNegative, Neg);
        }
    }
}

void UCharacterCustomizationComponent::ApplyHeightScale(float HeightParam)
{
    if (!bApplyHeightToActorScale)
    {
        return;
    }
    AActor* Owner = GetOwner();
    if (!Owner) return;

    const float NewScale = 1.0f + 0.10f * FMath::Clamp(HeightParam, -1.0f, 1.0f);
    if (FMath::IsNearlyEqual(Owner->GetActorScale3D().Z, NewScale, 0.0005f))
    {
        return;
    }

    if (ACharacter* Char = Cast<ACharacter>(Owner))
    {
        if (UCapsuleComponent* Capsule = Char->GetCapsuleComponent())
        {
            const float Half = Capsule->GetUnscaledCapsuleHalfHeight() * NewScale;
            const float Radius = Capsule->GetUnscaledCapsuleRadius() * NewScale;
            const FVector Dest = Char->GetActorLocation() + FVector(0, 0, Half - Capsule->GetScaledCapsuleHalfHeight());
            const FCollisionQueryParams Query(SCENE_QUERY_STAT(CustomizationResize), false, Char);
            // Offset overlap test slightly above the floor so standing flat on ground never blocks height growth
            const FCollisionShape Shape = FCollisionShape::MakeCapsule(FMath::Max(1.f, Radius - 1.5f), FMath::Max(1.f, Half - 2.5f));
            if (GetWorld() && GetWorld()->OverlapBlockingTestByProfile(Dest + FVector(0, 0, 2.0f), FQuat::Identity, Capsule->GetCollisionProfileName(), Shape, Query))
            {
                return;
            }
            Char->SetActorLocation(Dest, false, nullptr, ETeleportType::TeleportPhysics);
        }
        Char->SetActorScale3D(FVector(NewScale));
        if (bScaleCharacterJumpVelocity)
        {
            if (UCharacterMovementComponent* Move = Char->GetCharacterMovement())
            {
                if (BaseJumpZVelocity <= 0.0f)
                {
                    BaseJumpZVelocity = Move->JumpZVelocity > 0.0f ? Move->JumpZVelocity : 460.0f;
                }
                Move->JumpZVelocity = BaseJumpZVelocity * FMath::Sqrt(NewScale);
            }
        }
    }
    else
    {
        Owner->SetActorScale3D(FVector(NewScale));
    }
}

UMaterialInstanceDynamic* UCharacterCustomizationComponent::GetOrCreateMID(
    UMeshComponent* MeshComp, int32 SlotIdx, UMaterialInterface* DesiredParent)
{
    if (!MeshComp)
    {
        return nullptr;
    }
    if (UMaterialInstanceDynamic* ExistingMID = Cast<UMaterialInstanceDynamic>(MeshComp->GetMaterial(SlotIdx)))
    {
        if (!DesiredParent || ExistingMID == DesiredParent || ExistingMID->Parent == DesiredParent)
        {
            return ExistingMID;
        }
    }
    if (!DesiredParent)
    {
        return MeshComp->CreateAndSetMaterialInstanceDynamic(SlotIdx);
    }
    for (const auto& Entry : MaterialMIDsBySlot)
    {
        UMaterialInstanceDynamic* MID = Entry.Key.Get();
        if (Entry.Value == SlotIdx && MID->GetOuter() == MeshComp && MID->Parent == DesiredParent)
        {
            MeshComp->SetMaterial(SlotIdx, MID);
            return MID;
        }
    }
    UMaterialInstanceDynamic* MID = MeshComp->CreateAndSetMaterialInstanceDynamicFromMaterial(SlotIdx, DesiredParent);
    if (MID)
    {
        MaterialMIDsBySlot.Add(MID, SlotIdx);
    }
    return MID;
}

UMaterialInstanceDynamic* UCharacterCustomizationComponent::GetEyeMID(int32 SlotIdx, bool bCloudy)
{
    const FSkeletalMaterial& Slot = FaceMesh->GetSkeletalMeshAsset()->GetMaterials()[SlotIdx];
    UMaterialInterface* Original = Slot.MaterialInterface;
    const FString* CloudyPath = CloudyEyeMaterialPaths.Find(Slot.MaterialSlotName);
    UMaterialInstance* Cloudy = CloudyPath ? Cast<UMaterialInstance>(LoadCachedMaterial(*CloudyPath)) : nullptr;
    UMaterialInterface* Current = FaceMesh->GetMaterial(SlotIdx);
    UMaterialInstanceDynamic* CurrentMID = Cast<UMaterialInstanceDynamic>(Current);
    UMaterialInterface* CurrentParent = CurrentMID ? CurrentMID->Parent.Get() : Current;
    if (!Cloudy || Cloudy->Parent != Original || (CurrentParent != Original && CurrentParent != Cloudy))
    {
        return GetOrCreateMID(FaceMesh, SlotIdx);
    }

    UMaterialInterface* Parent = bCloudy ? Cloudy : Original;
    UMaterialInterface* OtherParent = bCloudy ? Original : Cloudy;
    TObjectPtr<UMaterialInstanceDynamic>& Inactive = InactiveEyeMIDs.FindOrAdd(SlotIdx);
    if (Inactive && Inactive->Parent == Parent)
    {
        UMaterialInstanceDynamic* ToActivate = Inactive.Get();
        Inactive = CurrentMID;
        FaceMesh->SetMaterial(SlotIdx, ToActivate);
    }
    UMaterialInstanceDynamic* MID = GetOrCreateMID(FaceMesh, SlotIdx, Parent);
    // The cloudy branch uses a static switch. Prepare both MIDs before any slider drag.
    if (!Inactive || Inactive->Parent != OtherParent)
    {
        Inactive = UMaterialInstanceDynamic::Create(OtherParent, FaceMesh);
    }
    return MID;
}

UTexture2D* UCharacterCustomizationComponent::LoadCachedTexture(const FString& AssetPath)
{
    if (AssetPath.IsEmpty())
    {
        return nullptr;
    }
    if (TObjectPtr<UTexture2D>* Found = CachedTextures.Find(AssetPath))
    {
        if (IsValid(Found->Get()))
        {
            return Found->Get();
        }
    }
    UTexture2D* Loaded = LoadObject<UTexture2D>(nullptr, *AssetPath);
    if (Loaded)
    {
        CachedTextures.Add(AssetPath, Loaded);
    }
    return Loaded;
}

UMaterialInterface* UCharacterCustomizationComponent::LoadCachedMaterial(const FString& AssetPath)
{
    if (AssetPath.IsEmpty())
    {
        return nullptr;
    }
    if (TObjectPtr<UMaterialInterface>* Found = CachedBaseMaterials.Find(AssetPath))
    {
        if (IsValid(Found->Get()))
        {
            return Found->Get();
        }
    }
    UMaterialInterface* Loaded = LoadObject<UMaterialInterface>(nullptr, *AssetPath);
    if (Loaded)
    {
        CachedBaseMaterials.Add(AssetPath, Loaded);
    }
    return Loaded;
}

UTexture2D* UCharacterCustomizationComponent::GetBlankUnderwearMask()
{
    if (!IsValid(CachedBlankUnderwearMask))
    {
        UTexture2D* Tex = UTexture2D::CreateTransient(2, 2, PF_B8G8R8A8);
        if (Tex)
        {
            Tex->SRGB = false;
            Tex->CompressionSettings = TC_Masks;
            Tex->Filter = TF_Nearest;
            if (FTexturePlatformData* PlatformData = Tex->GetPlatformData(); PlatformData && PlatformData->Mips.Num() > 0)
            {
                if (void* Data = PlatformData->Mips[0].BulkData.Lock(LOCK_READ_WRITE))
                {
                    FMemory::Memzero(Data, 2 * 2 * 4);
                    PlatformData->Mips[0].BulkData.Unlock();
                }
            }
            Tex->UpdateResource();
            CachedBlankUnderwearMask = Tex;
        }
    }
    return CachedBlankUnderwearMask;
}

bool UCharacterCustomizationComponent::EnsureBodyVisibilityZoneMap()
{
    return !BodyVisibilityZoneMap.IsEmpty() || LoadBodyVisibilityZoneMap(BodyVisibilityZoneMapPath, BodyVisibilityZoneMap);
}

UTexture2D* UCharacterCustomizationComponent::GetBodyVisibilityMaskTexture()
{
    using namespace BodyVisibilityMaskData;
    const int32 Mask = GetEffectiveHiddenBodyZonesMask();
    if (const TObjectPtr<UTexture2D>* Cached = CachedBodyVisibilityMasks.Find(Mask)) return Cached->Get();
    if (!EnsureBodyVisibilityZoneMap())
    {
        return nullptr;
    }

    TArray<uint8> Pixels;
    Pixels.SetNumUninitialized(TexelCount);
    for (int32 Index = 0; Index < TexelCount; ++Index)
    {
        const uint8 Zone = BodyVisibilityZoneMap[Index];
        Pixels[Index] = IsZone(Zone) && (Zone & Mask) != 0 ? 0 : 255;
    }

    UTexture2D* Texture = UTexture2D::CreateTransient(Size, Size, PF_G8, NAME_None, Pixels);
    if (!Texture) return nullptr;

    // The hider samples max(R,G,B) at each vertex. Wrap the body's UV0 tile (UDIM 1002).
    Texture->SRGB = false;
    Texture->CompressionSettings = TC_Masks;
    Texture->Filter = TF_Nearest;
    Texture->AddressX = TA_Wrap;
    Texture->AddressY = TA_Wrap;
    Texture->NeverStream = true;
    Texture->UpdateResource();
    CachedBodyVisibilityMasks.Add(Mask, Texture);
    return Texture;
}

void UCharacterCustomizationComponent::ApplyBodyVisibilityMask(UMaterialInstanceDynamic* BodyMID)
{
    if (!BodyMID || !BodyMID->Parent) return;
    const bool bUseZoneMask = GetEffectiveHiddenBodyZonesMask() != 0 && !BodyVisibilityZoneMapPath.IsEmpty();
    if (!bUseZoneMask && !bAppliedBodyVisibilityMask) return;

    UTexture* Default = nullptr;
    if (!BodyMID->Parent->GetTextureParameterValue(BodyHideMaskParameter, Default)) return;
    UTexture* Desired = bUseZoneMask ? GetBodyVisibilityMaskTexture() : nullptr;
    bAppliedBodyVisibilityMask |= Desired != nullptr;
    if (!Desired) Desired = Default;

    UTexture* Current = nullptr;
    if (BodyMID->GetTextureParameterValue(BodyHideMaskParameter, Current) && Current != Desired)
    {
        BodyMID->SetTextureParameterValue(BodyHideMaskParameter, Desired);
    }
}

void UCharacterCustomizationComponent::ApplySurfaceMaterialParameter(const FCharacterParameterDef& Def, bool bInitializeTeeth)
{
    const bool bTeeth = Def.Target == ECustomizationParamTarget::TeethMaterial;
    const bool bBodySkin = Def.Target == ECustomizationParamTarget::SkinMaterial;
    if (!bTeeth && !bBodySkin && Def.Target != ECustomizationParamTarget::FaceSkinMaterial) return;

    const float Amount = GetScalarParameter(Def.Id) - Def.DefaultValue;
    const auto Apply = [this, &Def, Amount](UMaterialInstanceDynamic* MID)
    {
        if (!MID || !MID->Parent) return;
        UMaterialInterface* Parent = MID->Parent;
        float BaseScalar;
        if (!Def.MaterialScalar.IsNone() && Parent->GetScalarParameterValue(Def.MaterialScalar, BaseScalar))
        {
            if (Def.Id == TEXT("skin_freckles"))
            {
                float BaseCoverage;
                UTexture* BaseMask = nullptr;
                if (!Parent->GetScalarParameterValue(FrecklesAmountParameter, BaseCoverage)
                    || !Parent->GetTextureParameterValue(FrecklesMaskParameter, BaseMask) || !BaseMask)
                {
                    return;
                }

                UTexture* Mask = BaseMask;
                UTexture* Placeholder = nullptr;
                if (Amount > 0.0f && Parent->GetMaterial()->GetTextureParameterValue(FrecklesMaskParameter, Placeholder)
                    && BaseMask == Placeholder)
                {
                    // Use the same face UV mask as the existing freckles skin.
                    const FCharacterAssetOption* FreckledSkin = FindOptionPtr(TEXT("skin"), TEXT("freckles"));
                    UMaterialInterface* FreckledMaterial = FreckledSkin ? LoadCachedMaterial(FreckledSkin->PrimaryAssetPath) : nullptr;
                    if (!FreckledMaterial || !FreckledMaterial->GetTextureParameterValue(FrecklesMaskParameter, Mask)
                        || !Mask || Mask == Placeholder)
                    {
                        return;
                    }
                }
                UTexture* CurrentMask = nullptr;
                if (!MID->GetTextureParameterValue(FrecklesMaskParameter, CurrentMask) || CurrentMask != Mask)
                    MID->SetTextureParameterValue(FrecklesMaskParameter, Mask);
                MID->SetScalarParameterValue(FrecklesAmountParameter, FMath::Lerp(BaseCoverage, 1.0f, Amount));
                MID->SetScalarParameterValue(Def.MaterialScalar, FMath::Lerp(BaseScalar, 0.9f, Amount));
            }
            else
            {
                MID->SetScalarParameterValue(Def.MaterialScalar, BaseScalar + Amount * Def.MaterialScalarScale);
            }
        }
        FLinearColor BaseTint;
        if (!Def.MaterialVector.IsNone() && Parent->GetVectorParameterValue(Def.MaterialVector, BaseTint))
        {
            BaseTint.G *= 1.0f - 0.06f * Amount;
            BaseTint.B *= 1.0f - 0.22f * Amount;
            MID->SetVectorParameterValue(Def.MaterialVector, BaseTint);
        }
    };

    if (bBodySkin && BodyMesh)
        Apply(Cast<UMaterialInstanceDynamic>(BodyMesh->GetMaterial(0)));

    if (!FaceMesh || !FaceMesh->GetSkeletalMeshAsset()) return;
    const TArray<FSkeletalMaterial>& Mats = FaceMesh->GetSkeletalMeshAsset()->GetMaterials();
    for (int32 SlotIdx = 0; SlotIdx < Mats.Num(); ++SlotIdx)
    {
        const FSkeletalMaterial& Slot = Mats[SlotIdx];
        if (bTeeth && Slot.MaterialSlotName == Def.MaterialSlot)
        {
            Apply(bInitializeTeeth && Slot.MaterialInterface
                ? GetOrCreateMID(FaceMesh, SlotIdx, Slot.MaterialInterface)
                : Cast<UMaterialInstanceDynamic>(FaceMesh->GetMaterial(SlotIdx)));
            break;
        }
        if (!bTeeth && Slot.MaterialSlotName.ToString().StartsWith(TEXT("head_")))
            Apply(Cast<UMaterialInstanceDynamic>(FaceMesh->GetMaterial(SlotIdx)));
    }
}

void UCharacterCustomizationComponent::ApplySkinAndEyeMaterials()
{
    const FName SkinId = GetAssetSlot(TEXT("skin"));
    const FCharacterAssetOption* SkinOpt = FindOptionPtr(TEXT("skin"), SkinId);
    if (!SkinOpt)
    {
        SkinOpt = FindOptionPtr(TEXT("skin"), TEXT("fair"));
    }

    const bool bFemale = GetScalarParameter(TEXT("body_sex")) < 0.0f;
    bool bShowTopUnderwear = bFemale;
    bool bHideUnderwearMask = false;
    switch (State.UnderwearMode)
    {
    case ECustomizationUnderwearMode::TopAndBottom:
        bShowTopUnderwear = true;
        break;
    case ECustomizationUnderwearMode::BottomOnly:
        bShowTopUnderwear = false;
        break;
    case ECustomizationUnderwearMode::Hidden:
        bShowTopUnderwear = false;
        bHideUnderwearMask = true;
        break;
    case ECustomizationUnderwearMode::AutoBySex:
    default:
        break;
    }

    bShowTopUnderwear = bShowTopUnderwear && !Algo::AnyOf(OutfitSlots, [](const auto& Entry)
    {
        return Entry.Value.bHideTopUnderwear && Entry.Value.Component.IsValid();
    });

    auto ApplyUnderwearParams = [this, bShowTopUnderwear, bHideUnderwearMask](UMaterialInstanceDynamic* MID)
    {
        if (!MID) return;
        MID->SetScalarParameterValue(TEXT("Show Top Underwear"), bShowTopUnderwear ? 1.0f : 0.0f);
        if (bHideUnderwearMask)
        {
            if (UTexture2D* BlankMask = GetBlankUnderwearMask())
            {
                MID->SetTextureParameterValue(TEXT("Underwear_Mask"), BlankMask);
            }
        }
        else if (MID->Parent)
        {
            UTexture* CurrentMask = nullptr;
            UTexture* DefaultMask = nullptr;
            if (MID->GetTextureParameterValue(TEXT("Underwear_Mask"), CurrentMask)
                && MID->Parent->GetTextureParameterDefaultValue(TEXT("Underwear_Mask"), DefaultMask)
                && DefaultMask && CurrentMask != DefaultMask)
            {
                MID->SetTextureParameterValue(TEXT("Underwear_Mask"), DefaultMask);
            }
        }
    };

    const auto ApplySkinTint = [this](UMaterialInstanceDynamic* MID)
    {
        FLinearColor Default;
        if (MID->Parent && MID->Parent->GetVectorParameterValue(SkinTintParameter, Default))
        {
            MID->SetVectorParameterValue(SkinTintParameter, Default * State.SkinTint);
        }
    };

    const bool bWeathering = SkinOpt && HasActiveBloodOrDirt();
    UMaterialInterface* WeatheringBody = bWeathering && BodyMesh ? LoadCachedMaterial(SkinOpt->WeatheringBodyMaterialPath) : nullptr;
    UMaterialInterface* WeatheringFace = bWeathering && FaceMesh ? LoadCachedMaterial(SkinOpt->WeatheringFaceMaterialPath) : nullptr;
    if (WeatheringBody || WeatheringFace) UpdateWeatheringMasks();

    // 1. Body skin material + registry calibration + underwear visibility
    if (BodyMesh && SkinOpt && !SkinOpt->SecondaryAssetPath.IsEmpty())
    {
        if (UMaterialInterface* BodyMat = WeatheringBody ? WeatheringBody : LoadCachedMaterial(SkinOpt->SecondaryAssetPath))
        {
            if (UMaterialInstanceDynamic* BodyMID = GetOrCreateMID(BodyMesh, 0, BodyMat))
            {
                ApplyUnderwearParams(BodyMID);
                ApplySkinTint(BodyMID);
                ApplyBodyVisibilityMask(BodyMID);
                if (WeatheringBody) BindWeatheringMasks(BodyMID, false);
                for (const auto& Cal : SkinOpt->MaterialScalars)
                {
                    BodyMID->SetScalarParameterValue(Cal.Key, Cal.Value);
                }
            }
        }
    }

    // 2. Face skin (verified LOD0 material across all head_* slots) + refractive eyes
    if (FaceMesh && FaceMesh->GetSkeletalMeshAsset())
    {
        UMaterialInterface* FaceSkin = (SkinOpt && !SkinOpt->PrimaryAssetPath.IsEmpty())
            ? LoadCachedMaterial(SkinOpt->PrimaryAssetPath)
            : nullptr;
        if (WeatheringFace) FaceSkin = WeatheringFace;
        const TArray<FSkeletalMaterial>& Mats = FaceMesh->GetSkeletalMeshAsset()->GetMaterials();
        for (int32 SlotIdx = 0; SlotIdx < Mats.Num(); ++SlotIdx)
        {
            const FString Slot = Mats[SlotIdx].MaterialSlotName.ToString();
            const bool bRightEye = Slot.Contains(TEXT("eyeRight"), ESearchCase::IgnoreCase);
            if (FaceSkin && Slot.Contains(TEXT("head"), ESearchCase::IgnoreCase))
            {
                if (UMaterialInstanceDynamic* FaceMID = GetOrCreateMID(FaceMesh, SlotIdx, FaceSkin))
                {
                    ApplyUnderwearParams(FaceMID);
                    ApplySkinTint(FaceMID);
                    if (WeatheringFace) BindWeatheringMasks(FaceMID, true);
                }
            }
            else if (bRightEye || Slot.Contains(TEXT("eyeLeft"), ESearchCase::IgnoreCase))
            {
                const float Cloudiness = GetScalarParameter(bRightEye ? TEXT("eye_right_cloudiness") : TEXT("eye_left_cloudiness"));
                if (UMaterialInstanceDynamic* EyeMID = GetEyeMID(SlotIdx, Cloudiness > 0.0f))
                {
                    const bool bUseRightColor = bRightEye && State.bOverrideRightEyeColor;
                    const float EyeHue = GetScalarParameter(bUseRightColor ? TEXT("eye_right_hue") : TEXT("eye_hue"));
                    const float EyeVal = GetScalarParameter(bUseRightColor ? TEXT("eye_right_value") : TEXT("eye_value"));
                    EyeMID->SetScalarParameterValue(TEXT("Iris Primary Color Hue"), EyeHue);
                    EyeMID->SetScalarParameterValue(TEXT("Iris Primary Color Value"), EyeVal);
                    EyeMID->SetScalarParameterValue(TEXT("Iris Secondary Color Hue"), FMath::Clamp(EyeHue + 0.04f, 0.f, 1.f));
                    EyeMID->SetScalarParameterValue(TEXT("Iris Secondary Color Value"), FMath::Clamp(EyeVal * 0.85f, 0.f, 1.f));
                    for (const FCharacterParameterDef& Def : Parameters)
                    {
                        if (Def.Target == ECustomizationParamTarget::EyeMaterial && !Def.MaterialScalar.IsNone()
                            && Def.EyeMaterialSlot == Mats[SlotIdx].MaterialSlotName)
                        {
                            EyeMID->SetScalarParameterValue(Def.MaterialScalar, GetScalarParameter(Def.Id));
                        }
                    }

                    const float Yellowing = GetScalarParameter(bRightEye ? TEXT("eye_right_sclera_yellowing") : TEXT("eye_left_sclera_yellowing"));
                    FLinearColor Tint;
                    if (EyeMID->Parent && EyeMID->Parent->GetVectorParameterValue(TEXT("Sclera Color Multiply"), Tint))
                    {
                        Tint.G *= 1.0f - 0.08f * Yellowing;
                        Tint.B *= 1.0f - 0.30f * Yellowing;
                        EyeMID->SetVectorParameterValue(TEXT("Sclera Color Multiply"), Tint);
                    }
                }
            }
        }
    }
    for (const FCharacterParameterDef& Def : Parameters)
        ApplySurfaceMaterialParameter(Def, true);
    SyncScalpBakedOverlay();
}

void UCharacterCustomizationComponent::ApplyGroomSlot(FName SlotId, bool bRefreshMaterials)
{
    UGroomComponent* Comp = ResolveGroomComponent(SlotId);
    if (!Comp)
    {
        return;
    }
    const FName AssetId = GetAssetSlot(SlotId);
    const FCharacterAssetOption* Opt = FindOptionPtr(SlotId, AssetId);
    if (!Opt || Opt->PrimaryAssetPath.IsEmpty() || Opt->SecondaryAssetPath.IsEmpty())
    {
        Comp->EmptyOverrideMaterials();
        Comp->SetGroomAsset(nullptr, nullptr);
        Comp->SetVisibility(false);
        if (bRefreshMaterials)
        {
            ApplyGroomMaterials();
        }
        return;
    }

    UGroomAsset* Groom = LoadObject<UGroomAsset>(nullptr, *Opt->PrimaryAssetPath);
    UGroomBindingAsset* Binding = LoadObject<UGroomBindingAsset>(nullptr, *Opt->SecondaryAssetPath);
    if (!Groom || !Binding)
    {
        UE_LOG(LogTemp, Warning, TEXT("Customization groom load failed slot=%s id=%s"), *SlotId.ToString(), *AssetId.ToString());
        Comp->EmptyOverrideMaterials();
        Comp->SetGroomAsset(nullptr, nullptr);
        Comp->SetVisibility(false);
        if (bRefreshMaterials)
        {
            ApplyGroomMaterials();
        }
        return;
    }

    Comp->EmptyOverrideMaterials();
    Comp->SetGroomAsset(Groom, Binding);
    Comp->SetVisibility(SlotId != TEXT("hair") || !ShouldHideOutfitHair());
    Comp->MarkRenderStateDirty();
    if (bRefreshMaterials)
    {
        ApplyGroomMaterials();
    }
}

void UCharacterCustomizationComponent::SyncScalpBakedOverlay()
{
    // Sync baked scalp groom overlay texture & hair color on FaceMesh skin MIDs so scalp never flashes bare under thin hair
    if (!FaceMesh || !FaceMesh->GetSkeletalMeshAsset())
    {
        return;
    }
    const FVector3f Hair = GetEffectiveGroomColor(TEXT("hair"));
    const FVector3f Eyebrows = GetEffectiveGroomColor(TEXT("eyebrows"));

    const FCharacterAssetOption* HairOpt = FindOptionPtr(TEXT("hair"), GetAssetSlot(TEXT("hair")));
    const FString BakedPath = (HairOpt && !HairOpt->TertiaryAssetPath.IsEmpty())
        ? HairOpt->TertiaryAssetPath
        : FString(GDefaultBakedGroomTexturePath);
    UTexture2D* HairBakedTex = LoadCachedTexture(BakedPath);
    if (!HairBakedTex)
    {
        HairBakedTex = LoadCachedTexture(GDefaultBakedGroomTexturePath);
    }

    const TArray<FSkeletalMaterial>& Mats = FaceMesh->GetSkeletalMeshAsset()->GetMaterials();
    for (int32 SlotIdx = 0; SlotIdx < Mats.Num(); ++SlotIdx)
    {
        if (!Mats[SlotIdx].MaterialSlotName.ToString().Contains(TEXT("head"), ESearchCase::IgnoreCase))
        {
            continue;
        }
        if (UMaterialInstanceDynamic* FaceMID = Cast<UMaterialInstanceDynamic>(FaceMesh->GetMaterial(SlotIdx)))
        {
            if (HairBakedTex)
            {
                FaceMID->SetTextureParameterValue(TEXT("HairAttributeMap"), HairBakedTex);
            }
            FaceMID->SetScalarParameterValue(TEXT("HairMelanin"), Hair.X);
            FaceMID->SetScalarParameterValue(TEXT("HairRedness"), Hair.Y);
            FaceMID->SetScalarParameterValue(TEXT("HairWhiteAmount"), Hair.Z);
            FaceMID->SetScalarParameterValue(TEXT("EyebrowsMelanin"), Eyebrows.X);
            FaceMID->SetScalarParameterValue(TEXT("EyebrowsRedness"), Eyebrows.Y);
            FaceMID->SetScalarParameterValue(TEXT("EyebrowsWhiteAmount"), Eyebrows.Z);
        }
    }
}

FVector3f UCharacterCustomizationComponent::GetEffectiveGroomColor(FName SlotId) const
{
    if (State.bOverrideFacialHairColor && (SlotId == TEXT("beard") || SlotId == TEXT("mustache")))
    {
        return FVector3f(GetScalarParameter(TEXT("facial_hair_melanin")),
            GetScalarParameter(TEXT("facial_hair_redness")), GetScalarParameter(TEXT("facial_hair_white")));
    }
    if (State.bOverrideEyebrowColor && SlotId == TEXT("eyebrows"))
    {
        return FVector3f(GetScalarParameter(TEXT("eyebrows_melanin")),
            GetScalarParameter(TEXT("eyebrows_redness")), GetScalarParameter(TEXT("eyebrows_white")));
    }

    const bool bEyelashes = SlotId == TEXT("eyelashes");
    const float MelaninFloor = bEyelashes ? 0.72f : (SlotId == TEXT("eyebrows") ? 0.46f : 0.0f);
    return FVector3f(FMath::Max(GetScalarParameter(TEXT("hair_melanin")), MelaninFloor),
        GetScalarParameter(TEXT("hair_redness")), bEyelashes ? 0.0f : GetScalarParameter(TEXT("hair_white")));
}

void UCharacterCustomizationComponent::ApplyGroomMaterials()
{
    const float Rough = GetScalarParameter(TEXT("hair_roughness"));

    for (const auto& Entry : GroomComponents)
    {
        UGroomComponent* Comp = Entry.Value.Get();
        if (!Comp || !Comp->GroomAsset) continue;
        const FVector3f Color = GetEffectiveGroomColor(Entry.Key);
        const TArray<FHairGroupsMaterial>& GroomMats = Comp->GroomAsset->GetHairGroupsMaterials();
        const int32 NumMats = FMath::Max(GroomMats.Num(), Comp->GetNumMaterials());
        for (int32 i = 0; i < NumMats; ++i)
        {
            UMaterialInterface* BaseMat = (i < GroomMats.Num() && GroomMats[i].Material)
                ? GroomMats[i].Material.Get()
                : Comp->GetMaterial(i);
            if (!BaseMat) continue;
            if (UMaterialInstanceDynamic* MID = GetOrCreateMID(Comp, i, BaseMat))
            {
                MID->SetScalarParameterValue(TEXT("hairMelanin"), Color.X);
                MID->SetScalarParameterValue(TEXT("hairRedness"), Color.Y);
                MID->SetScalarParameterValue(TEXT("WhiteAmount"), Color.Z);
                MID->SetScalarParameterValue(TEXT("HairRoughness"), Rough);
            }
        }
    }

    SyncScalpBakedOverlay();
}

FString UCharacterCustomizationComponent::ExportStateToJson() const
{
    return SerializeSection(ECustomizationSection::Full);
}

FString UCharacterCustomizationComponent::ExportSectionToJson(ECustomizationSection Section) const
{
    return Section == ECustomizationSection::Full ? ExportStateToJson() : SerializeSection(Section);
}

FString UCharacterCustomizationComponent::SerializeSection(ECustomizationSection Section) const
{
    const bool bFull = Section == ECustomizationSection::Full;
    TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
    if (bFull)
    {
        Root->SetNumberField(TEXT("schema_version"), State.SchemaVersion);
        Root->SetStringField(TEXT("gender"), GenderToString(State.Gender));
    }
    if (bFull || Section == ECustomizationSection::Body)
    {
        Root->SetNumberField(HiddenBodyZonesField, State.HiddenBodyZonesMask);
    }
    const bool bStyle = bFull || Section == ECustomizationSection::HairAndStyle;
    if (bStyle)
    {
        Root->SetStringField(TEXT("underwear_mode"), UnderwearModeToString(State.UnderwearMode));
        Root->SetBoolField(TEXT("override_facial_hair_color"), State.bOverrideFacialHairColor);
        Root->SetBoolField(TEXT("override_eyebrow_color"), State.bOverrideEyebrowColor);
    }
    if (bFull || Section == ECustomizationSection::Face)
    {
        Root->SetBoolField(TEXT("override_right_eye_color"), State.bOverrideRightEyeColor);
        TSharedRef<FJsonObject> BasesObj = MakeShared<FJsonObject>();
        TArray<FName> Keys;
        State.FaceBaseWeights.GetKeys(Keys);
        Keys.Sort(FNameLexicalLess());
        for (FName Key : Keys)
        {
            BasesObj->SetNumberField(Key.ToString(), State.FaceBaseWeights.FindChecked(Key));
        }
        Root->SetObjectField(TEXT("face_bases"), BasesObj);
    }

    if (bStyle)
    {
        TSharedRef<FJsonObject> SlotsObj = MakeShared<FJsonObject>();
        TArray<FName> Keys;
        State.Slots.GetKeys(Keys);
        Keys.Sort(FNameLexicalLess());
        for (FName Key : Keys)
        {
            if (bFull || Algo::Find(StyleSlots, Key))
            {
                SlotsObj->SetStringField(Key.ToString(), State.Slots.FindChecked(Key).ToString());
            }
        }
        Root->SetObjectField(TEXT("slots"), SlotsObj);
    }

    TSharedRef<FJsonObject> ScalarsObj = MakeShared<FJsonObject>();
    TArray<FName> Keys;
    State.Scalars.GetKeys(Keys);
    Keys.Sort(FNameLexicalLess());
    for (FName Key : Keys)
    {
        const FCharacterParameterDef* Def = FindParamDefPtr(Key);
        if (bFull || (Def && GetScalarSection(*Def) == Section))
        {
            ScalarsObj->SetNumberField(Key.ToString(), State.Scalars.FindChecked(Key));
        }
    }
    Root->SetObjectField(TEXT("scalars"), ScalarsObj);

    if (bStyle)
    {
        TArray<TSharedPtr<FJsonValue>> TintArr;
        TintArr.Add(MakeShared<FJsonValueNumber>(State.SkinTint.R));
        TintArr.Add(MakeShared<FJsonValueNumber>(State.SkinTint.G));
        TintArr.Add(MakeShared<FJsonValueNumber>(State.SkinTint.B));
        Root->SetArrayField(TEXT("skin_tint"), TintArr);
    }

    if (bFull) WriteWeatheringJson(*Root);

    FString OutStr;
    FJsonSerializer::Serialize(Root, TJsonWriterFactory<>::Create(&OutStr));
    return OutStr;
}

bool UCharacterCustomizationComponent::ImportSectionFromJson(const FString& JsonString, ECustomizationSection Section)
{
    if (Section == ECustomizationSection::Full) return ImportStateFromJson(JsonString);

    TSharedPtr<FJsonObject> Root;
    if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(JsonString), Root) || !Root.IsValid()
        || !LoadRegistry(false))
    {
        return false;
    }

    FCharacterCustomizationState Updated = State;
    bool bHasRelevantField = false;
    const auto ReadBool = [&Root, &bHasRelevantField](const TCHAR* Field, bool& Value)
    {
        if (!Root->HasField(Field)) return true;
        if (!Root->HasTypedField<EJson::Boolean>(Field) || !Root->TryGetBoolField(Field, Value)) return false;
        bHasRelevantField = true;
        return true;
    };
    if (Root->HasField(TEXT("scalars")))
    {
        const TSharedPtr<FJsonObject>* Scalars = nullptr;
        if (!Root->TryGetObjectField(TEXT("scalars"), Scalars) || !Scalars) return false;
        for (const auto& Entry : (*Scalars)->Values)
        {
            const FCharacterParameterDef* Def = FindParamDefPtr(FName(*Entry.Key));
            if (!Def || GetScalarSection(*Def) != Section) continue;
            double Value = 0.0;
            if (Entry.Value->Type != EJson::Number || !Entry.Value->TryGetNumber(Value) || !FMath::IsFinite(Value))
                return false;
            const float Clamped = static_cast<float>(FMath::Clamp(Value, double(Def->MinValue), double(Def->MaxValue)));
            Updated.Scalars.Add(Def->Id, Clamped);
            if (Def->Id == TEXT("body_sex")) Updated.Gender = GenderFromBodySex(Clamped);
            bHasRelevantField = true;
        }
    }

    if (Section == ECustomizationSection::Body)
    {
        if (Root->HasField(HiddenBodyZonesField))
        {
            if (!ReadHiddenBodyZones(*Root, Updated.HiddenBodyZonesMask)) return false;
            bHasRelevantField = true;
        }
        else if (bHasRelevantField)
        {
            Updated.HiddenBodyZonesMask = 0;
        }
    }
    else if (Section == ECustomizationSection::Face)
    {
        if (!ReadBool(TEXT("override_right_eye_color"), Updated.bOverrideRightEyeColor)) return false;
        if (Root->HasField(TEXT("face_bases")))
        {
            const TSharedPtr<FJsonObject>* Bases = nullptr;
            if (!Root->TryGetObjectField(TEXT("face_bases"), Bases) || !Bases) return false;
            Updated.FaceBaseWeights.Reset();
            for (const auto& Entry : (*Bases)->Values)
            {
                const FName Key(*Entry.Key);
                double Weight = 0.0;
                if (Entry.Value->Type != EJson::Number || !Entry.Value->TryGetNumber(Weight) || !FMath::IsFinite(Weight)
                    || !FaceBases.ContainsByPredicate([Key](const FCharacterAssetOption& Base) { return Base.Id == Key; }))
                {
                    return false;
                }
                Updated.FaceBaseWeights.Add(Key, static_cast<float>(FMath::Clamp(Weight, 0.0, 1.0)));
            }
            NormalizeFaceBases(Updated);
            bHasRelevantField = true;
        }
    }
    else if (Section == ECustomizationSection::HairAndStyle)
    {
        if (!ReadBool(TEXT("override_facial_hair_color"), Updated.bOverrideFacialHairColor)
            || !ReadBool(TEXT("override_eyebrow_color"), Updated.bOverrideEyebrowColor))
        {
            return false;
        }
        if (Root->HasField(TEXT("slots")))
        {
            const TSharedPtr<FJsonObject>* Slots = nullptr;
            if (!Root->TryGetObjectField(TEXT("slots"), Slots) || !Slots) return false;
            for (const auto& Entry : (*Slots)->Values)
            {
                const FName Slot(*Entry.Key);
                if (!Algo::Find(StyleSlots, Slot)) continue;
                FString Id;
                if (Entry.Value->Type != EJson::String || !Entry.Value->TryGetString(Id)) return false;
                const FCharacterAssetOption* Option = FindOptionPtr(Slot, FName(*Id));
                if (!Option) return false;
                Updated.Slots.Add(Slot, Option->Id);
                bHasRelevantField = true;
            }
        }
        if (Root->HasField(TEXT("underwear_mode")))
        {
            FString Mode;
            if (!Root->TryGetStringField(TEXT("underwear_mode"), Mode)) return false;
            Updated.UnderwearMode = ParseUnderwearMode(Mode);
            if (!Mode.Equals(UnderwearModeToString(Updated.UnderwearMode), ESearchCase::IgnoreCase)) return false;
            bHasRelevantField = true;
        }
        if (Root->HasField(TEXT("skin_tint")))
        {
            const TArray<TSharedPtr<FJsonValue>>* Tint = nullptr;
            if (!Root->TryGetArrayField(TEXT("skin_tint"), Tint) || !Tint || Tint->Num() != 3) return false;
            float Channels[3];
            for (int32 Index = 0; Index < 3; ++Index)
            {
                double Value = 0.0;
                const auto& Channel = (*Tint)[Index];
                if (Channel->Type != EJson::Number || !Channel->TryGetNumber(Value) || !FMath::IsFinite(Value))
                    return false;
                Channels[Index] = ClampSkinTintChannel(Value);
            }
            Updated.SkinTint = FLinearColor(Channels[0], Channels[1], Channels[2], 1.0f);
            bHasRelevantField = true;
        }
    }

    if (!bHasRelevantField) return false;
    State = MoveTemp(Updated);
    ApplyAll();
    BroadcastChanged(TEXT("section"));
    return true;
}

bool UCharacterCustomizationComponent::ImportStateFromJson(const FString& JsonString)
{
    LoadRegistry(false);
    TSharedPtr<FJsonObject> Root;
    if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(JsonString), Root) || !Root.IsValid())
    {
        return false;
    }

    FCharacterCustomizationState Loaded;
    double SchemaNum = static_cast<double>(GCurrentCustomizationSchemaVersion);
    if (Root->TryGetNumberField(TEXT("schema_version"), SchemaNum))
    {
        if (!FMath::IsFinite(SchemaNum))
        {
            return false;
        }
        Loaded.SchemaVersion = FMath::RoundToInt(SchemaNum);
    }
    if (Loaded.SchemaVersion < 1)
    {
        return false;
    }
    if (Loaded.SchemaVersion > GCurrentCustomizationSchemaVersion)
    {
        UE_LOG(LogTemp, Warning, TEXT("Customization JSON schema_version=%d is newer than supported=%d; migrating best-effort."),
            Loaded.SchemaVersion, GCurrentCustomizationSchemaVersion);
    }

    bool bHasAnyKnownField = ReadHiddenBodyZones(*Root, Loaded.HiddenBodyZonesMask);
    if (Root->HasTypedField<EJson::Object>(TEXT("wounds")))
    {
        LoadWoundAnchors();
        bHasAnyKnownField |= ReadWeatheringJson(*Root, Loaded.Weathering);
    }
    FString GenderStr;
    if (Root->TryGetStringField(TEXT("gender"), GenderStr))
    {
        Loaded.Gender = ParseGender(GenderStr);
        bHasAnyKnownField = true;
    }
    FString UnderwearStr;
    if (Root->TryGetStringField(TEXT("underwear_mode"), UnderwearStr))
    {
        Loaded.UnderwearMode = ParseUnderwearMode(UnderwearStr);
        bHasAnyKnownField = true;
    }
    bHasAnyKnownField |= Root->TryGetBoolField(TEXT("override_facial_hair_color"), Loaded.bOverrideFacialHairColor);
    bHasAnyKnownField |= Root->TryGetBoolField(TEXT("override_eyebrow_color"), Loaded.bOverrideEyebrowColor);
    bHasAnyKnownField |= Root->TryGetBoolField(TEXT("override_right_eye_color"), Loaded.bOverrideRightEyeColor);
    if (const TSharedPtr<FJsonObject>* BasesObj = nullptr; Root->TryGetObjectField(TEXT("face_bases"), BasesObj) && BasesObj)
    {
        bHasAnyKnownField = true;
        for (const auto& E : (*BasesObj)->Values)
        {
            double W = 0.0;
            if (E.Value->TryGetNumber(W) && FMath::IsFinite(W) && W > 0.0)
            {
                Loaded.FaceBaseWeights.Add(FName(*E.Key), static_cast<float>(W));
            }
        }
    }
    if (const TSharedPtr<FJsonObject>* SlotsObj = nullptr; Root->TryGetObjectField(TEXT("slots"), SlotsObj) && SlotsObj)
    {
        bHasAnyKnownField = true;
        for (const auto& E : (*SlotsObj)->Values)
        {
            FString S;
            if (E.Value->TryGetString(S))
            {
                const FName SlotKey(*E.Key);
                const FName AssetId(*S);
                if (FindOptionPtr(SlotKey, AssetId))
                {
                    Loaded.Slots.Add(SlotKey, AssetId);
                }
                else
                {
                    UE_LOG(LogTemp, Warning, TEXT("ImportStateFromJson: unknown/removed asset '%s' for slot '%s'; will use default."),
                        *S, *E.Key);
                }
            }
        }
    }
    if (const TSharedPtr<FJsonObject>* ScalarsObj = nullptr; Root->TryGetObjectField(TEXT("scalars"), ScalarsObj) && ScalarsObj)
    {
        bHasAnyKnownField = true;
        for (const auto& E : (*ScalarsObj)->Values)
        {
            double V = 0.0;
            if (E.Value->TryGetNumber(V) && FMath::IsFinite(V))
            {
                Loaded.Scalars.Add(FName(*E.Key), static_cast<float>(V));
            }
        }
    }
    if (const TArray<TSharedPtr<FJsonValue>>* TintArr = nullptr; Root->TryGetArrayField(TEXT("skin_tint"), TintArr) && TintArr->Num() >= 3)
    {
        double R = 1.0, G = 1.0, B = 1.0;
        if ((*TintArr)[0]->TryGetNumber(R) && (*TintArr)[1]->TryGetNumber(G) && (*TintArr)[2]->TryGetNumber(B))
        {
            Loaded.SkinTint = FLinearColor(ClampSkinTintChannel(R), ClampSkinTintChannel(G), ClampSkinTintChannel(B), 1.0f);
            bHasAnyKnownField = true;
        }
    }

    if (!bHasAnyKnownField)
    {
        UE_LOG(LogTemp, Warning, TEXT("ImportStateFromJson: JSON object contained no recognized customization fields."));
        return false;
    }

    // Backfill defaults, normalize bases, clamp scalars, and migrate schema version inside ApplyState
    return ApplyState(Loaded);
}

bool UCharacterCustomizationComponent::SaveStateToSlot(const FString& SlotName) const
{
    if (SlotName.IsEmpty()) return false;
    UCharacterCustomizationSaveGame* SaveObj = NewObject<UCharacterCustomizationSaveGame>();
    SaveObj->SchemaVersion = State.SchemaVersion;
    SaveObj->StateJson = ExportStateToJson();
    return UGameplayStatics::SaveGameToSlot(SaveObj, SlotName, 0);
}

bool UCharacterCustomizationComponent::LoadStateFromSlot(const FString& SlotName)
{
    if (SlotName.IsEmpty() || !UGameplayStatics::DoesSaveGameExist(SlotName, 0))
    {
        return false;
    }
    const UCharacterCustomizationSaveGame* SaveObj = Cast<UCharacterCustomizationSaveGame>(UGameplayStatics::LoadGameFromSlot(SlotName, 0));
    if (!SaveObj || SaveObj->StateJson.IsEmpty())
    {
        return false;
    }
    return ImportStateFromJson(SaveObj->StateJson);
}

bool UCharacterCustomizationComponent::ValidateRegistryAndBindings(FString& OutReport)
{
    LoadRegistry(false);
    TArray<FString> Issues;
    // Validate body morphs against the full unclothed SKM_ParametricBody even when a trimmed clothed body is active
    const USkeletalMesh* BodyAsset = !BodyMeshPath.IsEmpty()
        ? LoadObject<USkeletalMesh>(nullptr, *BodyMeshPath)
        : (BodyMesh ? BodyMesh->GetSkeletalMeshAsset() : nullptr);
    if (!BodyAsset && BodyMesh)
    {
        BodyAsset = BodyMesh->GetSkeletalMeshAsset();
    }
    const USkeletalMesh* FaceAsset = (FaceMesh && FaceMesh->GetSkeletalMeshAsset())
        ? FaceMesh->GetSkeletalMeshAsset()
        : (!FaceMeshPath.IsEmpty() ? LoadObject<USkeletalMesh>(nullptr, *FaceMeshPath) : nullptr);
    if (!bRegistryLoaded) Issues.Add(TEXT("Registry not loaded"));
    if (!BodyAsset) Issues.Add(TEXT("BodyMesh missing"));
    if (!FaceAsset) Issues.Add(TEXT("FaceMesh missing"));

    const auto FindFaceMaterial = [FaceAsset](FName SlotName) -> UMaterialInterface*
    {
        const FSkeletalMaterial* Slot = FaceAsset->GetMaterials().FindByPredicate(
            [SlotName](const FSkeletalMaterial& Material) { return Material.MaterialSlotName == SlotName; });
        return Slot ? Slot->MaterialInterface.Get() : nullptr;
    };
    const auto HasSurfaceBinding = [](const UMaterialInterface* Material, const FCharacterParameterDef& Def, bool bRequireActive)
    {
        if (!Material || (Def.MaterialScalar.IsNone() && Def.MaterialVector.IsNone())) return false;
        float Scalar;
        FLinearColor Vector;
        if ((!Def.MaterialScalar.IsNone() && !Material->GetScalarParameterValue(Def.MaterialScalar, Scalar))
            || (!Def.MaterialVector.IsNone() && !Material->GetVectorParameterValue(Def.MaterialVector, Vector)))
        {
            return false;
        }
        if (Def.Id == TEXT("skin_freckles"))
        {
            UTexture* Mask = nullptr;
            if (!Material->GetScalarParameterValue(FrecklesAmountParameter, Scalar)
                || !Material->GetTextureParameterValue(FrecklesMaskParameter, Mask) || !Mask)
            {
                return false;
            }
        }
#if WITH_EDITORONLY_DATA
        if (bRequireActive && !Def.MaterialSwitch.IsNone())
        {
            bool bEnabled = false;
            FGuid ExpressionId;
            return Material->GetStaticSwitchParameterValue(Def.MaterialSwitch, bEnabled, ExpressionId) && bEnabled;
        }
#endif
        return true;
    };

    if (BodyAsset && FaceAsset)
    {
        for (const FCharacterAssetOption& Base : FaceBases)
        {
            if (!FaceAsset->FindMorphTarget(Base.MorphName))
            {
                Issues.Add(FString::Printf(TEXT("Missing face base morph: %s"), *Base.MorphName.ToString()));
            }
        }
        for (const FCharacterParameterDef& Def : Parameters)
        {
            if (Def.Target == ECustomizationParamTarget::BodyMorph)
            {
                if (!Def.MorphPositive.IsNone() && !BodyAsset->FindMorphTarget(Def.MorphPositive))
                    Issues.Add(FString::Printf(TEXT("Missing body morph: %s"), *Def.MorphPositive.ToString()));
                if (!Def.MorphNegative.IsNone() && !BodyAsset->FindMorphTarget(Def.MorphNegative))
                    Issues.Add(FString::Printf(TEXT("Missing body morph: %s"), *Def.MorphNegative.ToString()));
                if (!Def.CoupledFaceMorphPositive.IsNone() && !FaceAsset->FindMorphTarget(Def.CoupledFaceMorphPositive))
                    Issues.Add(FString::Printf(TEXT("Missing coupled face morph: %s"), *Def.CoupledFaceMorphPositive.ToString()));
                if (!Def.CoupledFaceMorphNegative.IsNone() && !FaceAsset->FindMorphTarget(Def.CoupledFaceMorphNegative))
                    Issues.Add(FString::Printf(TEXT("Missing coupled face morph: %s"), *Def.CoupledFaceMorphNegative.ToString()));
            }
            else if (Def.Target == ECustomizationParamTarget::FaceMorph)
            {
                if (!Def.MorphPositive.IsNone() && !FaceAsset->FindMorphTarget(Def.MorphPositive))
                    Issues.Add(FString::Printf(TEXT("Missing face morph: %s"), *Def.MorphPositive.ToString()));
                if (!Def.MorphNegative.IsNone() && !FaceAsset->FindMorphTarget(Def.MorphNegative))
                    Issues.Add(FString::Printf(TEXT("Missing face morph: %s"), *Def.MorphNegative.ToString()));
            }
            else if (Def.Target == ECustomizationParamTarget::EyeMaterial && !Def.MaterialScalar.IsNone())
            {
                const UMaterialInterface* Material = FindFaceMaterial(Def.EyeMaterialSlot);
                float Value = 0.0f;
                if (!Material || !Material->GetScalarParameterValue(Def.MaterialScalar, Value))
                {
                    Issues.Add(FString::Printf(TEXT("Missing eye material scalar [%s]: %s / %s"),
                        *Def.Id.ToString(), *Def.EyeMaterialSlot.ToString(), *Def.MaterialScalar.ToString()));
                }
            }
            else if (Def.Target == ECustomizationParamTarget::TeethMaterial
                && !HasSurfaceBinding(FindFaceMaterial(Def.MaterialSlot), Def, true))
            {
                Issues.Add(FString::Printf(TEXT("Missing teeth material binding [%s]: %s"),
                    *Def.Id.ToString(), *Def.MaterialSlot.ToString()));
            }
        }
    }
    if (FaceAsset)
    {
        for (const auto& Entry : CloudyEyeMaterialPaths)
        {
            const UMaterialInterface* Material = FindFaceMaterial(Entry.Key);
            const UMaterialInstance* Variant = Cast<UMaterialInstance>(LoadCachedMaterial(Entry.Value));
            if (!Material || !Variant || Variant->Parent != Material)
            {
                Issues.Add(FString::Printf(TEXT("Missing or mismatched cloudy eye material [%s]: %s"),
                    *Entry.Key.ToString(), *Entry.Value));
            }
        }
    }

    TArray<uint8> ZoneMap;
    if (!BodyVisibilityZoneMapPath.IsEmpty() && !LoadBodyVisibilityZoneMap(BodyVisibilityZoneMapPath, ZoneMap))
    {
        Issues.Add(FString::Printf(TEXT("Invalid body visibility zone map: %s"), *BodyVisibilityZoneMapPath));
    }

    if (!LoadWoundAnchors())
    {
        Issues.Add(FString::Printf(TEXT("Invalid wound anchor map: %s"), *WoundAnchorMapPath));
    }

    // Validate all registered skin materials, groom assets, groom bindings, and baked scalp textures
    int32 ValidSkins = 0;
    int32 ValidGrooms = 0;
    int32 ValidBakedTextures = 0;
    for (const auto& SlotEntry : SlotOptions)
    {
        const FName SlotId = SlotEntry.Key;
        const bool bIsSkin = (SlotId == TEXT("skin"));
        for (const FCharacterAssetOption& Opt : SlotEntry.Value)
        {
            if (bIsSkin)
            {
                UMaterialInterface* FaceMaterial = LoadCachedMaterial(Opt.PrimaryAssetPath);
                if (!FaceMaterial)
                {
                    Issues.Add(FString::Printf(TEXT("Missing skin face material [%s]: %s"), *Opt.Id.ToString(), *Opt.PrimaryAssetPath));
                }
                UMaterialInterface* BodyMaterial = LoadCachedMaterial(Opt.SecondaryAssetPath);
                if (!BodyMaterial)
                {
                    Issues.Add(FString::Printf(TEXT("Missing skin body material [%s]: %s"), *Opt.Id.ToString(), *Opt.SecondaryAssetPath));
                }
                else if (!BodyVisibilityZoneMapPath.IsEmpty())
                {
                    UTexture* DefaultMask = nullptr;
                    bool bBodyHider = true;
#if WITH_EDITORONLY_DATA
                    FGuid ExpressionId;
                    bBodyHider = BodyMaterial->GetStaticSwitchParameterValue(FName(TEXT("Use Body Hider")), bBodyHider, ExpressionId) && bBodyHider;
#endif
                    if (BodyMaterial->GetBlendMode() != BLEND_Masked || !bBodyHider
                        || !BodyMaterial->GetTextureParameterValue(BodyHideMaskParameter, DefaultMask) || !DefaultMask)
                    {
                        Issues.Add(FString::Printf(TEXT("Missing native body hider on skin [%s]"), *Opt.Id.ToString()));
                    }
                }
                ValidateWeatheringMaterial(Opt.WeatheringFaceMaterialPath, FaceMaterial, Issues);
                ValidateWeatheringMaterial(Opt.WeatheringBodyMaterialPath, BodyMaterial, Issues);
                for (const FCharacterParameterDef& Def : Parameters)
                {
                    const bool bBodySkin = Def.Target == ECustomizationParamTarget::SkinMaterial;
                    if (!bBodySkin && Def.Target != ECustomizationParamTarget::FaceSkinMaterial) continue;
                    if (!HasSurfaceBinding(FaceMaterial, Def, true))
                        Issues.Add(FString::Printf(TEXT("Missing face skin binding [%s / %s]"), *Opt.Id.ToString(), *Def.Id.ToString()));
                    if (!HasSurfaceBinding(BodyMaterial, Def, bBodySkin))
                        Issues.Add(FString::Printf(TEXT("Missing body skin binding [%s / %s]"), *Opt.Id.ToString(), *Def.Id.ToString()));
                    if (Def.Id == TEXT("skin_freckles") && Opt.Id == TEXT("freckles") && FaceMaterial)
                    {
                        UTexture* Mask = nullptr;
                        UTexture* Placeholder = nullptr;
                        FaceMaterial->GetMaterial()->GetTextureParameterValue(FrecklesMaskParameter, Placeholder);
                        if (!FaceMaterial->GetTextureParameterValue(FrecklesMaskParameter, Mask) || !Mask || Mask == Placeholder)
                            Issues.Add(TEXT("Missing patterned FrecklesMask on freckles skin"));
                    }
                }
                ++ValidSkins;
                continue;
            }

            // Skip genuine "none" entries (FName("none") == NAME_None with empty asset paths)
            if (Opt.Id.IsNone() && Opt.PrimaryAssetPath.IsEmpty() && Opt.SecondaryAssetPath.IsEmpty())
            {
                continue;
            }
            if (Opt.PrimaryAssetPath.IsEmpty() || !LoadObject<UGroomAsset>(nullptr, *Opt.PrimaryAssetPath))
            {
                Issues.Add(FString::Printf(TEXT("Missing groom [%s/%s]: %s"), *SlotId.ToString(), *Opt.Id.ToString(), *Opt.PrimaryAssetPath));
            }
            if (Opt.SecondaryAssetPath.IsEmpty() || !LoadObject<UGroomBindingAsset>(nullptr, *Opt.SecondaryAssetPath))
            {
                Issues.Add(FString::Printf(TEXT("Missing groom binding [%s/%s]: %s"), *SlotId.ToString(), *Opt.Id.ToString(), *Opt.SecondaryAssetPath));
            }
            if (!Opt.TertiaryAssetPath.IsEmpty())
            {
                if (!LoadCachedTexture(Opt.TertiaryAssetPath))
                {
                    Issues.Add(FString::Printf(TEXT("Missing baked texture [%s/%s]: %s"), *SlotId.ToString(), *Opt.Id.ToString(), *Opt.TertiaryAssetPath));
                }
                else
                {
                    ++ValidBakedTextures;
                }
            }
            ++ValidGrooms;
        }
    }
    if (!LoadCachedTexture(GDefaultBakedGroomTexturePath))
    {
        Issues.Add(FString::Printf(TEXT("Missing default baked texture: %s"), GDefaultBakedGroomTexturePath));
    }

    // Validate all presets reference existing bases, slots, and parameters
    for (const FCharacterPresetDef& Preset : Presets)
    {
        for (const auto& B : Preset.FaceBases)
        {
            if (!FaceBases.ContainsByPredicate([Key = B.Key](const FCharacterAssetOption& O) { return O.Id == Key; }))
            {
                Issues.Add(FString::Printf(TEXT("Preset '%s' unknown face base: %s"), *Preset.Id.ToString(), *B.Key.ToString()));
            }
        }
        for (const auto& S : Preset.Slots)
        {
            if (!FindOptionPtr(S.Key, S.Value))
            {
                Issues.Add(FString::Printf(TEXT("Preset '%s' unknown slot option: %s=%s"), *Preset.Id.ToString(), *S.Key.ToString(), *S.Value.ToString()));
            }
        }
        for (const auto& P : Preset.Scalars)
        {
            if (!FindParamDefPtr(P.Key))
            {
                Issues.Add(FString::Printf(TEXT("Preset '%s' unknown scalar: %s"), *Preset.Id.ToString(), *P.Key.ToString()));
            }
        }
    }

    // Verify lossless JSON serialization round-trip and restore live state cleanly
    const FString SnapshotA = ExportStateToJson();
    const FCharacterCustomizationState Saved = State;
    const bool bImported = ImportStateFromJson(SnapshotA);
    const FString SnapshotB = ExportStateToJson();
    State = Saved;
    ApplyAll();
    if (!bImported || SnapshotA != SnapshotB)
    {
        Issues.Add(TEXT("JSON serialization round-trip mismatch"));
    }

    OutReport = Issues.IsEmpty()
        ? FString::Printf(TEXT("OK (params=%d, bases=%d, skins=%d, grooms=%d, baked=%d, presets=%d)"),
            Parameters.Num(), FaceBases.Num(), ValidSkins, ValidGrooms, ValidBakedTextures, Presets.Num())
        : FString::Join(Issues, TEXT("; "));
    return Issues.IsEmpty();
}

void UCharacterCustomizationComponent::BroadcastChanged(FName ChangedKey)
{
    OnAppearanceChanged.Broadcast(ChangedKey);
}
