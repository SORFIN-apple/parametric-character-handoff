# Параметрический персонаж · Unreal Engine 5.8.4

Комплект для интеграции модели в другую игру. Включает меши тела и головы, морфы, материалы, Groom и биндинги, одежду с Chaos Cloth, риг, анимации и компонент кастомизации для C++ и Blueprint. Корневой `MedievalCharacterLab.uproject` служит пустым проектом проверки.

## Подключение к игре

1. Клонируйте приватный репозиторий обычным Git с установленным Git LFS и выполните `git lfs pull` из корня клона.
2. Закройте Unreal Editor. Скопируйте `Plugins/MedievalCharacterLab` в `Plugins/` проекта игры, а `Content/CharacterLab` в его `Content/`. При конфликте путей сначала сравните содержимое. Сохраните пути `/Game/CharacterLab` и имя модуля `MedievalCharacterLab`.
3. Включите **Medieval Character Lab** через Plugins или добавьте `{"Name":"MedievalCharacterLab","Enabled":true}` в массив `Plugins` файла `.uproject`. Плагин подключает MetaHuman Character, Rig Logic, Hair Strands и Chaos Cloth Asset из UE 5.8.4. Установите UE 5.8.4 с этими плагинами и компилятор для платформы игры.
4. Добавьте строки из `Config/DefaultEngine.ini` и `Config/DefaultGame.ini` в одноимённые секции конфигурации своей игры. Они включают GPU Skin Cache и сохраняют JSON, карту скрытия тела и ассеты при упаковке. Соберите Editor-таргет и перезапустите Unreal Editor.
5. Добавьте **Character Customization** в Blueprint персонажа. В `BeginPlay` вызовите **Initialize On Mesh** с его `Mesh` и включённым **Apply Default Appearance**. Оставьте поле Skeletal Mesh пустым для автоматической установки тела или назначьте совместимый меш тела из комплекта. Проверьте результат вызова, затем примените пресет **tor**.

Для отдельной проверки откройте `MedievalCharacterLab.uproject`. В его Content Browser найдите `CharacterLab/MetaHuman`. Для просмотра собранного персонажа создайте обычный Character Blueprint по шагу 5 и поместите его на уровень.

[API, одежда, анимации и команды проверки](docs/Integration.md) · [Аудит переноса](docs/Audit.md) · [Происхождение и лицензии](docs/Asset-Licenses.md)
