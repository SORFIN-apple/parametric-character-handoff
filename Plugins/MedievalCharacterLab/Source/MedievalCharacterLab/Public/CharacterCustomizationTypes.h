#pragma once

#include "CoreMinimal.h"
#include "GameFramework/SaveGame.h"
#include "CharacterCustomizationTypes.generated.h"

UENUM(BlueprintType)
enum class ECharacterGender : uint8
{
    Male UMETA(DisplayName = "Male"),
    Female UMETA(DisplayName = "Female")
};

UENUM(BlueprintType)
enum class ECustomizationSection : uint8
{
    Full,
    Face,
    Body,
    HairAndStyle
};

UENUM(BlueprintType)
enum class EMedievalNpcArchetype : uint8
{
    Any,
    Peasant,
    Guard,
    Noble,
    Elder,
    Monk,
    Bandit
};

UENUM(BlueprintType)
enum class ECustomizationUnderwearMode : uint8
{
    /** Follows body_sex scalar: female shows top+bottom, male shows bottom only. */
    AutoBySex UMETA(DisplayName = "Auto By Sex"),
    TopAndBottom UMETA(DisplayName = "Top And Bottom"),
    BottomOnly UMETA(DisplayName = "Bottom Only"),
    /** Hides both top and bottom underwear layers (for full outfit/armor coverage). */
    Hidden UMETA(DisplayName = "Hidden")
};

UENUM(BlueprintType, meta = (Bitflags, UseEnumValuesAsMaskValuesInEditor = "true"))
enum class EBodyVisibilityZone : uint8
{
    None = 0,
    Torso = 1 << 0,
    UpperArms = 1 << 1,
    Forearms = 1 << 2,
    Hands = 1 << 3,
    Pelvis = 1 << 4,
    Thighs = 1 << 5,
    Calves = 1 << 6,
    Feet = 1 << 7
};
ENUM_CLASS_FLAGS(EBodyVisibilityZone);

UENUM(BlueprintType)
enum class EWoundZone : uint8
{
    Face, Forehead, LeftCheek, RightCheek, Nose, JawChin, Neck,
    Torso, UpperArms, Forearms, Hands, Pelvis, Thighs, Calves, Feet, AllBody, All
};

UENUM(BlueprintType)
enum class EWoundStampStyle : uint8
{
    Splatter, Slash, Graze
};

USTRUCT()
struct MEDIEVALCHARACTERLAB_API FCharacterWoundStamp
{
    GENERATED_BODY()

    UPROPERTY()
    FName Bone;
    UPROPERTY()
    EWoundZone Zone = EWoundZone::Face;
    UPROPERTY()
    EWoundStampStyle Style = EWoundStampStyle::Splatter;
    UPROPERTY()
    float Intensity = 0.0f;
    UPROPERTY()
    float RadiusCm = 8.0f;
    UPROPERTY()
    float AngleDeg = 0.0f;
    UPROPERTY()
    int32 Seed = 0;
    UPROPERTY()
    bool bDirt = false;
};

USTRUCT()
struct MEDIEVALCHARACTERLAB_API FCharacterWeatheringState
{
    GENERATED_BODY()

    UPROPERTY()
    float Blood = 0.0f;
    UPROPERTY()
    float Dryness = 0.0f;
    UPROPERTY()
    float Dirt = 0.0f;
    UPROPERTY()
    TArray<FCharacterWoundStamp> Stamps;
};

UENUM(BlueprintType)
enum class ECustomizationParamTarget : uint8
{
    BodyMorph,
    FaceMorph,
    ActorScale,
    HairMaterial,
    EyeMaterial,
    SkinMaterial,
    FaceSkinMaterial,
    TeethMaterial
};

/** Single parameter definition exposed by the unified Customization Registry (C++ & Blueprint). */
USTRUCT(BlueprintType)
struct MEDIEVALCHARACTERLAB_API FCharacterParameterDef
{
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Customization|Registry")
    FName Id;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Customization|Registry")
    FText DisplayName;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Customization|Registry")
    FText Description;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Customization|Registry")
    FName Category;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Customization|Registry")
    ECustomizationParamTarget Target = ECustomizationParamTarget::BodyMorph;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Customization|Registry")
    FName EyeMaterialSlot;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Customization|Registry")
    FName MaterialScalar;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Customization|Registry")
    FName MaterialSlot;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Customization|Registry")
    FName MaterialVector;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Customization|Registry")
    FName MaterialSwitch;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Customization|Registry")
    float MaterialScalarScale = 1.0f;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Customization|Registry")
    FName MorphPositive;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Customization|Registry")
    FName MorphNegative;

    /** Optional coupled morphs driven on SKM_ParametricFace when a body parameter changes (e.g. weight -> face_weight_pos/neg). */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Customization|Registry")
    FName CoupledFaceMorphPositive;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Customization|Registry")
    FName CoupledFaceMorphNegative;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Customization|Registry")
    float CoupledFaceMorphScale = 1.0f;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Customization|Registry")
    float MinValue = -1.0f;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Customization|Registry")
    float MaxValue = 1.0f;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Customization|Registry")
    float DefaultValue = 0.0f;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Customization|Registry")
    float StepSize = 0.01f;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Customization|Registry")
    TArray<FName> Dependencies;
};

/** Selectable asset entry in a customization slot (skin, hair, beard, mustache, eyebrows, eyelashes, or face base). */
USTRUCT(BlueprintType)
struct MEDIEVALCHARACTERLAB_API FCharacterAssetOption
{
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Customization|Registry")
    FName Id;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Customization|Registry")
    FText DisplayName;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Customization|Registry")
    FText Description;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Customization|Registry")
    FName MorphName;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Customization|Registry")
    FString PrimaryAssetPath;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Customization|Registry")
    FString SecondaryAssetPath;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Customization|Registry")
    FString TertiaryAssetPath;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Customization|Registry")
    FName GenderHint;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Customization|Registry")
    TMap<FName, float> MaterialScalars;

    FString WeatheringFaceMaterialPath;
    FString WeatheringBodyMaterialPath;
};

/** Named full character preset defined in the registry. */
USTRUCT(BlueprintType)
struct MEDIEVALCHARACTERLAB_API FCharacterPresetDef
{
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Customization|Registry")
    FName Id;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Customization|Registry")
    FText DisplayName;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Customization|Registry")
    ECharacterGender Gender = ECharacterGender::Male;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Customization|Registry")
    TMap<FName, float> FaceBases;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Customization|Registry")
    TMap<FName, FName> Slots;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Customization|Registry")
    TMap<FName, float> Scalars;
};

/** Complete serializable runtime snapshot of a customized character. */
USTRUCT(BlueprintType)
struct MEDIEVALCHARACTERLAB_API FCharacterCustomizationState
{
    GENERATED_BODY()

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Customization|State")
    int32 SchemaVersion = 1;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Customization|State")
    ECharacterGender Gender = ECharacterGender::Male;

    /** Normalized weights over face bases (keys from registry face_bases, e.g. iron, lark, cedar). */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Customization|State")
    TMap<FName, float> FaceBaseWeights;

    /** Scalar controls for morphs, height, and appearance materials. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Customization|State")
    TMap<FName, float> Scalars;

    /** Selected option IDs per slot: skin, hair, beard, mustache, eyebrows, eyelashes. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Customization|State")
    TMap<FName, FName> Slots;

    /** Optional fine skin tint multiplier (defaults to neutral white 1,1,1). */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Customization|State")
    FLinearColor SkinTint = FLinearColor::White;

    /** Controls base-body underwear visibility (AutoBySex preserves default gender behavior). */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Customization|State")
    ECustomizationUnderwearMode UnderwearMode = ECustomizationUnderwearMode::AutoBySex;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Customization|State", meta = (Bitmask, BitmaskEnum = "/Script/MedievalCharacterLab.EBodyVisibilityZone"))
    int32 HiddenBodyZonesMask = 0;

    /** Uses the facial_hair_* scalars for beard and mustache when enabled. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Customization|State")
    bool bOverrideFacialHairColor = false;

    /** Uses the eyebrows_* scalars when enabled. Linked eyebrows have a 0.46 melanin floor. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Customization|State")
    bool bOverrideEyebrowColor = false;

    /** Uses eye_right_hue and eye_right_value for the right iris when enabled. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Customization|State")
    bool bOverrideRightEyeColor = false;

    UPROPERTY()
    FCharacterWeatheringState Weathering;
};

/** Versioned SaveGame wrapper storing portable JSON state for slot persistence. */
UCLASS(BlueprintType)
class UCharacterCustomizationSaveGame : public USaveGame
{
    GENERATED_BODY()

public:
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Customization|Save")
    int32 SchemaVersion = 1;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Customization|Save")
    FString StateJson;
};
