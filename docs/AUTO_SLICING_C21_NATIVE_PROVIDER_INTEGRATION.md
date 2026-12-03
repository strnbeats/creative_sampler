# C.21 — Native Candidate Provider и транзакция SliceEngine

## Итог

Нативная цепочка использует тот же immutable SampleStorage, из которого Analysis Engine получил исходные PCM и sample rate. Она строит обычный Transient, добавляет нативные spectral/energy события к native transient evidence, использует fusion, gate и selector C.20 и возвращает обычный Slice Plan. В обработчике Creative Sampler есть явный внутренний вызов `requestConditionalAutoSlice()`. Импорт и UI его не вызывают. Рабочая стратегия по умолчанию остаётся Transient.

## Паритет C.18 и C.20

В C++ перенесены четыре источника C.18. Используются поканальное среднее, Hann и центрированное окно 2048 кадров с нулевым заполнением у краёв, hop 10 ms с округлением ties-to-even и FFT двойной точности. Признаки включают Jensen–Shannon между соседними спектрами без DC, нормализованную текстуру восьми log-energy полос, абсолютную разность RMS в dBFS и proxy повторного входа после области низкой энергии. Сохранены правила median/MAD, peak suppression около 50 ms и точности округления выходных полей C.18. События хранят координату исходного PCM, тип источника, score, threshold и confidence. Для тишины и PCM без достаточного числа окон возвращается пустой набор. На коротком входе, где окно сглаживания было бы длиннее сигнала, re-entry не создаётся. На превышении бюджета 12 000 окон или 12 млн кадров используется Baseline. Beat Grid в экспериментальном профиле не используется.

| Источник | Python / C++ на 17 PCM preview | Python / C++ на 8 сохранённых C.18 |
|---|---:|---:|
| Spectral distribution | 418 / 418 | 273 / 273 |
| Band texture | 345 / 345 | 215 / 215 |
| Energy transition | 338 / 338 | 204 / 204 |
| Low-energy re-entry | 12 / 12 | 10 / 10 |
| **Всего** | **1113 / 1113** | **702 / 702** |

Для каждого из 1 113 кандидатов совпали тип, frame, score, threshold и confidence на точности, с которой C.18 сериализует результаты. При сравнении Python и C++ на каждом из 17 исходных WAV значения также совпали на этой точности. Это не сравнение полных неокруглённых FFT кривых. PCM оригинала и повторно кодированного preview отличаются в 16/17 случаев максимум на один шаг 24-bit PCM. Отдельно проверены три перехода: только замена поставщика признаков на C++, переход с preview на исходный PCM и замена сохранённых transient чисел актуальными float значениями Analyzer. Ни один переход не изменил итоговые cuts. Для 679 transient событий совпали кадры, максимальное абсолютное отличие score составило около 6,5 × 10⁻¹³ из-за точности сохранённого лога.

| Проверка | Совпадение точных PCM-границ с C.20 |
|---|---:|
| A · Native Transient | 17/17 |
| B · Native Conservative | 17/17 |
| C · Conditional Conservative | 17/17 |
| Fusion representative frames и disposition | 17/17 |

При переходе с preview PCM на исходный PCM максимальные изменения feature score, threshold и confidence составили соответственно 1,668 × 10⁻⁵, 2,59 × 10⁻⁶ и 3 × 10⁻⁶. Кадры и типы совпали. Максимальное отличие fused support относительно C.20 составило около 2 × 10⁻⁶. Совпадение границ проверялось без допуска по PCM frames.

Семь переключений совпали с C.20. На `mel-06` и `voc-13` остались прежние предпочтённые C.19 планы. Все пять принятых Drum, включая `dru-04` и `dru-05`, сохранили исходные границы. Якоря `mel-15` и `voc-10` и проблемный `mel-12` сохранили Baseline. Технический паритет не меняет трактовку прежних оценок.

### Очередь музыкальной проверки

В локальном `pending-musical-review.json` сохранены A и C с точными границами и статусом `unreviewed`. Очередь содержит `mel-01` (1 → 12), `mel-03` (1 → 7), `mel-04` (1 → 13), `voc-01` (1 → 9) и `voc-05` (1 → 3). Новые прослушивания не выполнялись.

## Транзакция и защита редактирования

Processor берёт готовый AnalysisResult с текущим generation. На одну инстанцию допускаются один активный worker и один ожидающий запрос. Новый запрос отменяет активный и заменяет ожидающий. Worker получает immutable handle, идентификаторы и копию анализа. Он не обращается к модели или UI. Таймер на message thread получает завершённый результат без ожидания.

`AutoSliceSession` сверяет request ID, sample ID, source revision, analysis generation, PCM geometry, status анализа на стороне Processor и исходную revision SliceEngine. Валидатор проверяет границы и ограничения плана. `replaceAll()` готовит весь новый набор и меняет модель одной ревизией. На участках с точным совпадением сохраняются ID, параметры и MIDI note. Новые участки используют действующие правила присвоения ID и MIDI. Перед commit создаётся snapshot от подготовленной модели. При отказе snapshot или публикации рабочая модель сохраняется. После успешной публикации move подготовленного состояния не бросает исключений. Message thread видит только результат операции целиком, audio thread видит только старый или новый immutable snapshot.

Ручные create, split, move, delete и reset через waveform редактор и bridge используют тот же SliceEngine. Правки параметров и MIDI также увеличивают revision. Результат с прежней revision отклоняется. Смена источника отменяет ожидающий запрос и меняет identity, а поздняя попытка применения отклоняется независимо от момента отмены. Отдельной модели Basic или Advanced не появилось.

`processBlock()` и рендерер SlicePlaybackEngine остались на прежнем пути. Pending snapshot публикуется через существующий атомарный обмен. Старые active snapshots удерживаются до выхода голосов и передаются в SPSC retirement; message thread забирает их через `reclaimRetired()`. Интеграционный тест проверяет рендер с опубликованным снапшотом, смену sample, retirement и ноль вызовов обычного C++ `new/new[]` в проверенных блоках. Отсутствие новых блокировок подтверждено просмотром путей вызова. Полный системный перехват malloc/locks, TSAN и хостовая DAW сессия не выполнялись.

## Проверки и дальнейшая интеграция

```sh
cmake -S . -B build
cmake --build build --config Release --target NativeConservativeIntegrationTests AutoSlicingValidationRunner CreativeSampler_Standalone CreativeSampler_VST3 CreativeSamplerTests ConservativePrototypeReplay -j 7
ctest --test-dir build -C Release --output-on-failure
PYTHONDONTWRITEBYTECODE=1 python3 -m unittest discover -s tools/auto_slicing_validation -p 'test_*.py' -v
git diff --check
```

```sh
python3 -B tools/auto_slicing_validation/c21_compare.py \
  --runner build/AutoSlicingValidationRunner_artefacts/Release/AutoSlicingValidationRunner \
  --prototype build/ConservativePrototypeReplay \
  --output tests/fixtures/auto_slicing/results/corpus-curation/c21-native-final
```

Для нового прогона нужен новый каталог. Offline Runner запускает нативный PCM путь. Python используется в проверке эталона и формировании отчёта. В приложении рабочий путь использует только C++. C++ тест покрывает полный путь от native features до SliceEngine и MIDI рендера, проверяет невалидный план, отказ публикации, изменение поколения и source revision, несколько запросов и защиту ручной работы при позднем завершении.

Release Standalone и VST3 собраны, CTest прошёл 7/7, Python suite прошёл 92/92, `git diff --check` прошёл. Два запуска сравнения дали побайтно одинаковые `comparison.json` и `pending-musical-review.json`. SHA-256 исходных оценок C.15/C.17/C.19, слепого ключа и reference ranges совпали с контрольными значениями C.19.1.

Перед включением по умолчанию нужны музыкальная оценка пяти планов, проверка gate на независимых loops и one-shots, хостовая проверка ручных конфликтов и нагрузочный прогон на более длинном материале. Изменения C.21 зависят от незакоммиченных C.18–C.20, включая ConservativePrototype, изменения общих типов Planner, Offline Runner и конфигурацию сборки. Изолированный коммит C.21 поверх текущего HEAD не содержит этих зависимостей.
