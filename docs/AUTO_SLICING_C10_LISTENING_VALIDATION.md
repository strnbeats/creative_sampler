# Auto Slicing C.10 — Reference-Guided Listening & Boundary Validation

## Назначение и текущий статус

Подготовлен отдельный локальный плеер для человеческого A/B сравнения сохранённых C.9 планов на трёх материалах: `mel-12`, `voc-13`, `mel-06`. Он помогает выбрать предпочтительный результат и при желании добавить примерные user reference ranges. Плеер ничего не оценивает автоматически; человеческое прослушивание и решения **пока не внесены**.

У всех трёх sample подтверждены геометрия PCM 44.1 kHz, 2 канала, PCM WAV 24-bit и полный `dual64-mix-v1` content fingerprint против сохранённых Runner metadata и C.9 JSON. Длительности: `mel-12` — 3.750 s, `voc-13` — 4.800 s, `mel-06` — 7.680 s. Сервер дополнительно проверяет путь, frames, sample rate, каналы и fingerprint при старте. В интерфейс не передаются локальные filesystem paths.

## Воспроизводимость C.8 / C.9

Исходный код задаёт порог формулой:

```text
threshold = minimumSignificance
          + (1 - sensitivity) * (1 - minimumSignificance) * 0.30
```

При `minimumSignificance≈0.35` и sensitivity `0.75` результат — **0.39875**. Поэтому записанные в C.8 0.40375 были арифметической ошибкой. При текущем penalty `0.015` candidate replay для `mel-12` выбирает cuts `[46768, 61948, 129532]`, то есть 4 slices; `114000` проходит threshold/spacing, но не выбирается DP utility. Ранее сохранённый C.8 cut list `[46768, 61948, 114000, 129532]` воспроизводится при том же threshold с effective penalty `0.014`. C.8 указывал penalty `0.015`, а его промежуточный скрипт/экспорт отсутствует. Следовательно, точный прежний threshold и boundary list не получаются из одной описанной конфигурации; доказано расхождение параметров/расчёта, но нельзя установить, какой именно промежуточный код породил первоначальный результат. Это отражено в [C.8 анализе](AUTO_SLICING_C8_PROBLEM_ANALYSIS.md) и в этом отчёте.

Независимый replay baseline точно совпал на всех 44 сохранённых C.5/C.7 samples. Sensitivity 0.75 изменяет суммарное число slices 296→346, меняет 4/5 ранее принятых Drum boundary plans (`dru-03` не меняется) и создаёт у `mel-12` 4 slices при penalty 0.015. Это численный replay, не свидетельство музыкального улучшения.

## Планы, доступные в плеере

Плеер использует только baseline и варианты из сохранённого C.9 `experiments.json`. Новый эксперимент или граница для заполнения интерфейса не создаются. Варианты с полностью совпадающими frame boundaries скрываются; число таких эквивалентных вариантов видно в карточке sample.

| Sample | Доступные геометрически различные планы | Различия |
|---|---|---|
| `mel-12` | baseline; `penalty_none`; `sensitivity_0_75`; `sensitivity_0_90` | Cuts: baseline `[61948]`; `penalty_none` `[46768, 61948]`; `.75` `[46768, 61948, 129532]`; `.90` `[31280, 46768, 61948, 114000, 129532]`. Saved `sensitivity_0_65` совпадает по boundaries с `penalty_none`; `penalty_half` — с baseline. |
| `voc-13` | baseline; `sensitivity_0_75` | Baseline cuts: none. Sensitivity .75: `[106273]`. Saved sensitivity .90 даёт те же boundaries. Ранний cut frame 260 не добавлялся: в C.9 нет edge-handling alternative. |
| `mel-06` | baseline; `sensitivity_0_65`; `sensitivity_0_75`; `sensitivity_0_90` | Cuts: baseline `[317544]`; `.65` `[148188, 317544]`; `.75` `[148188, 169352, 317544]`; `.90` `[21072, 148188, 169352, 317544]`. Оба penalty variants совпадают с baseline. |

Frame boundaries берутся напрямую из сохранённых C.9 планов; альтернативные slices строятся по `[startFrame, endFrame)` из соседних точек границ. Никакие SVG координаты не участвуют в playback. Для `voc-13` UI сравнивает только существующие сохранённые варианты; ручная обработка события в первых 6 ms отсутствует.

## Локальный инструмент

Запуск из корня репозитория:

```sh
python3 tools/auto_slicing_validation/c10_listening_server.py
```

Для запуска должны существовать локальные C.7 PCM/Runner results и C.9 `experiments.json` в `tests/fixtures/auto_slicing/results/corpus-curation/`; они игнорируются Git и не включаются в проектные коммиты.

Открыть `http://127.0.0.1:8766/`. Сервер слушает только loopback, принимает только три фиксированных sample ID, не принимает пути от клиента и отдаёт только их WAV. Для остановки — `Ctrl-C` в окне сервера. Если порт 8766 занят, у сервера есть `--port <номер>`.

На странице можно слушать Original, целую последовательность slices или каждый slice отдельно; сравнивать два плана A/B; просматривать исходный waveform и frame-aligned границы обоих планов; выбирать slice кликом по waveform или списку; смотреть длительности, параметры sensitivity/threshold/penalty, fallback и различия boundary sets. Play/pause/stop и позиция playback доступны в одном окне.

Доступные listening decisions: A лучше, B лучше, оба приемлемы, оба неудовлетворительны, разница неочевидна. Комментарий необязателен. Опциональный ввод примерного времени в секундах сохраняется как user-provided **provisional** frame range с окном ±50 ms; это не точная разметка, не подтверждённый reference и не обязательное поле.

Решения атомарно сохраняются в отдельный локальный, Git-ignored файл:

```text
tests/fixtures/auto_slicing/results/corpus-curation/c10-listening-decisions.csv
```

Одна запись относится к конкретной паре `sample + plan A + plan B`; повторное сохранение обновляет эту пару, другие сравнения остаются. CSV создаётся только после первого решения. Старые `human_review.csv`, C.5/C.7 оценки, C.9 JSON и аудиофайлы не читаются для записи, не заменяются и не изменяются.

## Проверки и границы вывода

- C.9 source PCM fingerprint, WAV geometry и Runner identity проверяются при загрузке плеера.
- HTTP API проверено на трёх фиксированных samples, доступных saved plans, audio/wav response и отказ path traversal.
- Проверено атомарное сохранение, повторное обновление решения, сохранение разных A/B пар и валидация примерных ranges.
- C.9 baseline exact replay: 16/16 selected files; полный C.5/C.7 replay sensitivity 0.75: 44/44 baseline совпали.
- Python unit tests и JavaScript syntax check проходят; `git diff --check` проходит.

Человек ещё не прослушивал эти варианты в новом плеере, поэтому пока нет выводов о предпочтительных границах. Не делались C++ build/CTest: production C++/CMake не менялись. Transient Analyzer, AutoSlicePlanner, Hybrid, Slice Plan Validator, Slice Engine, SliceVoice, playback, production UI и прежние user ratings остались вне изменений.

## Следующий шаг

Пользователь прослушивает пары для `mel-12`, `voc-13` и `mel-06`, сохраняет выбор и короткие комментарии, при желании отмечает примерные ориентиры. Затем новые решения сопоставляются с конкретными экспериментальными параметрами. Предпочтение одного файла не превращается автоматически в изменение алгоритма; для обобщения потребуется несколько подтверждённых примеров и отдельная проверка регрессий.
