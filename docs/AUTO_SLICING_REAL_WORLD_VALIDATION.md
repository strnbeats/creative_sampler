# Auto Slicing — Real-World Validation Status

Дата обновления: 29 ноября 2026 г.
Это отчёт по инфраструктуре и ограниченному пользовательскому pilot. Все 15 primary algorithmic results теперь получили ручные оценки по обеим стратегиям. Это подтверждает мнения пользователя по данной выборке, но не является доказательством качества для других материалов или основанием считать Auto Slicing готовым к Basic Mode.

## Обновление корпуса после curation

Из сохранённого inventory сформирована локальная очередь: 15 Apple Loop drum-кандидатов, 15 melodic-кандидатов и 14 voice/vocal-кандидатов (15 primary и 29 reserve). Пользователь подтвердил пригодность всех primary. 15 primary декодированы FFmpeg 9.1 в WAV PCM 24-bit, 44,1 kHz stereo, и все обработаны существующим Offline Runner. Reserve остаются недекодированными. Это локальная validation-конвертация, не добавление AAC-поддержки в production `AudioImporter`; предыдущий production-importer пилот на репрезентативных AAC CAF завершился 0/15. У primary нет независимой подробной разметки `is_music_loop`/`is_real_vocal`; подтверждение пригодности кандидатов не трактуется как подтверждение этих полей. 15 старых WAV resources остаются отдельной группой sample assets, а не loop-корпусом. Подробности: [AUTO_SLICING_CORPUS_CURATION.md](AUTO_SLICING_CORPUS_CURATION.md). Пользователь прослушал исходные файлы; algorithmic exports ещё не прослушивались, поэтому качество нарезки не валидировано.

## 1. Краткий статус

Создан независимый C++ Offline Validation Runner, который использует production `AudioImporter`, `BPMAnalyzer`, `TransientAnalyzer`, `BeatGridEstimator`, Transient Planner, Hybrid Planner и общий Slice Plan Validator. Оба планировщика получают один и тот же импортированный PCM и один результат анализа.

Технический smoke run на 15 локальных WAV-ассетах завершился успешно: импорт и анализ выполнены для всех файлов, обе стратегии вернули валидные планы с полным покрытием источника. Это **изолированные drum, melodic и vocal sample assets из Logic Alchemy Samples, а не музыкальные loops**. В этих материалах Beat Grid не дала надёжной сетки: Hybrid во всех случаях корректно перешёл на Transient и создал те же границы.

Проверка Apple Loops обнаружила блокер для текущего importer: все 15 выбранных loop-кандидатов имеют CAF-контейнер с AAC audio data, и все 15 получили отказ декодирования. Системная команда `afconvert` также не смогла преобразовать проверенный AAC CAF (`ExtAudioFileSetProperty ('cfmt') failed ('fmt?')`). Оригиналы не менялись.

**Этап остаётся незавершённым как музыкальная валидация.** AAC CAF препятствует прямому импорту в production AudioImporter, но принятые primary теперь декодируются отдельным воспроизводимым локальным FFmpeg шагом и проходят Offline Runner. Нужно прослушать исходники и результаты Transient/Hybrid, заполнить ручные оценки и затем расширить корпус, используя reserve при необходимости.

## 2. Validation corpus и статусы просмотра

Полный локальный inventory содержит 3 578 записей, как описано в [AUTO_SLICING_REAL_AUDIO_INVENTORY.md](AUTO_SLICING_REAL_AUDIO_INVENTORY.md). Сами файлы остались в системных библиотеках. Ни один аудиофайл или результат не добавлялся в Git.

Подготовлены локальные, игнорируемые manifest-файлы:

- `tests/fixtures/auto_slicing/results/manifest.local.csv` — исторический 15-файловый AAC CAF pilot, помеченный `unreviewed`; он отражает предыдущие неудачные попытки импорта.
- `tests/fixtures/auto_slicing/results/corpus-curation/pcm-primary/manifest.pcm.local.csv` — текущие 15 accepted primary после локального PCM decode, готовые к Runner.
- `tests/fixtures/auto_slicing/results/manifest.native-pcm-smoke.csv` — 15 доступных PCM WAV ресурсов Logic, по пять folder/name кандидатов в категориях drums, melodic и vocals. Они подходят для технического smoke test, но не образуют loop corpus.
- `tests/fixtures/auto_slicing/results/manifest.formats.csv` — реальный AIF и реальный LPCM CAF для format smoke test.

В `corpus-curation/human_review.csv` 15 primary имеют статус `accepted` по подтверждению пользователя; точные подкатегории и свойства loop/реального вокала остаются неразмеченными. Ratings и comments о результатах стратегий остаются пустыми. Название папки или файла не считается доказательством слышимого содержимого. В частности, `Choir`/`Vox` candidates нельзя автоматически считать разборчивыми вокальными фразами.

## 3. Импорт и codec verification

| Проверка | Образец | Результат production importer | PCM / декодер |
|---|---|---|---|
| WAV LPCM | 15 ресурсов Logic Alchemy | 15/15 успешно; полные PCM-данные прошли finite-sample проверку | `WAV file`, исходная глубина по reader, внутренний буфер float32 |
| AIF LPCM | `IBFILA1A1X03.aif` | успешно; 311 454 frames | `AIFF file`, 16-bit source, mono 44,1 kHz; внутренний буфер float32 |
| CAF LPCM | `AP v1 Sticks_consolidated.caf` | успешно; 267 264 frames | `CoreAudio supported file`, 32-bit source, stereo 44,1 kHz; внутренний буфер float32 |
| CAF AAC, previous importer pilot | 15 representative Apple Loop candidates | 0/15; импортёр сообщает, что CAF damaged или codec нельзя декодировать | `AudioFormatManager` не создал reader; `afconvert` вернул `cfmt`/`fmt?` |
| CAF AAC-LC, accepted primary | 15 кандидатов из текущего corpus | 15/15 декодированы локально FFmpeg 9.1 в WAV PCM 24-bit; затем 15/15 успешно обработаны Offline Runner | FFmpeg AAC decoder; production AudioImporter отдельно не менялся |
| Другие CAF codecs | В inventory не найдены | Не проверялись | Inventory сообщает только AAC и LPCM CAF |

На всех 15 accepted primary FFprobe прочитал `codec_name=aac`, `profile=LC`, 44 100 Hz, 2 channels, `fltp`; CAF `desc` содержит codec ID `'aac '`, frames-per-packet 1024 и 0 bits/channel (нормально для compressed audio). Magic cookie — 39 bytes. CAF `pakt` содержит число AAC packets, valid frames, priming=2 112 frames и индивидуальный remainder. Например, `Concrete Jungle Beat.caf`: 554 packets, 564 480 valid frames, 2 112 priming и 704 remainder. У всех 15 FFmpeg WAV-копии совпали по длительности, sample rate и channels с источником; output frames совпали с CAF valid frames. SHA-256 каждой исходной CAF до и после декодирования совпал.

Диагностика показывает, что CoreAudio metadata reader открывает контейнер и packet table, но AAC-to-PCM converter не создаётся: `afconvert -f WAVE -d LEI16` завершает `ExtAudioFileSetProperty ('cfmt') failed ('fmt?')`; AVFoundation `AVAssetReader` завершился NSError -11800 с underlying OSStatus -1. JUCE `AudioImporter` получает `nullptr` от `AudioFormatManager::createReaderFor()`. Поэтому причина не в расширении или повреждённом заголовке; отказ происходит при настройке/выполнении системного AAC decode path на этих CAF. Конкретная внутренняя причина OSStatus -1 непрозрачна, поэтому не утверждаем, что это общая неспособность CoreAudio декодировать любой AAC.

Вместо добавления decoder dependency в production был выбран локальный FFmpeg 9.1 CLI для validation-only конвертации. Он декодирует эти AAC-LC payload, и его результаты проверяются до Runner. Новая зависимость/связь к JUCE, Audio Importer, CMake production targets не добавлялась. Исходники остаются неизменными; PCM-копии записаны только в ignored `results/`.

FLAC, MP3, OGG, M4A и отдельные AAC-файлы в корпусе не встретились. Отдельная поддержка этих расширений не проверялась.

## 4. Offline Validation Runner

Исходник находится в `tools/auto_slicing_validation/main.cpp`; CMake target — `AutoSlicingValidationRunner`. Инструмент не запускает UI, PluginEditor, Audio Engine или realtime callback.

Для каждой строки manifest runner:

1. Разрешает абсолютный локальный путь либо путь под заданным `--root`.
2. Вычисляет детерминированный локальный dual-64 fingerprint входного файла; fingerprint не криптографический.
3. Декодирует целый файл через production `AudioImporter`, включая проверку ошибок чтения, числа каналов и finite float samples.
4. Запускает production BPM и transient analyzers ровно один раз на неизменённом `SampleStorage`.
5. Создаёт один `AnalysisResult`, оценивает Beat Grid, передаёт те же PCM/analysis Transient и Hybrid Planner и валидирует оба плана.
6. Продолжает batch при ошибке отдельного файла и сохраняет её как локальный `error.json`.

Результаты включают per-file JSON с source ID/revision/generation, fingerprint, decoder name, source bit depth, decoded float32 format, BPM candidates, transients и их frames/confidence/strength/flux, Beat Grid/phase/reliability, планы, границы, provenance, fallback и diagnostics. Runner парсит созданный JSON перед записью, чтобы не публиковать некорректный результат.

Локальные экспорты:

- `metrics.csv` — по две строки на файл, длительности, число слайсов, provenance, fallback и Beat Grid status;
- `category_summary.csv` и `summary.json` — агрегаты batch;
- `boundaries.svg` — waveform с Transient/Hybrid границами;
- `source_decoded.wav`, `transient_audition.wav`, `hybrid_audition.wav` — source copy и audition exports. Стратегические exports соединяют slices с 250 ms тишины; это помогает сравнивать границы, но не сохраняет исходный музыкальный timing между слайсами;
- `listen_catalog.csv` и `human_review.csv` — индекс прослушивания и незаполненный лист оценки.

Все outputs созданы под игнорируемым `tests/fixtures/auto_slicing/results/`. В них могут быть локальные absolute paths, поэтому эти результаты не должны коммититься. AAC CAF decode производится отдельным локальным скриптом `tools/auto_slicing_validation/decode_accepted_aac_caf.py`; он не входит в production importer.

## 5. Пилотные результаты

### Native PCM smoke group: 15 файлов

Это техническая выборка Logic Alchemy: пять drum/percussive isolated assets, пять отдельных melodic notes/multisample assets, пять vocal/phonetic/synthetic assets. Категории взяты из ресурсных папок и имён; слухом не проверены.

- Успешное декодирование и анализ: **15/15**.
- Валидные планы Transient: **15/15**; Hybrid: **15/15**.
- Полное покрытие PCM: **15/15** у обеих стратегий.
- У обеих стратегий одинаковые границы на **15/15** файлах.
- 14/15 файлов обе стратегии оставили одним целым слайсом; один melodic sample получил два.
- Beat Grid для всех 15 привела к `transientFallback`; все планы Hybrid совпали с Transient.

Это ожидаемо для одиночных инструментальных звуков с короткой или неустойчивой ритмической структурой. Значение «один слайс» не является оценкой хорошего/плохого музыкального результата без прослушивания.

### Форматный smoke group: 2 файла

- AIF импортирован, обе стратегии вернули валидный целый план.
- PCM CAF импортирован, обе стратегии вернули одинаковый валидный план на 18 слайсов; grid не использовалась.
- Это подтверждает чтение конкретных AIF и LPCM CAF, но не все возможные вариации этих контейнеров.

### Historical Apple Loop AAC importer pilot: 15 файлов

- Доступность файлов подтверждена.
- Импорт через production `AudioImporter`: **0/15 успешно**, **15 ошибок декодирования**.
- Планировщики не запускались, поскольку runner не получил PCM.
- `afconvert` не смог декодировать проверенный Apple Loop AAC CAF, оригинал не менялся.

Для этих 15 прежних pilot-файлов сравнение Transient/Hybrid не состоялось, потому что production importer не выдал PCM. Новый принятый primary-набор декодирован отдельно и описан ниже.

### Accepted primary AAC CAF corpus: 15 файлов

Пользователь подтвердил пригодность 15 primary: 5 drums, 5 melodic и 5 vocals/voice-like. Локальный конвертер сохранил PCM WAV в `tests/fixtures/auto_slicing/results/corpus-curation/pcm-primary/`; manifest и decode report там же. После конвертации существующий Runner использовал production importer и алгоритмы, а не альтернативные планировщики.

- Декодирование: **15/15**; source hashes без изменений; WAV: 24-bit PCM, 44,1 kHz, stereo; длительности и PCM frame counts совпали с CAF valid frames.
- Runner import/analysis: **15/15**, ошибок нет; Transient plans **15/15 valid**, Hybrid plans **15/15 valid**, coverage у всех полная.
- Slice counts совпали между стратегиями на всех 15 файлах: drums — среднее 12,2, melodic — 4,4, vocals/voice-like — 6,2. Hybrid boundary arrays совпали с Transient на **15/15**; grid-assisted boundaries — 0, short slices по Runner метрике — 0.
- Fallback: drums 0/5; melodic 3/5 (`weakTransients` 2, `noFeasibleSplit` 1); vocals 2/5 (`weakTransients`). Это диагностические outcomes, не музыкальная оценка.
- Автоматические границы и waveform plots доступны в `runner-primary/`; source, Transient и Hybrid audition WAV exports тоже созданы.

Этот результат доказывает техническую декодируемость выбранных AAC CAF и прохождение текущих алгоритмов, но не то, что полученные границы музыкально удачны. User acceptance относилась к исходным кандидатам, а не к слайс-планам.

## 6. Прослушивание и оценка качества

Пользователь прослушал исходные 15 primary и подтвердил, что все подходят для тестирования. Затем пользователь заполнил оценки обеих стратегий для всех 15 результатов. Повторная проверка C.5.4 подтвердила 15/15 полных пар оценок в `runner-primary/human_review.csv` (150 числовых оценок, 30 verdict). Отдельный curation CSV содержит 15 записей `accepted` для отбора исходников, а его поля алгоритмических оценок пусты. Дубликатов, неизвестных ID и пустых полей оценки нет. Итоговый анализ приведён в [AUTO_SLICING_HUMAN_REVIEW_RESULTS.md](AUTO_SLICING_HUMAN_REVIEW_RESULTS.md); [инструкция плеера](AUTO_SLICING_HUMAN_REVIEW.md). Человеческая оценка выявила сильные оценки Drums, проблемные случаи без полезного разрезания в Melodic и Vocals/voice-like, а также дополнительные замечания по `mel-02`, `voc-03` и `voc-04`. Выводы ограничены выбранными кандидатами; содержимое файлов ещё не имеет полной независимой разметки loop/real-vocal и reference boundaries.

Для декодируемых smoke samples точные исходные пути и WAV/strategy previews перечислены в локальных `listen_catalog.csv`. Для accepted primary исходные CAF и локальные PCM/Transient/Hybrid previews указаны в `corpus-curation/listen_catalog.html` и `runner-primary/listen_catalog.csv`; сами оценки записаны в локальный `runner-primary/human_review.csv`. Статус `accepted` исходного кандидата не равен вердикту качества слайс-плана. Для продолжения нужны дополнительные разнообразные loops, ручные reference boundaries и проверка материалов с надёжной beat grid.

## 7. Математическая, техническая и музыкальная готовность

| Вид проверки | Результат |
|---|---|
| Математическая корректность | Smoke-планы прошли существующий validator, полное покрытие подтверждено; это ограниченная выборка файлов, а не доказательство для всех inputs. |
| Техническая корректность | WAV/AIF/LPCM CAF production import повторно прошли Runner smoke; 15 AAC-LC CAF декодированы FFmpeg и приняты Runner; все 30 планов прошли validator с полным покрытием. |
| Музыкальное качество | Пользователь оценил 15/15 материалов для обеих стратегий: Drums получили 5/5 Accept; Melodic — 3/5 Reject; Vocals/voice-like — 2/5 Reject. Все оценки ограничены этой небольшой curated выборкой; планы Transient и Hybrid совпали на 15/15, поэтому разница алгоритмов здесь не проверена. |

**Готовность к Basic Mode: недостаточная.** Получены реальные пользовательские сигналы по 15 материалам, включая заметные отказы из-за отсутствия полезного разрезания. Требуются эксперименты с такими случаями, расширение и разметка корпуса и проверка Hybrid на материалах с надёжной сеткой. Эти результаты не доказывают качество на всех drum, melodic или vocal loops.

Повторный анализ C.6 подтвердил, что пять Reject возникают по разным причинам: четыре fallback из-за слабой значимости событий и один noFeasibleSplit из-за единственного кандидата рядом с началом. PCM подтверждает начальную тишину в voc-04; в mel-02 click не локализован между исходным PCM, raw-range preview и production voice. Все 15 файлов повторно прошли Offline Runner без изменения числа slices. Алгоритмы не изменялись, поскольку ослабление порогов или подавление начальной границы не обосновано без reference boundaries. Подробности приведены в [AUTO_SLICING_QUALITY_IMPROVEMENTS.md](AUTO_SLICING_QUALITY_IMPROVEMENTS.md).

В C.7 декодированы и обработаны ещё 29 локальных reserve-кандидатов: 10 Drum, 10 Melodic и 9 Vocal/voice-like. Все 58 планов валидны, но категории и loop-статусы этих файлов не подтверждены человеком. На этой партии 25 Beat Grid unreliable, 3 ambiguous и 1 insufficient; reliable сеток и grid-assisted границ нет, поэтому Transient/Hybrid совпали на всех 29 файлах. Для отдельного прослушивания подготовлен review pool, не связанный с оценками прежних 15. Click в `mel-02` вероятно возникает при raw-range воспроизведении слайса без огибающей: у проверенного края уровень около 0,261, а исходный локальный межкадровый скачок около 0,00173. В C.7.1 этот диапазон дополнительно отрендерен production `SlicePlaybackEngine`/`SliceVoice`: последний ненулевой выходной sample перед тишиной около 0,00118, что показывает смягчение края envelope. Человек ещё не прослушивал capture, поэтому субъективный click не признан устранённым. Подробности C.7 приведены в [AUTO_SLICING_DIAGNOSTIC_EXPERIMENTS.md](AUTO_SLICING_DIAGNOSTIC_EXPERIMENTS.md), а измерения playback и команда review pool — в [AUTO_SLICING_C7_1_PLAYBACK_DIAGNOSTICS.md](AUTO_SLICING_C7_1_PLAYBACK_DIAGNOSTICS.md).

### C.7.1 — отдельная оценка и production playback

Изолированная очередь C.7 содержит 29/29 кандидатов со статусом `unreviewed`, пустыми оценками и вердиктами; прежняя очередь C.5 остаётся неизменной с 15/15 оценёнными кандидатами. Production capture создан через реальные классы `SlicePlaybackEngine::process` и `SliceVoice`, а не тестовую модель. Raw PCM у границы slice обрывался на уровне около 0,261 FS; штатная огибающая снижает последний ненулевой production sample примерно до 0,00118. Дополнительно сохранены варианты с контролируемо смещённой границей, MIDI note-off и повторным note-on. WAV-параметры и длины проверены. Человеческая оценка этих WAV ещё не проведена, поэтому результат подтверждает только техническое смягчение discontinuity, не музыкальное/субъективное устранение click.

## C.8 — problem-driven review и slice-count

Пользователь внёс оценки или комментарии для 11 из 29 новых материалов: 6 записей с оценками обеих стратегий, 2 только с оценками Transient и 3 только с комментариями. Остальные 18 не интерпретируются как положительные или отрицательные результаты. В девяти отмеченных проблемных файлах шесть планов имеют один slice и три — 2–3 slices; два оставшихся файла с review data — пользовательские положительные ориентиры (`mel-15` Accept обеих стратегий, `voc-10` Accept только Transient). Все proposed category tags остаются предварительными.

В полном C.7 корпусе распределение Transient slice count: 8 файлов с одним, 5 с двумя-тремя и 16 с четырьмя или более slices. Во всех 29 Hybrid повторяет Transient; ни один Beat Grid не был `reliable`. Технический разбор нашёл повторяющийся пороговый отказ слабых кандидатов, выбор только одного из двух/трёх пограничных кандидатов у `mel-12`/`voc-12`, а также ранний transient у `voc-13`, отсеянный 60 ms edge guard. Код Auto Slicing не изменялся: sensitivity what-if изменяет четыре из пяти прежде принятых Drum boundary plans при sensitivity 0.75 и не устраняет все одно-слайсовые случаи. Нужна отдельная candidate/utility калибровка с reference boundaries, прежде чем менять продуктовую политику. Детали, таблица каждого отмеченного ID и точные frame boundaries: [AUTO_SLICING_C8_PROBLEM_ANALYSIS.md](AUTO_SLICING_C8_PROBLEM_ANALYSIS.md).


## C.10 — reference-guided listening

Создан отдельный локальный player для A/B прослушивания только `mel-12`, `voc-13`, `mel-06`; исходный waveform и frame boundaries берутся из PCM и сохранённых C.9 plans. Полный content fingerprint, WAV geometry и Runner identity совпадают. Примерные времена границ, если введены добровольно, сохраняются как provisional ±50 ms ranges. Решения хранятся в отдельном ignored `results/corpus-curation/c10-listening-decisions.csv`; предыдущие оценки не затрагиваются. Пользователь сравнил все три пары baseline / sensitivity 0.75 и выбрал sensitivity 0.75 во всех случаях, отметив, что слайсов всё ещё мало. Это три парных предпочтения, а не абсолютные Accept/Reject для альтернативных планов. Аудит UI подтвердил, что при выбранных разных планах waveform получает соответствующие frame boundaries; если оба селектора вручную стоят на Baseline, границы ожидаемо совпадают. Инструкция: [AUTO_SLICING_C10_LISTENING_VALIDATION.md](AUTO_SLICING_C10_LISTENING_VALIDATION.md).

## C.11 — consolidated review и решение по алгоритму

Сводный локально воспроизводимый отчёт: [AUTO_SLICING_C11_EVALUATION_CONSOLIDATION.md](AUTO_SLICING_C11_EVALUATION_CONSOLIDATION.md). В authoritative C.7 reserve CSV есть 8 файлов с verdict, 3 только с комментариями и 18 без review data; неоценённые материалы не получают положительную оценку. C.10 содержит 3 сохранённых предпочтения в пользу sensitivity 0.75 (`mel-12`, `mel-06`, `voc-13`), причём комментарий каждого отмечает недостаточное количество slices. Это поддерживает локальное предпочтение на этих трёх примерах, но не глобальную настройку: C.9 what-if меняет границы 4 из 5 ранее принятых Drum controls, а отдельной человеческой оценки этих альтернатив нет. Глобальную sensitivity 0.75 и обязательные 4+ slices не принимать; production алгоритмы не менялись. Подробный C.9 replay export покрывает 16 targeted IDs; прежний aggregate зафиксирован отдельно как 296→346 slices на 44 файлах. Hybrid всё ещё не проверен на reliable Beat Grid.

## 8. Запуск

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON
cmake --build build --target AutoSlicingValidationRunner
./build/AutoSlicingValidationRunner_artefacts/Release/AutoSlicingValidationRunner \
  --manifest tests/fixtures/auto_slicing/results/manifest.native-pcm-smoke.csv \
  --root . \
  --output tests/fixtures/auto_slicing/results/native-pcm-smoke
```

Для принятой AAC CAF выборки локальный путь повторяется так:

```sh
python3 tools/auto_slicing_validation/decode_accepted_aac_caf.py
./build/AutoSlicingValidationRunner_artefacts/Release/AutoSlicingValidationRunner \
  --manifest tests/fixtures/auto_slicing/results/corpus-curation/pcm-primary/manifest.pcm.local.csv \
  --root . \
  --output tests/fixtures/auto_slicing/results/corpus-curation/runner-primary
```

Файлы в `results/` локальные и намеренно игнорируются Git. Не добавлять Apple Loops, PCM exports, CSV с абсолютными путями и per-file JSON в репозиторий.
