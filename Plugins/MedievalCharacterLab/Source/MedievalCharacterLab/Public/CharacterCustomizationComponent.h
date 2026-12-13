#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "CharacterCustomizationTypes.h"
#include "CharacterCustomizationComponent.generated.h"

class UGroomComponent;
class UMaterialInstanceDynamic;
class UMaterialInterface;
class UMeshComponent;
class USkeletalMesh;
class USkeletalMeshComponent;
class UTexture2D;

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnCharacterAppearanceChanged, FName, ChangedKey);

/**
 * Self-contained, portable runtime character customization component (C++ & Blueprint).
 * Zero dependency on editor-only MetaHuman plugins, AFittingCharacter, or any specific UI.
 *
 * Integration in any UE5 project:
 *   1. Add UCharacterCustomizationComponent to any ACharacter / AActor.
 *   2. Call InitializeOnMesh(GetMesh()) (auto-creates Face & 5 Groom components) OR BindComponents(...).
 *   3. Drive appearance via SetScalarParameter, SetFaceBaseBlend, SetAssetSlot, SetGender, ApplyPreset,
 *      ExportStateToJson / ImportStateFromJson, or SaveStateToSlot / LoadStateFromSlot.
 */
UCLASS(ClassGroup = (Character), BlueprintType, Blueprintable, meta = (BlueprintSpawnableComponent))
class MEDIEVALCHARACTERLAB_API UCharacterCustomizationComponent : public UActorComponent
{
    GENERATED_BODY()

public:
    UCharacterCustomizationComponent();

    /** Content-relative path to the unified JSON parameter & asset registry. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Customization|Config")
    FString RegistryRelativePath = TEXT("CharacterLab/MetaHuman/CustomizationRegistry.json");

    /**
     * When true, the "height" scalar rescales the owning Actor (and adjusts ACharacter capsule height).
     * Set to false if your game applies GetHeightScaleMultiplier() via its own camera/mesh/capsule logic.
     */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Customization|Config")
    bool bApplyHeightToActorScale = true;

    /**
     * When true (and Owner is an ACharacter), scales CharacterMovement->JumpZVelocity proportionally to
     * Sqrt(HeightScale) relative to the character's initial JumpZVelocity. Disabled by default so
     * external games retain full control over movement physics.
     */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Customization|Config")
    bool bScaleCharacterJumpVelocity = false;

    /** Fired whenever any parameter, face base, slot, gender, or preset changes. */
    UPROPERTY(BlueprintAssignable, Category = "Customization|Events")
    FOnCharacterAppearanceChanged OnAppearanceChanged;

    // -------------------------------------------------------------------------
    // Setup & Binding (works on ANY ACharacter / AActor)
    // -------------------------------------------------------------------------

    /** Loads the JSON registry if not already loaded. Safe to call repeatedly. */
    UFUNCTION(BlueprintCallable, Category = "Customization|Setup")
    bool LoadRegistry(bool bForceReload = false);

    /**
     * One-call portable setup for any external project: loads SKM_ParametricBody on InBodyMesh (if unset),
     * creates and attaches MetaHumanFace (with UMetaHumanFaceFollowAnimInstance) and all 5 UGroomComponents
     * (hair, beard, mustache, eyebrows, eyelashes), then applies defaults.
     */
    UFUNCTION(BlueprintCallable, Category = "Customization|Setup")
    bool InitializeOnMesh(USkeletalMeshComponent* InBodyMesh, bool bApplyDefaultAppearance = true);

    /** Bind existing scene components (e.g. from a custom character class that owns its own subobjects). */
    UFUNCTION(BlueprintCallable, Category = "Customization|Setup")
    bool BindComponents(
        USkeletalMeshComponent* InBodyMesh,
        USkeletalMeshComponent* InFaceMesh,
        UGroomComponent* InHairGroom,
        UGroomComponent* InBeardGroom,
        UGroomComponent* InMustacheGroom,
        UGroomComponent* InEyebrowsGroom,
        UGroomComponent* InEyelashesGroom);

    /** Optional extra skeletal mesh components (e.g. outfits/accessories) that mirror body morph targets. */
    UFUNCTION(BlueprintCallable, Category = "Customization|Setup")
    void SetMorphFollowerMeshes(const TArray<USkeletalMeshComponent*>& Followers);

    /** Re-applies all morphs, grooms, skin, eye, and hair materials to currently bound meshes. */
    UFUNCTION(BlueprintCallable, Category = "Customization|Setup")
    void ApplyAll();

    // -------------------------------------------------------------------------
    // Registry Introspection (drive any UI dynamically from Blueprint or C++)
    // -------------------------------------------------------------------------

    UFUNCTION(BlueprintPure, Category = "Customization|Registry")
    bool IsRegistryLoaded() const { return bRegistryLoaded; }

    UFUNCTION(BlueprintPure, Category = "Customization|Registry")
    TArray<FCharacterParameterDef> GetAllParameters() const { return Parameters; }

    UFUNCTION(BlueprintPure, Category = "Customization|Registry")
    TArray<FCharacterParameterDef> GetParametersByCategory(FName Category) const;

    UFUNCTION(BlueprintPure, Category = "Customization|Registry")
    TArray<FName> GetParameterCategories() const;

    UFUNCTION(BlueprintPure, Category = "Customization|Registry")
    bool FindParameter(FName ParamId, FCharacterParameterDef& OutDef) const;

    UFUNCTION(BlueprintPure, Category = "Customization|Registry")
    TArray<FCharacterAssetOption> GetFaceBases() const { return FaceBases; }

    /** Valid SlotIds: "skin", "hair", "beard", "mustache", "eyebrows", "eyelashes". */
    UFUNCTION(BlueprintPure, Category = "Customization|Registry")
    TArray<FCharacterAssetOption> GetAssetOptions(FName SlotId) const;

    UFUNCTION(BlueprintPure, Category = "Customization|Registry")
    TArray<FCharacterPresetDef> GetPresets() const { return Presets; }

    // -------------------------------------------------------------------------
    // Universal Runtime Customization API
    // -------------------------------------------------------------------------

    UFUNCTION(BlueprintCallable, Category = "Customization|Parameters")
    bool SetScalarParameter(FName ParamId, float Value);

    UFUNCTION(BlueprintPure, Category = "Customization|Parameters")
    float GetScalarParameter(FName ParamId) const;

    UFUNCTION(BlueprintCallable, Category = "Customization|Parameters")
    bool SetGender(ECharacterGender NewGender, bool bApplyGenderDefaults = true);

    UFUNCTION(BlueprintPure, Category = "Customization|Parameters")
    ECharacterGender GetGender() const { return State.Gender; }

    /** Returns the uniform scale multiplier (0.90 .. 1.10) corresponding to the current "height" scalar. */
    UFUNCTION(BlueprintPure, Category = "Customization|Parameters")
    float GetHeightScaleMultiplier() const;

    /** Explicitly controls base-body underwear visibility (useful when equipping external outfits/armor). */
    UFUNCTION(BlueprintCallable, Category = "Customization|Assets")
    void SetUnderwearMode(ECustomizationUnderwearMode NewMode);

    UFUNCTION(BlueprintPure, Category = "Customization|Assets")
    ECustomizationUnderwearMode GetUnderwearMode() const { return State.UnderwearMode; }

    /** Convenience toggle for hiding or showing base-body underwear layers. */
    UFUNCTION(BlueprintCallable, Category = "Customization|Assets")
    void SetShowUnderwear(bool bShowTop, bool bShowBottom = true);

    UFUNCTION(BlueprintCallable, Category = "Customization|Body")
    void SetHiddenBodyZonesMask(UPARAM(meta = (Bitmask, BitmaskEnum = "/Script/MedievalCharacterLab.EBodyVisibilityZone")) int32 ZoneBitmask);

    UFUNCTION(BlueprintPure, Category = "Customization|Body")
    int32 GetHiddenBodyZonesMask() const { return State.HiddenBodyZonesMask; }

    UFUNCTION(BlueprintCallable, Category = "Customization|Body")
    void SetBodyZoneHidden(EBodyVisibilityZone Zone, bool bHidden);

    UFUNCTION(BlueprintPure, Category = "Customization|Body")
    bool IsBodyZoneHidden(EBodyVisibilityZone Zone) const;

    UFUNCTION(BlueprintCallable, Category = "Customization|Body")
    void ClearHiddenBodyZones();

    /** Equips a runtime outfit. Passing a null mesh detaches the slot. */
    UFUNCTION(BlueprintCallable, Category = "Customization|Outfits")
    USkeletalMeshComponent* AttachOutfitSlot(FName SlotId, USkeletalMesh* Mesh,
        UPARAM(meta = (Bitmask, BitmaskEnum = "/Script/MedievalCharacterLab.EBodyVisibilityZone")) int32 HiddenBodyZonesMask = 0,
        bool bHideTopUnderwear = false, bool bHideHair = false);

    UFUNCTION(BlueprintCallable, Category = "Customization|Outfits")
    bool DetachOutfitSlot(FName SlotId);

    UFUNCTION(BlueprintCallable, Category = "Customization|Outfits")
    void ClearOutfitSlots();

    UFUNCTION(BlueprintPure, Category = "Customization|Outfits")
    USkeletalMeshComponent* GetOutfitSlotMeshComponent(FName SlotId) const;

    UFUNCTION(BlueprintPure, Category = "Customization|Outfits")
    int32 GetEffectiveHiddenBodyZonesMask() const;

    /** Sets normalized multi-base face weights (sum clamped <= 1.0). */
    UFUNCTION(BlueprintCallable, Category = "Customization|Face")
    bool SetFaceBaseWeights(const TMap<FName, float>& Weights);

    /** Convenience 2-base mixer: blends BaseA (1-Alpha) and BaseB (Alpha). */
    UFUNCTION(BlueprintCallable, Category = "Customization|Face")
    bool SetFaceBaseBlend(FName BaseA, FName BaseB, float Alpha);

    UFUNCTION(BlueprintPure, Category = "Customization|Face")
    TMap<FName, float> GetFaceBaseWeights() const { return State.FaceBaseWeights; }

    /** Selects an option by ID in any asset slot ("skin", "hair", "beard", "mustache", "eyebrows", "eyelashes"). */
    UFUNCTION(BlueprintCallable, Category = "Customization|Assets")
    bool SetAssetSlot(FName SlotId, FName AssetId);

    UFUNCTION(BlueprintPure, Category = "Customization|Assets")
    FName GetAssetSlot(FName SlotId) const;

    /** Steps forward (+1) or backward (-1) through a slot's registered options. */
    UFUNCTION(BlueprintCallable, Category = "Customization|Assets")
    FName CycleAssetSlot(FName SlotId, int32 Delta = 1);

    /** Convenience linear-color helpers mapped onto registry shader scalars. */
    UFUNCTION(BlueprintCallable, Category = "Customization|Colors")
    void SetHairColor(FLinearColor Color);

    /** Toggle the beard and mustache override. Set its values via the facial_hair_* registry scalars. */
    UFUNCTION(BlueprintCallable, Category = "Customization|Colors")
    void SetFacialHairColorOverrideEnabled(bool bEnabled);

    /** Toggle the eyebrow override. Set its values via the eyebrows_* registry scalars. */
    UFUNCTION(BlueprintCallable, Category = "Customization|Colors")
    void SetEyebrowColorOverrideEnabled(bool bEnabled);

    UFUNCTION(BlueprintCallable, Category = "Customization|Colors")
    void SetEyeColor(FLinearColor Color);

    /** Set both right iris color scalars and enable the override in one update. */
    UFUNCTION(BlueprintCallable, Category = "Customization|Colors")
    bool SetRightEyeColor(float Hue, float Value);

    /** Toggle independent right iris color while retaining the stored right-eye values. */
    UFUNCTION(BlueprintCallable, Category = "Customization|Colors")
    void SetRightEyeColorOverrideEnabled(bool bEnabled);

    UFUNCTION(BlueprintCallable, Category = "Customization|Colors")
    void SetSkinTint(FLinearColor Tint);

    UFUNCTION(BlueprintPure, Category = "Customization|Colors")
    FLinearColor GetSkinTint() const { return State.SkinTint; }

    UFUNCTION(BlueprintCallable, Category = "Customization|Wounds")
    void AddBloodAtZone(EWoundZone Zone, float Intensity = 0.7f, int32 Seed = 0);

    UFUNCTION(BlueprintCallable, Category = "Customization|Wounds")
    bool AddWoundAtBone(FName BoneName, float Intensity = 0.85f, float RadiusCm = 8.0f,
        EWoundStampStyle Style = EWoundStampStyle::Splatter, float AngleDeg = 0.0f, int32 Seed = 0);

    UFUNCTION(BlueprintCallable, Category = "Customization|Wounds")
    void AddDirtAtZone(EWoundZone Zone, float Intensity = 0.6f, int32 Seed = 0);

    UFUNCTION(BlueprintCallable, Category = "Customization|Wounds")
    void SetSkinBlood(float Amount);

    UFUNCTION(BlueprintPure, Category = "Customization|Wounds")
    float GetSkinBlood() const { return State.Weathering.Blood; }

    UFUNCTION(BlueprintCallable, Category = "Customization|Wounds")
    void SetSkinBloodDryness(float Dryness);

    UFUNCTION(BlueprintPure, Category = "Customization|Wounds")
    float GetSkinBloodDryness() const { return State.Weathering.Dryness; }

    UFUNCTION(BlueprintCallable, Category = "Customization|Wounds")
    void SetSkinDirt(float Amount);

    UFUNCTION(BlueprintPure, Category = "Customization|Wounds")
    float GetSkinDirt() const { return State.Weathering.Dirt; }

    UFUNCTION(BlueprintCallable, Category = "Customization|Wounds")
    void WashOff(float Amount = 0.5f);

    UFUNCTION(BlueprintCallable, Category = "Customization|Wounds")
    void ClearBlood();

    UFUNCTION(BlueprintCallable, Category = "Customization|Wounds")
    void ClearDirt();

    UFUNCTION(BlueprintCallable, Category = "Customization|Wounds")
    void ClearWounds();

    UFUNCTION(BlueprintPure, Category = "Customization|Wounds")
    bool HasActiveBloodOrDirt() const;

    // -------------------------------------------------------------------------
    // Presets, Reset & Portable Serialization
    // -------------------------------------------------------------------------

    UFUNCTION(BlueprintCallable, Category = "Customization|Presets")
    bool ApplyPreset(FName PresetId);

    UFUNCTION(BlueprintCallable, Category = "Customization|Presets")
    void ResetToDefaults();

    UFUNCTION(BlueprintCallable, Category = "Customization|Presets")
    void ResetCategory(FName Category);

    UFUNCTION(BlueprintCallable, Category = "Customization|Presets")
    bool ResetRegion(FName RegionId);

    UFUNCTION(BlueprintCallable, Category = "Customization|Presets")
    void ResetFace();

    UFUNCTION(BlueprintCallable, Category = "Customization|Presets")
    void ResetBody();

    UFUNCTION(BlueprintCallable, Category = "Customization|Presets")
    bool ApplyFacePreset(FName PresetId);

    UFUNCTION(BlueprintCallable, Category = "Customization|Presets")
    bool ApplyBodyPreset(FName PresetId);

    UFUNCTION(BlueprintCallable, Category = "Customization|Presets")
    bool RandomizeAppearance(int32 Seed, ECharacterGender Gender, EMedievalNpcArchetype Archetype = EMedievalNpcArchetype::Any);

    UFUNCTION(BlueprintPure, Category = "Customization|Serialization")
    FCharacterCustomizationState GetState() const { return State; }

    UFUNCTION(BlueprintCallable, Category = "Customization|Serialization")
    bool ApplyState(const FCharacterCustomizationState& NewState);

    /** Portable versioned JSON string (usable in saves, databases, or replication). */
    UFUNCTION(BlueprintPure, Category = "Customization|Serialization")
    FString ExportStateToJson() const;

    UFUNCTION(BlueprintCallable, Category = "Customization|Serialization")
    bool ImportStateFromJson(const FString& JsonString);

    UFUNCTION(BlueprintPure, Category = "Customization|Serialization")
    FString ExportSectionToJson(ECustomizationSection Section) const;

    /** Merges the supplied fields of one section into the current state. */
    UFUNCTION(BlueprintCallable, Category = "Customization|Serialization")
    bool ImportSectionFromJson(const FString& JsonString, ECustomizationSection Section);

    UFUNCTION(BlueprintCallable, Category = "Customization|Serialization")
    bool SaveStateToSlot(const FString& SlotName = TEXT("CharacterCustomization")) const;

    UFUNCTION(BlueprintCallable, Category = "Customization|Serialization")
    bool LoadStateFromSlot(const FString& SlotName = TEXT("CharacterCustomization"));

    /** Computes anatomically bounded effective body morph weights (pos/neg) from raw slider scalars without modifying saved state. */
    static void ComputeEffectiveBodyScalars(const TMap<FName, float>& RawScalars, TMap<FName, float>& OutEffectiveScalars);

    /** Re-applies morphs or material layers directly (useful after animation/mesh swaps without rebuilding grooms). */
    UFUNCTION(BlueprintCallable, Category = "Customization|Setup")
    void ApplyBodyAndFaceMorphs();

    UFUNCTION(BlueprintCallable, Category = "Customization|Setup")
    void ApplySkinAndEyeMaterials();

    UFUNCTION(BlueprintCallable, Category = "Customization|Setup")
    void ApplyGroomMaterials();

    /** Validates registry morph targets, material bindings, skin and groom assets, presets, and JSON round-trip. */
    UFUNCTION(BlueprintCallable, Category = "Customization|Diagnostics")
    bool ValidateRegistryAndBindings(FString& OutReport);

    // -------------------------------------------------------------------------
    // Accessors for bound components
    // -------------------------------------------------------------------------

    UFUNCTION(BlueprintPure, Category = "Customization|Setup")
    USkeletalMeshComponent* GetBodyMesh() const { return BodyMesh; }

    UFUNCTION(BlueprintPure, Category = "Customization|Setup")
    USkeletalMeshComponent* GetFaceMesh() const { return FaceMesh; }

protected:
    void BeginPlay() override;

private:
    struct FWoundAnchor
    {
        FVector2f UV;
        float Scale = 0.0f;
        bool bFace = false;
    };

    bool LoadWoundAnchors();
    void AddWeatheringStamp(const FCharacterWoundStamp& Stamp);
    void RefreshWeathering(bool bMasksChanged = true);
    void UpdateWeatheringMasks();
    void BindWeatheringMasks(UMaterialInstanceDynamic* MID, bool bFace);
    void ValidateWeatheringMaterial(const FString& Path, const UMaterialInterface* Parent, TArray<FString>& Issues);
    void WriteWeatheringJson(class FJsonObject& Root) const;
    bool ReadWeatheringJson(const FJsonObject& Root, FCharacterWeatheringState& Loaded) const;

    FString WoundAnchorMapPath;
    TMap<FName, FWoundAnchor> WoundBones;
    TMap<FName, FWoundAnchor> WoundFaceZones;
    bool bWeatheringMasksDirty = true;

    UPROPERTY(Transient)
    TObjectPtr<UTexture2D> FaceBloodMask;
    UPROPERTY(Transient)
    TObjectPtr<UTexture2D> BodyBloodMask;
    UPROPERTY(Transient)
    TObjectPtr<UTexture2D> FaceDirtMask;
    UPROPERTY(Transient)
    TObjectPtr<UTexture2D> BodyDirtMask;

    struct FOutfitSlot
    {
        TWeakObjectPtr<USkeletalMeshComponent> Component;
        int32 HiddenBodyZonesMask = 0;
        bool bHideTopUnderwear = false;
        bool bHideHair = false;
    };

    void RefreshOutfitAppearance();
    bool ShouldHideOutfitHair() const;
    const FCharacterParameterDef* FindParamDefPtr(FName ParamId) const;
    const FCharacterAssetOption* FindOptionPtr(FName SlotId, FName AssetId) const;
    UGroomComponent* ResolveGroomComponent(FName SlotId) const;

    void ApplyHeightScale(float HeightParam);
    void ApplyGroomSlot(FName SlotId, bool bRefreshMaterials = true);
    void SyncScalpBakedOverlay();
    FVector3f GetEffectiveGroomColor(FName SlotId) const;
    bool ApplySectionPreset(FName PresetId, ECustomizationSection Section);
    void ApplySectionScalars(ECustomizationSection Section, const FCharacterPresetDef* Preset);
    void NormalizeFaceBases(FCharacterCustomizationState& TargetState) const;
    FString SerializeSection(ECustomizationSection Section) const;
    void PopulateMissingStateDefaults(FCharacterCustomizationState& TargetState) const;
    UMaterialInstanceDynamic* GetOrCreateMID(UMeshComponent* MeshComp, int32 SlotIdx, UMaterialInterface* DesiredParent = nullptr);
    UMaterialInstanceDynamic* GetEyeMID(int32 SlotIdx, bool bCloudy);
    void ApplySurfaceMaterialParameter(const FCharacterParameterDef& Def, bool bInitializeTeeth = false);
    UTexture2D* LoadCachedTexture(const FString& AssetPath);
    UMaterialInterface* LoadCachedMaterial(const FString& AssetPath);
    UTexture2D* GetBlankUnderwearMask();
    void ApplyBodyVisibilityMask(UMaterialInstanceDynamic* BodyMID);
    bool EnsureBodyVisibilityZoneMap();
    UTexture2D* GetBodyVisibilityMaskTexture();
    void BroadcastChanged(FName ChangedKey);

    bool bRegistryLoaded = false;
    float BaseJumpZVelocity = 0.0f;
    FString BodyMeshPath;
    FString BodyClothedMeshPath;
    FString FaceMeshPath;
    FString BodyVisibilityZoneMapPath;
    TArray<uint8> BodyVisibilityZoneMap;
    bool bAppliedBodyVisibilityMask = false;
    TMap<FName, FString> CloudyEyeMaterialPaths;

    TArray<FCharacterParameterDef> Parameters;
    TMap<FName, int32> ParamIndexById;
    TArray<FCharacterAssetOption> FaceBases;
    TMap<FName, TArray<FCharacterAssetOption>> SlotOptions;
    TArray<FCharacterPresetDef> Presets;

    FCharacterCustomizationState State;
    TMap<FName, FOutfitSlot> OutfitSlots;

    UPROPERTY(Transient)
    TObjectPtr<USkeletalMeshComponent> BodyMesh;
    UPROPERTY(Transient)
    TObjectPtr<USkeletalMeshComponent> FaceMesh;
    UPROPERTY(Transient)
    TMap<int32, TObjectPtr<UMaterialInstanceDynamic>> InactiveEyeMIDs;
    UPROPERTY(Transient)
    TMap<TObjectPtr<UMaterialInstanceDynamic>, int32> MaterialMIDsBySlot;
    UPROPERTY(Transient)
    TMap<FName, TObjectPtr<UGroomComponent>> GroomComponents;
    UPROPERTY(Transient)
    TArray<TObjectPtr<USkeletalMeshComponent>> MorphFollowers;
    UPROPERTY(Transient)
    TMap<FString, TObjectPtr<UTexture2D>> CachedTextures;
    UPROPERTY(Transient)
    TMap<FString, TObjectPtr<UMaterialInterface>> CachedBaseMaterials;
    UPROPERTY(Transient)
    TObjectPtr<UTexture2D> CachedBlankUnderwearMask;
    UPROPERTY(Transient)
    TMap<int32, TObjectPtr<UTexture2D>> CachedBodyVisibilityMasks;
};
