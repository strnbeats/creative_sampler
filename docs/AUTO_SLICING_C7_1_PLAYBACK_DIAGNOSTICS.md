# Auto Slicing C.7.1 — Human Review & Production Playback Capture

Дата: 29 ноября 2026 г.

## Результат проверки review queue

Для C.7.1 используется отдельная очередь из 29 резервных кандидатов C.7:

`tests/fixtures/auto_slicing/results/corpus-curation/c7-expansion/runner-primary/human_review.csv`

На момент проверки в ней 29 уникальных записей со статусом `unreviewed`, без числовых оценок и вердиктов. Предварительные категории показываются отдельным режимом review player и не считаются подтверждёнными до прослушивания. Старый файл `corpus-curation/runner-primary/human_review.csv` остался отдельным: 15 из 15 прежних кандидатов имеют заполненные оценки. CSV, результаты и аудио не изменялись этой проверкой.

Проверки Review Player подтвердили фильтрацию reserve-кандидатов, локальное сохранение и восстановление после перезапуска, а также сохранение прежних строк при расширении CSV. Отдельный режим запуска:

```sh
python3 tools/auto_slicing_validation/review_server.py \
  --results-root tests/fixtures/auto_slicing/results/corpus-curation/c7-expansion \
  --include-unreviewed-reserves \
  --port 8766
```

Откройте `http://127.0.0.1:8766`. Оцените Transient и Hybrid независимо, выставьте требуемые оценки и вердикты, добавьте предпочтение и сохраните запись. Для завершённой оценки заполните обе стратегии и предпочтение; интерфейс показывает общий прогресс. Проверить итог можно по 29 уникальным `local_id` и статусу `reviewed` в отдельном CSV. Остановить сервер — `Ctrl+C`. Старый CSV находится в `runner-primary` родительского `corpus-curation`, а не в `c7-expansion`.

## Production playback capture для `mel-02`

Добавлен опциональный offline capture в тест существующего `SlicePlaybackEngine`. При заданных переменных окружения тест открывает тот же локальный `source_decoded.wav`, создаёт обычный `SliceEngine` slice и immutable playback snapshot, отправляет MIDI-события и рендерит блоки через production `SlicePlaybackEngine::process` и его настоящий `SliceVoice`/ADSR. Это не упрощённый renderer и не изменяет код продукта. Без переменных окружения тест не читает локальный материал и не создаёт диагностические файлы.

Исследованный slice — `[291144, 296424)` в исходных PCM frames, 5 280 frames (около 119,73 ms), stereo, 44,1 kHz. Источник — существующий локальный `runner-primary/mel-02/source_decoded.wav`. Сгенерированные файлы находятся в ignored-папке:

`tests/fixtures/auto_slicing/results/corpus-curation/c7-1-production-capture/`

| Вариант | Содержание |
|---|---|
| A | Оригинальный полный WAV — исходник из локального `runner-primary/mel-02/`. |
| B | `B_raw_slice.wav`: точный PCM range без envelope, 5 280 frames. |
| C | `C_production_engine_slice.wav`: тот же range через production playback path, default параметры slice; 5 632 frames в WAV, включая округление длины до последнего render block. |
| D | `D_production_shifted_boundary.wav`: диагностический вариант с прежним тестовым концом `296257`; остальные настройки те же; 5 120 output frames. |
| E | `E_production_noteoff_midway.wav`: MIDI note-off на frame 2 640 при тех же границах; 5 632 output frames. |
| F | `F_production_noteoff_and_retrigger.wav`: note-off на frame 2 640 и повторный note-on на frame 3 000; 8 704 output frames из-за второго голоса. |

Для повторной записи нужна новая пустая директория: harness намеренно отказывается перезаписывать существующий capture. Пример для нового пути:

```sh
CREATIVE_SAMPLER_C7_1_SOURCE="$PWD/tests/fixtures/auto_slicing/results/corpus-curation/runner-primary/mel-02/source_decoded.wav" \
CREATIVE_SAMPLER_C7_1_CAPTURE_DIR="$PWD/tests/fixtures/auto_slicing/results/corpus-curation/c7-1-production-capture-rerun" \
  build/CreativeSamplerTests_artefacts/Release/CreativeSamplerTests
```

Переменная capture включает диагностический test case; запуск полного unit-test executable также повторяет остальные unit tests. Все выходы — локальные WAV для анализа/прослушивания, не production assets.

## Измерения и интерпретация

У полного исходника и точного raw-range waveform сохраняет ненулевую амплитуду у выбранного конца: последний raw sample около `0,260674` full scale; межкадровая разность исходника на boundary `296424` около `0,001162`. Следовательно, PCM в этой позиции меняется плавно, однако резкий переход от ненулевого последнего sample к тишине в raw preview создаёт потенциальный скачок около `0,261`.

Вариант C читает тот же диапазон, но штатная 5 ms attack поднимает уровень от нуля, а `SliceVoice` начинает ограниченный release, когда до slice end остаётся около 5 ms. Последний ненулевой выходной sample перед тишиной — около `0,001180` (примерно в 221 раз ниже уровня последнего raw sample, порядка 46,9 dB по амплитуде). D с альтернативной границей заканчивается примерно на `0,000159`. Это подтверждает, что production envelope существенно смягчает обрыв на границе; численная оценка сама по себе не подтверждает субъективное отсутствие click.

E/F показывают обработку note-off и повторного note-on тем же production engine. F длится дольше C, что подтверждает запуск второго голоса после повторного note-on. На коротком 120 ms slice принудительный end-release в `SliceVoice` ограничивает длительность первого голоса; поэтому E не изолирует note-off termination для длинного sustain и не доказывает самостоятельную причину click в lifecycle. Чтобы отдельно проверить note-off, нужен контрольный slice длиннее release либо удерживаемая тестовая нота, сохраняя тот же production path.

Результаты WAV проверены по заголовкам, частоте, каналам и длине; записи декодируются стандартным WAV reader. Playback capture выполнен production-классом. Человек не прослушивал новые A–F варианты в рамках этой задачи. Поэтому установлен факт ненулевого raw cut и измеренное смягчение production envelope; субъективный диагноз click остаётся неподтверждённым. Review player raw slice без envelope может объяснить замечание пользователя, но нельзя утверждать, что это была единственная причина.

## Проверки и границы изменений

- `CreativeSamplerTests` Release target собран; полный executable с включённым capture завершился успешно.
- Полный CTest: 5/5 прошли.
- Review server tests: 5/5 прошли, включая отдельную reserve queue, сохранение/перезагрузку и сохранность прежних CSV-записей.
- `git diff --check` проверен для изменений этапа.
- Изменён только тестовый playback capture и документация. `SliceVoice`, envelope, planner, Slice Engine, AudioImporter и production UI не менялись.
- Никакие оценки не заполнялись автоматически; 29 новых файлов всё ещё требуют прослушивания человеком.

Следующий шаг для C.7.1 — пользовательское прослушивание расширенной очереди и вариантов B/C/D, особенно `mel-02`. Только после него можно сделать вывод, слышен ли click в production output и является ли отличие границы музыкально приемлемым.
