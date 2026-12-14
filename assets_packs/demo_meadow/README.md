# Летняя поляна

Desktop-сцена открывается в редакторе через **Menu → Scenes → Summer Meadow**. Из корня проекта её можно запустить напрямую.

```powershell
.\out\windows\Debug\IkigaiEngine.exe --assets=assets --scene=/scenes/summer-meadow.json --render-backend=opengl --windowed
```

## Ассеты

Подготовленные модели и текстуры находятся в папках `models/` и `textures/` этого пака. У каждого импостера дерева 12 запечённых ракурсов. Вблизи камеры трава использует объёмные пучки, а на следующем LOD — текстуры, запечённые из тех же пучков. Цветы используют пересекающиеся плоскости с вырезом по альфе. Плотность, масштаб и дистанции переключения задаёт `scenes/summer-meadow.json`.

У деревьев включены отбрасываемые тени. У травы и цветов в описании вида задано `CastShadows: false`, чтобы тысячи пучков пропускали проход карты теней. В основном кадре на них по-прежнему видны тени от рощи.

## Источники

- Бук, берёза и разнотравье — tevy. [European Beech](https://tevy.dev/models/european-beech) · [Silver Birch](https://tevy.dev/models/silver-birch) · [Wildflower Patch](https://tevy.dev/models/wildflower-patch)
- Зелёный и подсохший пучки получены из двух форм одного набора травы. Почва использует отдельную бесшовную текстуру. [Grass Medium 01](https://polyhaven.com/a/grass_medium_01) · [Forrest Ground 01](https://polyhaven.com/a/forrest_ground_01)
- Фиолетовые соцветия — Mint. [Purple Lupine Flowers](https://mint.gg/free-3d-models/purple-lupine-flowers)

Авторы распространяют перечисленные исходники по [CC0 1.0](https://creativecommons.org/publicdomain/zero/1.0/).
