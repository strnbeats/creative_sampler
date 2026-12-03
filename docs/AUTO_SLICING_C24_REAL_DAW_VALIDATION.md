# C.24 — Real DAW Integration Validation

**Статус C.24.1 (2026-12-03).** В доступном окружении настоящая DAW с поддержкой VST3 не найдена. FL Studio/Windows недоступны. На Mac обнаружен GarageBand, но проект собирает только VST3 и Standalone (без AU), поэтому GarageBand не может загрузить этот bundle. Повторно проверен актуальный macOS Release VST3; редактор открылся в JUCE AudioPluginHost, однако его пустой граф и открытие редактора не считаются DAW-интеграционным прогоном. Основные сценарии импорта, переключения плана, MIDI и защиты ручных изменений остаются `NOT TESTED`. Решение B сохраняется: Transient Baseline по умолчанию, Conditional Conservative — экспериментальная альтернатива.

## C.24.1 — доступность среды и повторная проверка

Среда: macOS 26.6.2, arm64. В перечне установленных приложений обнаружены GarageBand и JUCE AudioPluginHost; FL Studio, Logic Pro, Ableton Live и REAPER не обнаружены. Форматы проекта в текущем CMake — `VST3 Standalone`, AU не собирается. Поэтому подходящего настоящего VST3 DAW-хоста на этой машине нет. Windows x64 и FL Studio недоступны; запуск Windows-сборки или имитация DAW-прогона не выполнялись.

Открытый экземпляр JUCE AudioPluginHost показал граф `MIDI Input → Creative Sampler → Audio Output`. По двойному щелчку открылось окно `Creative Sampler (VST3)` с сообщением `No sample loaded`. Это подтверждает создание VST3-редактора и только его визуальное открытие в JUCE host. В рамках текущей проверки WAV не импортировался; анализа, переключения стратегий, MIDI-клипа, ручного редактирования и сохранения проекта в хосте не выполняли.

Архив C24-DAW-kit проверен командой `unzip -t`: повреждений нет. Внутри присутствуют инструкция, чек-лист, `case-manifest.json`, четыре WAV (`dru-04`, `mel-03`, `voc-01`, `water-bowl-12b`) и `windows-source.zip`. Тестовые WAV и их границы не менялись.

## Фактические результаты

| Проверка | Статус | Наблюдение |
|---|---|---|
| Release Standalone и VST3 | Pass | Повторные `cmake --build` для обеих целей завершились с exit code 0 на текущем build tree; свежих пересборок исходников не потребовалось. Артефакты macOS arm64, VST3 0.1.0. Объекты `PluginProcessor.cpp.o` и `NativeConservative.cpp.o` новее соответствующих исходников. |
| Загрузка и обработка VST3 через SDK | Pass | Бинарник загрузился, фабрика, component и controller создались. Stereo process одного тихого блока на 44 100 Гц и 128 frames завершился, вызовы остановки и выгрузки прошли. |
| Открытие редактора в JUCE AudioPluginHost (не DAW) | Pass, только редактор | В графе есть MIDI Input → Creative Sampler → Audio Output; окно плагина открылось. Оно показывает `No sample loaded`. |
| Импорт WAV, анализ и воспроизведение через GUI | Not tested | Sample не загружался; пользовательский путь импорта и фактический звук не подтверждены. |
| Conditional переключение, атомарное применение и визуальная модель | Not tested | Только прямой smoke probe и автоматические тесты; через интерфейс хоста не проверено. |
| MIDI-клип и назначение нот | Not tested | Реального DAW/MIDI-клипа не было. |
| Защита ручной правки, смена sample, сохранение/повторная загрузка проекта | Not tested | Доступны только автоматические тесты вне DAW. |
| FL Studio на Windows | Not tested — среда недоступна | Windows-хост отсутствует; macOS bundle не подходит для Windows. |

VST3 расположен в `build/CreativeSampler_artefacts/Release/VST3/Creative Sampler.vst3`. Проверка подписи через `codesign --verify --strict` прошла. SHA-256 arm64-бинарника — `94ba794b23f06063c61b1b395c3b57b5b1b977e712d77f8d09903e82fcfd5380`. Использован JUCE `d60b7a78030661574a615b586d9325ba7a7dd`. Для этого результата Windows VST3 и PDB нужно собрать из того же снимка исходников.

## Материалы прогона

Локальный комплект находится в ignored-папке `tests/fixtures/auto_slicing/results/corpus-curation/c24-daw-kit/`. В `C24-DAW-kit.zip` лежат WAV, `case-manifest.json` с SHA-256 и полными PCM-границами, инструкция, чек-лист и Windows-снимок исходников. WAV скопированы побайтно из сохранённых данных C.21/C.23. Для переноса достаточно распаковать архив с сохранением структуры каталогов.

| WAV в комплекте | Baseline → Conditional | Задача |
|---|---:|---|
| `wav/dru-04.wav` | 15 → 15 | Контроль знакомого Drum-плана. Внутренний запрос сохраняет Baseline. |
| `wav/mel-03.wav` | 1 → 7 | Атомарное применение, идентичность модели и waveform, MIDI, защита ручной правки. |
| `wav/voc-01.wav` | 1 → 9 | Проверка стабильности. Первые два интервала по 250 мс уже известны как почти тихие. Ожидаемые тихие слайсы стоит отличать от внезапного обрыва другого слайса. |
| `wav/water-bowl-12b.wav` | 1 → 1 | Короткий one-shot и корректное воспроизведение. |

Например, у `mel-03` весь PCM покрыт диапазоном `[0, 151199]` при 44 100 Гц. Ожидаемый Conditional — `[0, 38320, 46680, 60858, 74970, 85113, 99666, 151199]`. Остальные точные массивы находятся в манифесте. Оценки C.22/C.23 повторять не требуется.

## Подготовка Windows x64 и FL Studio

1. Распакуйте `windows-source.zip` в отдельную папку, например `C:\Dev\CreativeSampler-C24`. В ней должны быть `CMakeLists.txt`, `web-ui` и `JUCE`. Используйте Visual Studio 2022 с Desktop development with C++, CMake, Node.js 22.13+ из ветки 22.x или Node.js 24 LTS и Microsoft Edge WebView2 Runtime. Если CMake не находит WebView2 SDK, в Windows PowerShell установите пакет через `Register-PackageSource -ProviderName NuGet -Name nugetRepository -Location https://www.nuget.org/api/v2` и `Install-Package Microsoft.Web.WebView2 -Scope CurrentUser -RequiredVersion 1.0.3485.44 -Source nugetRepository`.
2. Выполните в PowerShell из папки с `CMakeLists.txt`:

   ```powershell
   npm.cmd ci --prefix web-ui
   cmake -S . -B build-c24 -G "Visual Studio 17 2022" -A x64 "-DJUCE_SOURCE_DIR=$PWD/JUCE" -DBUILD_TESTING=OFF
   cmake --build build-c24 --config Release --target CreativeSampler_VST3 --parallel 4
   cmake --build build-c24 --config Debug --target CreativeSampler_VST3 --parallel 4
   ```

3. Закройте FL Studio. Скопируйте папку `build-c24\CreativeSampler_artefacts\Release\VST3\Creative Sampler.vst3` целиком в `C:\Program Files\Common Files\VST3`. Используйте только одну сборку с этим ID одновременно. Если там уже установлена другая сборка, сохраните её отдельно до замены. В FL Studio откройте **Options → Manage plugins → Find installed plugins**, затем добавьте **Creative Sampler** как инструмент в Channel Rack. Для сессии с отладчиком закройте FL Studio, замените Release на bundle из каталога `Debug`, затем запустите хост заново. Исходный Debug build и PDB оставьте на месте для загрузки символов.
4. Создайте пустой проект и копию [чек-листа](AUTO_SLICING_C24_DAW_CHECKLIST.md). Запишите версию хоста, Windows, драйвер, частоту и буфер. Для первого прогона используйте 44 100 Гц и 256 или 512 samples. Проверьте соответствие WAV манифесту через `Get-FileHash <путь-к-WAV> -Algorithm SHA256`.

Сборка и команды для Windows подготовлены по конфигурации проекта. Исполнение Windows-команд, скан и отладка в FL Studio ещё не проверены.

## Сценарий в хосте

### A. Импорт и Baseline

В Release проверьте скан и редактор. Через **Import** загрузите `dru-04.wav`, дождитесь анализа, нажмите **Play**, затем **Stop**. В Debug с символами подключите Visual Studio Native debugger к процессу, который загрузил VST3. На message thread в `CreativeSamplerAudioProcessor::timerCallback` однократно вычислите `this->requestConditionalAutoSlice(),ac` через Immediate Window. Запрос должен вернуть `true`. Если вернулся `false`, продолжите до готовности анализа и повторите. Отключите breakpoint и продолжите. Импорт сам создаёт один полный фрагмент, а запрос после анализа применяет 15 частей Baseline для этого файла. Провал — невозможность открыть редактор, неверное число частей или неверное воспроизведение. Сохраните экран редактора, список границ и запись Play/Stop.

### B. Conditional, границы и возврат

Импортируйте `mel-03.wav`. Для диагностического A/B поставьте одноразовый breakpoint после `makeNativePlan` в worker lambda `pollAutoSlice`. Убедитесь, что `result.baseline.plan.has_value()`, и измените только это завершение выражением `result.selection.chosen = result.baseline.plan`. Продолжите и сохраните Baseline с одной частью. Сделайте следующий запрос без подмены. Сохраните семь частей и сверку фактических границ `sliceEngine.slices()` с манифестом. Повторите A и B. Зафиксируйте состояние до и после в screen recording и revision модели. Одна принятая транзакция должна менять ревизию на единицу и публиковать новый целый snapshot. Провал — частично обновлённый набор, расхождение списка и waveform с моделью или неверная итоговая ревизия. Если отладчик не умеет присваивать `std::optional` в этом месте, пометьте диагностический возврат A как Not tested и отдельно выполните штатный Conditional. Во время обычного аудиопрогона breakpoint должен быть выключен.

### C. MIDI в проекте

Запишите пары MIDI note number → диапазон по текущему waveform/списку и данным `sliceEngine.slices()`. В Piano roll сделайте разнесённые во времени ноты для первой, средней и последней частей, затем проиграйте последовательно все назначенные ноты. Добавьте одну неназначенную ноту. Если используете FL Studio с другой нумерацией октав, сверьтесь с MIDI-номером, а не только с подписью ноты. Повторите после возврата A → B, сверив актуальное назначение. SliceEngine сохраняет ID и параметры для совпавших интервалов, а новые интервалы получают новые ID и назначение по ID. Изменение назначения между планами допустимо при согласованности отображения и воспроизведения. Провал — назначенная нота запускает другую часть, один note-on запускает несколько частей неожиданно, неназначенная нота звучит или остаются застрявшие голоса. Сохраните mapping, pattern и короткий bounce.

### D. Ручная правка, смена sample и запросы

1. Оставьте `mel-03` на семи частях. Поставьте breakpoint worker сразу после `makeNativePlan`, перед созданием `AutoSliceCompletion`. Отправьте очередной запрос и запишите `work.ticket` (request ID, source и revision).
2. В окне **Debug → Windows → Threads** выберите поток, остановившийся в этой lambda, и примените **Freeze** только к этому потоку. Отключите одноразовый breakpoint, продолжите остальные потоки. Эта точка держит вычисленный результат до доставки, а message thread доступен для редактирования.
3. Текущий UI-v2 отображает границы, но его bridge не передаёт перемещение границы. Для проверки реального пути Advanced временно откройте нативный редактор под WebView. На message thread в `CreativeSamplerAudioProcessorEditor::timerCallback` выполните `this->webView->setVisible(false),ac`, отключите breakpoint и продолжите. Перетащите одну внутреннюю границу, проверьте новый frame и ревизию. Верните WebView аналогичным вызовом `setVisible(true)`. Этот диагностический шаг проверяет тот же SliceEngine через нативную мышиную правку и не проверяет жест в UI-v2.
4. Поставьте breakpoint на `AutoSliceSession::apply`, снимите Freeze с worker и продолжите. Проследите возврат `false` или более раннее отклонение. Сравните ревизию и границу после завершения. Сценарий провален, если поздняя транзакция уничтожила правку. Сохраните ручную границу до и после, значения ticket и текущей ревизии. Если заморозить только worker или выполнить правку не удалось, отметьте D1 как Not tested.
5. Для D2 повторите удержание первого worker, затем импортируйте `dru-04.wav` и дождитесь появления нового source identity. Разморозьте первый worker. Старый план не должен появиться на новом WAV. Для D3 на готовом sample выдайте второй запрос до разморозки первого. Сверьте request IDs и проверьте, что при наличии валидного последнего результата применяется только он. Сохраните оба ticket, source и ревизии. Ошибка — чужой план на новом WAV или применение устаревшего request.

### E. Стабильность

Снимите breakpoints и остановки потоков. Проверьте Play/Stop и MIDI в нескольких непрерывных циклах с `voc-01` и one-shot. Зафиксируйте переходы с штатным внутренним запросом отдельно от искусственных пауз отладчика. One-shot должен остаться одной частью `[0, 32734]`. Снимите экран, короткую запись и журнал хоста. Зависание, необъяснимый щелчок или обрыв, неправильная реакция Play/Stop и ошибки хоста считаются провалом. Замечания о почти тихих частях `voc-01` сохраните отдельно от ошибок хоста.

## Автоматические проверки

- `cmake --build build --config Release --target CreativeSampler_VST3 -j 6` — exit 0.
- `cmake --build build --config Release --target CreativeSampler_Standalone -j 6` — exit 0.
- `ctest --test-dir build -C Release --output-on-failure` — exit 0, 8/8. Включает `CreativeSamplerTests`, `SliceQualityDiagnosticsTests` и `NativeConservativeIntegrationTests`; это автоматические проверки вне DAW.
- `/bin/zsh -lc "PYTHONDONTWRITEBYTECODE=1 python3 -m unittest discover -s tools/auto_slicing_validation -p 'test_*.py' -v"` — exit 0, 97 tests.
- Проверка подписи `codesign --verify --strict --verbose=2 ...vst3` — exit 0.
- Повторно собран и исполнен `c24_vst3_bundle_probe` — exit 0: загрузка bundle, factory, component/controller, тихая обработка и shutdown. Это SDK smoke test, не DAW-прогон.
- `unzip -t .../C24-DAW-kit.zip` — exit 0, все entries OK.
- GUI-проверка через JUCE AudioPluginHost подтверждает только открытие редактора; импорт sample не выполнялся. Доступная GarageBand не поддерживает имеющийся формат VST3, а AU-цель отсутствует.
- `git diff --check` — exit 0; дополнительно проверены новые C.24 Markdown на trailing whitespace (совпадений нет).

Отдельный smoke probe использует интерфейсы VST3 SDK из JUCE. Его можно повторить на macOS из корня проекта:

```sh
juce_path=$(sed -n 's/^JUCE_SOURCE_DIR:[^=]*=//p' build/CMakeCache.txt)
sdk="$juce_path/modules/juce_audio_processors_headless/format_types/VST3_SDK"
clang++ -std=c++20 -Wall -Wextra -I "$sdk" tools/auto_slicing_validation/c24_vst3_bundle_probe.cpp -framework CoreFoundation -o /tmp/creative-c24-vst3-probe
/tmp/creative-c24-vst3-probe "$PWD/build/CreativeSampler_artefacts/Release/VST3/Creative Sampler.vst3"
```

JUCE AudioPluginHost собран из той же ревизии JUCE с `JUCE_BUILD_EXTRAS=ON` и `JUCE_BUILD_EXAMPLES=OFF`. Локальный `c24-mac-smoke.filtergraph` ожидает bundle по абсолютному пути текущего дерева. Его удобно открыть повторно в AudioPluginHost на этом Mac.

## Решение

DAW gate остаётся открытым до подтверждения импорта, переключения, MIDI и конфликтов ручного редактирования в настоящем VST3 DAW. В этой среде эти сценарии объективно недоступны: нет Windows/FL Studio и нет установленного Mac DAW, поддерживающего текущий формат. Для закрытия потребуется выполнить комплект C24 на Windows в FL Studio либо в другом совместимом VST3 DAW и заполнить [чек-лист](AUTO_SLICING_C24_DAW_CHECKLIST.md); до этого DAW-интеграция не пройдена. Слепые сравнения C.22+C.23 сохраняют 8/8 предпочтений Conditional на специально отобранных слабых Baseline, но не закрывают технический DAW gate. Рабочая копия содержит незакоммиченные зависимости C.20–C.26; commit/push не выполнялись.
