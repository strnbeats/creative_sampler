# C.26 — Slice Quality Diagnostics

## Карта компонентов

- `auto_slicing::Plan` хранит PCM identity, конфигурацию, strategy, frame boundaries и planner diagnostics.
- `auto_slicing::validatePlan` проверяет допустимость плана для source/config, включая identity, конфигурацию, границы и spacing.
- `SampleStorage` хранит неизменяемый decoded PCM.
- Offline Runner создаёт Transient/Hybrid планы, сериализует их через `planJson`, пишет WAV и waveform SVG.
- `SliceEngine` отдельно применяет границы, `SlicePlaybackSnapshot` публикует playback map.

Новая функция `auto_slicing::diagnosePlan` принимает готовый plan, PCM и конфигурацию предупреждений. Она не имеет доступа к planner, SliceEngine или playback. Её место подключения — worker/offline после выбора плана и прохождения `validatePlan`.

## Реализованный компонент

Добавлены `SliceQualityDiagnostics.h/.cpp` и исходник включён в plugin target. Компонент вычисляет на точных PCM frame intervals:

- число частей и покрытие;
- ошибки границ, нулевой длительности, gaps/overlaps и несовпадения PCM extent;
- длительность каждой части, min/median/max и долю короче настроенного порога;
- RMS, peak, crest factor и near-silence по конфигурируемой паре RMS/peak порогов;
- предупреждения для near-silent parts и короткого начального/конечного edge fragment.

При некорректном PCM/rate/config возвращается hard failure. Для валидного плана музыкальная пригодность возвращает `needsReview`, так как signal-level statistics не определяют музыкальную полезность. Однослайсовый план допустим и сам по себе не получает warning.

## Ограничения текущего среза C.26

Реализация пока **не полностью завершена**. Не подключён JSON-вывод Offline Runner, не добавлены C++ unit tests, не выполнен корпусный прогон. Не реализованы локальная near-silence fraction внутри каждого слайса, диагностика соседних тихих частей, атака/fade и полноценные размеры распределения. `quality report` пока отдельный API без call site.

Поля peak/RMS измеряются по всем каналам как объединённый набор samples. Это общий channel-agnostic показатель, он не показывает тихий отдельный канал. Конфигурационные пороги являются начальными диагностическими настройками, а не утверждёнными универсальными границами тишины. До тестирования компиляции и фикстур результаты на `voc-01` и `Water Bowl 12B` не заявляются.

Следующий безопасный шаг — unit tests API, затем вызов после `planJson` serialization source in Offline Runner и JSON schema с per-slice warnings. После этого корпусный replay должен подтвердить near-silence на `voc-01` и нейтральность однослайсового Water Bowl. Не использовать warnings для автоматического изменения плана.

## Проверки и Git

Проверки сборки C.26 запущены после включения нового source; результат фиксируется после завершения сборки. Python suite и CTest ещё не запускались после текущего изменения. `git diff --check` проверяется отдельно. Production slicing logic, пользовательские оценки, сохранённые планы и playback implementation не менялись.

Рабочее дерево содержит незакоммиченные зависимости C.20–C.25. C.26 нельзя безопасно отделить в commit без смешивания предыдущих изменений, поэтому commit/push не выполняются.

## Проверка C.26.3.1

Добавлена отдельная цель `SliceQualityDiagnosticsTests`. Проверяет целый one-shot без warning, разбиение, near-silent и тихий ненулевой PCM, короткие края, некорректную длительность, выход за PCM, неверный порядок, пустой PCM/sample rate, повторяемость измерений и неизменность PCM/plan. Полный CTest после пересборки зарегистрировал 8 целей и прошёл 8/8. Offline Runner и тестовая цель собрались. Пересборка Standalone завершилась, VST3 линковался в последнем наблюдаемом выводе, но завершение VST3 ещё не подтверждено.

Runner повторён дважды на сохранённом manifest C.22 в новых `c26-diagnostics-run1` и `c26-diagnostics-run2`. Обработано 27 PCM fingerprints, 54 Transient/Hybrid plans, пропусков в этой manifest нет. Детерминированные JSON-файлы побайтно совпали между повторами. В этих 27 результатах warnings отсутствовали. Выборка не содержит `voc-01`, `voc-05` и Water Bowl. Сохранённые отдельные WAV этих случаев ещё не включены в Runner manifest, поэтому их метрики в этом прогоне не установлены. `dru-09`, `mel-11`, `mel-13` и `voc-09` присутствуют в holdout manifest.

Полный Python suite запускался, но окончательный сводный код завершения в этой сессии не зафиксирован. Нельзя считать его подтверждённо пройденным. Корпусный объём C.26 остаётся неполным: primary/reserve и семь conditional plans не покрыты целиком, Water Bowl и `voc-01` требуют отдельного точного входного manifest. Предупреждения компилятора C.26 после явного преобразования frame count исчезли в последней сборке Runner.

## C.26.5 — восстановленный охват корпуса

Инвентаризация нашла WAV и планы целевых случаев в `pcm-primary`, сохранённых `runner-primary`/`c21-native` и `c23-one-shot-t4n849yq/native`. Исходный файл Water Bowl 12B доступен в виде сохранённого `source_decoded.wav`, связанного с C.23 one-shot result. Первоначальный Logic filesystem source path из manifest сейчас недоступен, поэтому использован уже сохранённый decoded WAV и исходный одно-слайсовый план из C.23. Новый WAV не создавался.

Сформирован локальный `c26-final-coverage/manifest.csv`, объединяющий C.20 final manifest (17 entries), C.22 holdout (27 entries) и сохранённый Water Bowl decoded PCM. Физические входы дедуплицированы по SHA-256. Получено 45 уникальных WAV fingerprints. Это 44 файла из объединённых loop/holdout манифестов и один Water Bowl source. По этим PCM построены 45 Transient и 45 Hybrid результатов Offline Runner, плюс по два Conditional Conservative plan-result на вход (`conservativeAlternative` и `conditionalSelection`) — всего 180 plan diagnostics. Пропуски Runner — 0. Два запуска создали 90 диагностических JSON каждый, все соответствующие файлы побайтно совпали.

Это полный охват обнаруженных локальных PCM для перечисленных C.20/C.22 manifests и выделенных специальных файлов, а не утверждение о всех исторических входах C.5–C.25. Отдельные старые plans в C.13–C.21, для которых нет однозначно связанного исходного PCM в манифестах, не импортировались как будто их удалось переиспользовать. Каталог C.26 содержит manifest, `run/` и `repeat/`.

### Адресные результаты

- `voc-01`: native Conditional plan имеет 9 slices. Интервалы `[0, 11025)` и `[11025, 22050)` при 44.1 kHz длительностью 250 ms каждый. RMS соответственно `0.0000474116` и `0.0000506510`, peak `0.000176430` и `0.000192761`. Оба ниже настроенной пары порогов `RMS ≤ 0.0001` и `peak ≤ 0.001`, поэтому получают near-silent warning. Их выборка ненулевая, следовательно сигнал не является цифровым нулём. Альтернатива и условный выбор имеют идентичную геометрию, поэтому эти два PCM интервала повторяются в двух записях. Transient/Hybrid baseline здесь по одному slice и не содержат внутренних near-silent warnings.
- `Water Bowl 12B`: decoded source 32,734 frames, 44.1 kHz, mono. Transient, Hybrid и Conservative selection валидны, каждый имеет один slice `[0, 32734)`, полное покрытие, без geometry errors и без warnings по содержимому. Один slice не создаёт ошибку. Это подтверждает диагностическое поведение для сохранённого decoded WAV; оригинальный путь Logic в manifest отсутствует в текущей среде.
- `voc-05`, `dru-09`, `mel-11`, `mel-13`, `voc-09` все найдены. Conservative counts: 3, 4, 7, 7 и 3. Семь conditional switches доступны: `dru-09` (4), `mel-11` (7), `mel-13` (7), `mel-14` (11), `voc-07` (8), `voc-09` (3), `voc-11` (8). Все проходят полное PCM покрытие.

Сводка warnings по сохранённым plan records: 7 near-silent slice-records, все относятся к двум интервалам `voc-01`, продублированным между Conservative alternative и selection. Уникальных near-silent интервалов два. Short/edge warnings в этих результатах не зарегистрированы. Geometry failures нет. Короткий слайс не получает автоматический near-silence статус только из-за длительности. Эти показатели описывают PCM и геометрию планов, не музыкальную полезность.

### Проверки

C.26.5 использовал C++ Offline Runner. Результат исходного 27-sample holdout остаётся отдельным: 27 PCM / 54 Transient+Hybrid plan, без пропусков. Новый объединённый корпус содержит 45 уникальных WAV / 180 plan-result diagnostics. JSON parsing, sample/fingerprint linkage, корректность границ и повторяемость проверены. Ранее подтверждённые в C.26.4 CTest 8/8, Python suite, Standalone и VST3 остаются результатами той проверки. Полные сборки и suites повторно для C.26.5 не запускались.

Рабочее дерево содержит незакоммиченные зависимости предыдущих этапов. Commit/push не выполнялись.
