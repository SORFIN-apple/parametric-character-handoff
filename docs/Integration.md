# Подключение модели и API

## Тело, лицо и анимации

Основные ассеты находятся под `/Game/CharacterLab/MetaHuman`. Тело использует `metahuman_base_skel`. Используйте 13 последовательностей действий `Animations/A_*` и два Blend Space. `BS_MH_SandboxMovement` ссылается на три штатных клипа Epic в `/MetaHumanCharacter/Optional/Animation/UEFNAnimPreset/Locomotion`. Бег и спринт используют один клип с разной скоростью. `RetargetSource` содержит исходные клипы HM08 и их скелет для `RTG_HM08_To_MetaHuman`. Для движения в игре назначьте свой Animation Blueprint, совместимый со скелетом. На теле сохраните назначенный Post Process Animation Blueprint.

Для использования API из C++ добавьте `MedievalCharacterLab` в список зависимостей модуля игры и подключите `CharacterCustomizationComponent.h`. В классе персонажа храните компонент как `UPROPERTY()` с типом `TObjectPtr<UCharacterCustomizationComponent>`.

```cpp
// Конструктор ACharacter.
Customization = CreateDefaultSubobject<UCharacterCustomizationComponent>(TEXT("Customization"));

// BeginPlay после Super::BeginPlay, если мешу нужен поворот из +Y в +X.
GetMesh()->SetRelativeRotation(FRotator(0.f, -90.f, 0.f));
if (Customization->InitializeOnMesh(GetMesh(), true))
{
    Customization->ApplyPreset(TEXT("tor"));
}
```

`InitializeOnMesh` создаёт лицо с `UMetaHumanFaceFollowAnimInstance`, связывает порядок тиков тела и лица и создаёт пять `UGroomComponent`. Для своих компонентов используйте `BindComponents`. На лице сохраняйте **Copy Pose From Mesh** с тела и порядок тиков. Для одежды используйте **Leader Pose**. `bApplyHeightToActorScale` управляет масштабом актёра и капсулы. Если игра управляет масштабом сама, установите флаг в `false` и считывайте `GetHeightScaleMultiplier()`. Изменение скорости прыжка по росту включается отдельно через `bScaleCharacterJumpVelocity`.

## Внешность, пресеты и свой интерфейс

| Действие | C++ / Blueprint API |
| --- | --- |
| Построить ползунки | `GetParameterCategories`, `GetParametersByCategory`, `GetAllParameters`. Диапазон и шаг приходят из `FCharacterParameterDef`. |
| Изменить внешность | `SetScalarParameter`, `SetGender`, `SetFaceBaseBlend`, `SetFaceBaseWeights`. Для обновления интерфейса подпишитесь на `OnAppearanceChanged`. |
| Показать варианты | `GetFaceBases`, `GetAssetOptions`, `GetPresets`. ID слотов — `skin`, `hair`, `beard`, `mustache`, `eyebrows`, `eyelashes`. |
| Применить вариант | `SetAssetSlot(SlotId, AssetId)`, `ApplyPreset(PresetId)`, `RandomizeAppearance`, `ResetToDefaults`. |
| Сохранить результат | `ExportStateToJson` / `ImportStateFromJson`, `ExportSectionToJson` / `ImportSectionFromJson`, `SaveStateToSlot` / `LoadStateFromSlot`. |
| Подключить экипировку | `AttachOutfitSlot` / `DetachOutfitSlot`, `SetMorphFollowerMeshes`, `SetHiddenBodyZonesMask`. |
| Проверить подключение | `ValidateRegistryAndBindings` возвращает результат и отчёт. |

Полные сигнатуры находятся в [публичном заголовке](../Plugins/MedievalCharacterLab/Source/MedievalCharacterLab/Public/CharacterCustomizationComponent.h). ID, значения по умолчанию и пресеты заданы в [реестре](../Content/CharacterLab/MetaHuman/CustomizationRegistry.json). При добавлении ассетов за пределами `/Game/CharacterLab` обеспечьте их включение в cook через жёсткие ссылки, Primary Asset Label или настройки упаковки.

## Одежда

В `MetaHuman/Outfits` есть шесть Skeletal Mesh и два Chaos Cloth-ассета для туники и робы. Для экипировки с живыми морфами используйте `AttachOutfitSlot`. Он создаёт ведомый Skeletal Mesh Component и синхронизирует морфы с телом. Используйте полный меш тела с маской видимости или вручную назначьте `SKM_ParametricBody_Clothed` для покрывающего комплекта.

Чтобы включить физику туники или робы, добавьте **Chaos Cloth Component**, назначьте `CA_MH_Linen_Tunic` или `CA_MH_Travel_Robe`, задайте телу роль Leader Pose и скройте соответствующий морфовый меш одежды. При существенном изменении пропорций можно переключиться обратно на морфовый меш. Переключение между режимами относится к логике экипировки вашей игры.

## Проверка

Пример для Linux из корня клона. `UE_ROOT` указывает на папку установки UE 5.8.4, содержащую `Engine`.

```bash
git lfs fsck
"$UE_ROOT/Engine/Build/BatchFiles/Linux/Build.sh" MedievalCharacterLabEditor Linux Development -Project="$PWD/MedievalCharacterLab.uproject"
editor="$UE_ROOT/Engine/Binaries/Linux/UnrealEditor-Cmd"
"$editor" "$PWD/MedievalCharacterLab.uproject" -run=pythonscript -script="$PWD/Scripts/audit_model_dependencies.py" -unattended -nop4 -NullRHI -NoSound -stdout
"$editor" "$PWD/MedievalCharacterLab.uproject" -run=pythonscript -script="$PWD/Scripts/verify_customization_api.py" -unattended -nop4 -NullRHI -NoSound -stdout
```

Встроенная проверка API создаёт обычный `ACharacter`, применяет модель, морфы, материалы, Groom и пресеты, проверяет сохранение и экипировку. На Windows соберите Editor Target через Unreal Build Tool / Visual Studio и запустите `Engine/Binaries/Win64/UnrealEditor-Cmd.exe` с теми же аргументами. Для проверки в своей игре используйте пустой уровень и включите **Python Editor Script Plugin** и **Editor Scripting Utilities** в Editor.
