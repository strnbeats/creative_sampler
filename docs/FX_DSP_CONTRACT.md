# Creative Sampler — FX DSP Contract

**Статус:** проект спецификации, не существующая реализация. Все значения ниже — конкретное предложение для реализации и последующей проверки на слух. Названия пресетов и визуальная система взяты из утверждённых материалов; новые DSP-цепи и 60 назначений макросов ещё требуют продуктового подтверждения.

## 1. Аудит текущего состояния

| Компонент | Состояние | Что требуется |
|---|---|---|
| DSP implementation | Частично | Есть один фиксированный мастер-процессор `BasicFxProcessor`: LP tone → мягкая сатурация → фиксированный feedback delay → dry/wet blend. Нет реестра, независимых FX instances или свободной цепи. Реализовать узлы по разделу 3 и детерминированный render path. |
| FX parameters | Частично | Четыре APVTS параметра `fx_tone`, `fx_drive`, `fx_echo`, `fx_blend`, нормализованные 0…1 и читаемые в аудио-колбэке через atomic values; per-slice FX нет. Добавить валидируемые реальные параметры узлов и шесть stable macro slots. Не менять существующие parameter IDs без миграции. |
| FX chains | Отсутствует | Ввести линейную упорядоченную chain из валидированных instances с bypass, wet/dry, scope и безопасной заменой. Сегодня порядок задан кодом и не редактируется. |
| Preset system | Частично | Есть четыре набора значений существующих параметров (`Clean`, `Warm Tape`, `Soft Space`, `Crushed`), но имя пресета вычисляется по совпадению текущих четырёх чисел. Нет сохранённого preset ID и chain definitions. Добавить versioned factory catalog из десяти концепций. |
| Macro mapping | Отсутствует в DSP | Четыре production-крутилки напрямую управляют четырьмя параметрами. Шесть макросов из UI exploration меняют только demo state; их пары целей — примеры. Добавить native mapping от макроса к нескольким параметрам с range/curve/validation. |
| Modulation | Отсутствует | Нет XY, LFO или modulation routes. В первой FX-версии не включать XY/LFO; добавить их только отдельной фазой с ограниченными маршрутами и отдельным аудиотестом. |
| UI controls | Реализовано частично / демонстрация | UI-v2 показывает четыре рабочих controls текущего DSP. `MacroDial` и 12 SVG material archetypes реализованы в exploration; Basic production UI их не использует. Перенести утверждённые геометрию, материал, engraving, copper scale, value/drag/keyboard behavior как presentation слой после готовности runtime DTO. |

### Реальный signal path и переиспользуемые части

- `processBlock()` складывает sample playback и slice voices, затем применяет `BasicFxProcessor`; текущая FX обработка глобальная, после суммирования.
- `BasicFxProcessor::prepare()` выделяет буферы фиксированной задержки и настраивает сглаживатели. `process()` не создаёт контейнеры, но вычисляет параметры фильтра для каждого блока и обрабатывает каждый sample через `tanh`; oversampling отсутствует. `getTailLengthSeconds()` сейчас возвращает 1.5 s; текущий эффект имеет фиксированную задержку 280 ms и короткую обратную связь. `PluginProcessor` не переопределяет `getLatencySamples()`, поэтому текущая FX задержка не объявлена хосту как plugin latency.
- `SliceVoice` уже выполняет per-slice Volume, equal-power Pan, Pitch через общий `BandlimitedResampler` и ADSR. Это voice DSP, не FX chain. Эти структуры следует сохранить и расширять только через явно ограниченный per-voice insert path.
- `AudioProcessorValueTreeState` даёт stable host parameters и сохранение их значений. Текущий preset apply меняет четыре параметра отдельными host gestures; полноценный chain/preset state не сохраняется.
- `SlicePlaybackSnapshot` и `SlicePlaybackEngine` задают подходящий контракт для immutable audio configuration, атомарной публикации и retirement вне audio thread. FX chain должен использовать такой же ownership discipline, без освобождения DSP state в `processBlock()`.
- `ADSREnvelope` и `BandlimitedResampler` можно переиспользовать как существующие per-slice DSP-компоненты. Среди других новых FX модулей в `src/dsp` сейчас нет.

`docs/BASIC_MODE_VISUAL_SPEC.md` фиксирует Organic Depth и 12 реализованных визуальных архетипов; `web-ui/exploration/basic-mode/README.md` прямо называет exploration демонстрационной. Десять названий, demo chains, начальные проценты, материалы и две текстовые цели каждого макроса уже определены, но не являются DSP instances или активными назначениями. `BASIC_MODE_DESIGN.md` также описывает FX runtime как будущий этап. Настоящий документ впервые предлагает полную конкретную карту эффектов и назначений; это не ретроспективное утверждение, что она существовала раньше.

## 2. Предлагаемый набор DSP-модулей

Предлагается восемь типов. Все значения параметров передаются как конечные числа в физических единицах; узел валидирует диапазон до публикации. `mix` — линейный 0…1, если в таблице не указан иной смысл. Каждый узел имеет `enabled`, `bypassRamp`, `mix` и собственные параметры. Bypass не должен обрывать задержанные хвосты мгновенно.

| FX type | Алгоритм и параметры v1 | Smoothing, latency, CPU | Scope / oversampling / взаимодействия |
|---|---|---|---|
| **TapeSat** | Детерминированный 2-stage waveshaper: pre-emphasis → asymmetric soft clip → tone recovery. `driveDb` 0…24 dB; `bias` −0.5…+0.5; `toneHz` 2 kHz…20 kHz; `mix` 0…1. Не добавлять имитацию wow/noise сюда: движение и degradation принадлежат отдельным узлам. | Control smoothing 10 ms для drive/bias, 20 ms для tone/mix. 2× oversampling через два линейно-фазовых 31-tap half-band FIR (up/down); round-trip group delay ровно 15 PCM frames. Global FX graph и bypass/dry path выравниваются до постоянных 15 frames, `getLatencySamples()` всегда сообщает 15 после `prepareToPlay`, чтобы смена preset не меняла PDC. CPU средний, ограничен активными каналами и двумя FIR. | Только global в v1, чтобы per-voice latency не расходилась с обычными voices. Oversampling 2× только в TapeSat, не 4×. До Reverb/Delay уменьшает алиасинг; после них может окрашивать хвост и повышать CPU. Headroom: внутренний float, никаких скрытых normalizing gains. |
| **Space** | 8-line feedback-delay network (FDN), ортогональная матрица Hadamard, damping LP в feedback и ранний allpass diffuser. `decaySec` 0.15…12 s; `size` 0.5…2.0; `preDelayMs` 0…200 ms; `dampingHz` 1 kHz…18 kHz; `stereoWidth` 0…1; `mix` 0…1. Feedback автоматически ограничить устойчивым decay; пользовательское значение не может сделать петлю нестабильной. | 20 ms smoothing параметров; `decaySec`/size меняются сглаженно и не пересчитывают буферы. Wet onset определяется pre-delay, но прямой dry path имеет 0 samples latency; сообщаемая algorithmic latency 0. CPU низкий/средний; хвосты максимум 12 s. | Только global в v1. Без oversampling. Работает лучше после Filter/TapeSat; Delay перед ним питает хвост повторениями. Не создавать один FDN на каждый slice/voice. |
| **Delay** | Две независимые stereo lines с cross-feedback/ping-pong routing и tone LP в петле. `timeMs` 10…2000 ms; `feedback` 0…0.90; `toneHz` 200 Hz…18 kHz; `stereoMode` mono/pingPong; `width` 0…1; `mix` 0…1. V1 только свободное время в ms, без скрытой зависимости от BPM. | 10 ms smoothing mix/feedback/tone; time использует fractional-delay read head и 30 ms crossfade между старыми/новыми tap positions. 0 algorithmic latency в dry path; wet repeats являются намеренной задержкой. CPU низкий; память выделяется при prepare, до 2 s/channel. | Только global в v1, чтобы хвосты не размножались по голосам. Без oversampling. После Modulation или Bitcrush для повторов; перед Space для реверберации повторов. |
| **Modulation** | Stereo chorus/flanger с quadrature LFO, cubic fractional delay и bounded feedback. `mode` chorus/flanger; `rateHz` 0.05…8 Hz; `depthMs` 0…15 ms; `feedback` −0.70…+0.70; `phaseDeg` 0…180; `mix` 0…1. Отдельная свободная LFO shape в v1 — sine/triangle, никаких пользовательских LFO пока нет. | 10 ms smoothing depth/feedback/mix; LFO phase непрерывная. 0 algorithmic latency в dry path, wet path имеет модуляционную задержку 0…15 ms. CPU низкий. | Global и per-slice, максимум один Modulation node в одном per-voice chain. Без oversampling. До Delay создаёт модулированные повторы; после TapeSat не меняет его intermodulation. |
| **GranularTexture** | Bounded circular history buffer, максимум 8 Hann-window grains на канал, overlap-add; deterministic scheduler, фиксированный seed в preset, без случайной аллокации. `grainMs` 20…250 ms; `densityHz` 2…32 grains/s; `positionSprayMs` 0…250 ms; `pitchSemitones` −12…+12; `stereoSpread` 0…1; `mix` 0…1. | 20 ms smoothing density/mix; grain size и pitch применяются к новым grains, уже звучащие grains не пересчитываются. 0 plugin algorithmic latency для dry path; wet onset/grain history зависит от размера/позиции grain. CPU высокий относительно других модулей, но жёстко ограничен 8 grains × channels. | Только global в v1. Без oversampling. Не запускать копию на каждый voice. Перед Space создаёт текстуру с общим хвостом; перед Filter позволяет отфильтровать гранулярный слой. |
| **Filter** | TPT state-variable filter (zero-delay feedback topology) с LP/HP/BP/notch. `mode`; `cutoffHz` 20…20000 Hz; `resonanceQ` 0.5…12; `mix` 0…1. Cutoff clamp ≤ 0.45×sample rate. | 5 ms smoothing cutoff/Q/mix, коэффициенты пересчитываются с ограниченной частотой блока/сегмента и сглаживаются; никаких скачков параметров на границе блока. 0 samples latency. CPU низкий. | Global и per-slice. Без oversampling и без собственной сатурации, чтобы не дублировать TapeSat. До/после Modulation и Bitcrush даёт разные тембры. |
| **Bitcrush** | Hold-last sample + uniform quantizer с TPDF dither выключаемым по умолчанию (preset-controlled, deterministic seed). `bitDepth` 4…24 bit; `holdRateHz` 1 kHz…48 kHz; `jitter` 0…1 только для seed-based bounded sample-hold variation; `mix` 0…1. Hold rate ограничивается Nyquist текущего output rate. | 5 ms smoothing mix/jitter; bit depth и hold rate пересекают ступени через 10 ms crossfade/quantizer interpolation, чтобы избежать управляющих щелчков. 0 algorithmic latency. CPU очень низкий. | Global и per-slice. Oversampling не применять: aliasing — управляемая часть эффекта. До TapeSat формирует входные ступени; после Filter смягчает спектр. |
| **StutterGate** | Синхронизация не использует Sync with BPM в v1. Gate с переменной огибающей плюс повтор последнего окна из preallocated ring; `rateHz` 0.5…20 Hz; `duty` 0.05…0.95; `repeatWindowMs` 30…1000 ms; `repeatCount` 1…8; `gateDepth` 0…1; `mix` 0…1. Повтор детерминированный, без probability/randomness в первой версии. | 5 ms smoothing gate depth/mix, 20 ms для rate/duty; изменения repeat window переходят crossfade за 10 ms. 0 plugin algorithmic latency для dry path; wet повтор — художественное удержание ранее записанного окна. CPU низкий; память 1 s/channel на активную instance. | Global и per-slice, максимум один узел на voice. Без oversampling. До Delay создаёт ритмические повторы; после Delay захватывает уже повторённый сигнал и дороже по хвостам. |

### Системные параметры и точность

- Узлы используют float PCM и поддерживают mono/stereo. Stereo узлы сохраняют image при `width=0`; mono вход не создаёт искусственную ширину без явно включённого модуля.
- Все automation и macro values ограничиваются допустимым диапазоном; NaN/Inf отклоняются на control thread и заменяются последним валидным состоянием, а не проходят в DSP.
- DSP получает smoothed physical targets. `mix` использует equal-power dry/wet law по умолчанию; исключение — Bitcrush/Filter preset-specific mapping может задавать linear law, только если A/B tests подтвердят отсутствие провала громкости.
- Latency указывается как latency пути, а не задержка эффектного хвоста. FX graph v1 резервирует постоянные 15 PCM frames для TapeSat и выравнивает все dry/wet маршруты до этой задержки; остальные узлы не добавляют path latency. До интеграции выполнить impulse test на всех поддерживаемых sample rates и проверить host PDC в Standalone/VST3. Если 31-tap FIR не даёт измеренную round-trip latency 15 frames после конкретной реализации, contract должен быть обновлён до кода, не компенсироваться скрытым округлением.
- CPU estimates — проектные классы, а не замеры. До production gate измерить на 44.1/48/96 kHz, block 32/64/128/512, mono/stereo и полном polyphony. Не нормировать значения CPU заранее без профиля на macOS и Windows.

## 3. FX chain и runtime contract

### Структура состояния

```text
FxPresetDefinition(schemaVersion, presetId, name, tags,
                   initialMacroValues[6], macros[6], modulationRoutes[])
  └── chain[] in execution order
        └── FxNodeDefinition(nodeId, effectType, scope, enabled, mix, parameters)
```

- `nodeId` уникален внутри preset; повторяющийся `effectType` допустим, mutable state независим.
- Цепь v1 линейная, максимум 8 global nodes. Никаких feedback graph cycles между nodes; feedback существует только внутри Delay, Space и StutterGate с отдельными stability bounds.
- На каждом node: `enabled`, `mix`, `scope = global | slice`. Unsupported scope для конкретного типа отклоняется validator. Preset data не исполняет скрипты или внешние плагины.
- Точный порядок v1: PCM чтение текущего slice region → per-slice FX inserts в chain order → ADSR × velocity × slice Volume → slice Pan → суммирование voices и обычного sample playback → global FX chain в chain order → Master Volume → output. Это меняет нынешний порядок, где Master Volume применяется до `BasicFxProcessor`; сохранить прежнее звучание и host automation надо проверить отдельным migration test перед переходом. Ни один node не может переставлять границы или менять Slice Plan.
- Global chain создаёт одну instance на плагин, а не на slice. Per-slice FX запускаются только на active voices, не на всех `SliceEngine` entries; лимит 16 voices уже задан `SlicePlaybackEngine`. Per-voice chain — максимум 4 nodes на voice и только модули, помеченные per-slice capable. Reverb, Delay, GranularTexture и oversampled TapeSat остаются global в v1; Filter, Modulation, Bitcrush и StutterGate могут быть per-slice.
- PCM/SampleStorage общий, но Basic Slice Plan и Advanced Slice Plan, ручные правки и playback snapshots остаются независимыми. Переключение режима выбирает соответствующее состояние и не копирует/не сбрасывает другой Slice Plan. FX chain/state хранится отдельно от обоих планов и переживает смену режима.
- Basic управляет global chain preset-specific macros. В Advanced те же глобальные FX могут быть доступны через подробную панель; per-slice overrides принадлежат отдельным слайсам. FX state не объединяется с Basic/Advanced Slice Plan state.

### Bypass, mix, reorder и preset transition

- Bypass ramp: 10 ms; `mix` сглаживается и не сбрасывает внутреннее состояние, пока node остаётся в chain.
- Add/remove/duplicate/reorder — control-thread operation: validate definition, allocate/prepare node state на worker, затем передать готовый immutable chain snapshot и revision в audio processor.
- At block boundary audio thread принимает только готовый указатель/конфигурацию через bounded lock-free handoff. Не строит цепь, не создаёт vector/string, не освобождает память и не блокирует callback. Предыдущий snapshot освобождается control thread через retirement queue после прекращения его использования voices/audio.
- Preset switch с одинаковым типом/порядком узлов обновляет параметры на существующих instances с ramp. При topology change сделать 30 ms equal-power crossfade old/new global chains; во время перехода допускается максимум две global chains. Старый tail приглушается за 100 ms после crossfade; решение о сохранении полного старого tail требует отдельного CPU/слухового теста.
- На время подготовки новый preset остаётся `pending`; UI подтверждает его только native ACK. Ошибка валидации/alloc/публикации сохраняет активную цепь и macro labels.
- Save state хранит schema version, preset ID, node order/types/parameters, six macro values, per-slice FX overrides и compatibility data. Factory presets локальны и versioned; пользовательские пресеты — вне v1.

### Совместимость с существующими сессиями и automation

- Не менять IDs `volume`, `fx_tone`, `fx_drive`, `fx_echo`, `fx_blend`; сохранить их диапазоны и host automation clips.
- Migration state без FX schema получает `legacy-basic-v0` совместимый chain: `fx_tone/drive/echo/blend` продолжают управлять нынешним звуком либо импортируются в эквивалентные Filter/TapeSat/Delay settings. Вариант должен пройти null-input, impulse и rendered-audio comparison перед удалением старого path.
- Новые stable macro IDs: `fx_macro_1`…`fx_macro_6`, normalized 0…1, APVTS host automatable. Label/hint/mapping динамические из текущего preset, ID slot остаётся неизменным. Preset selection — отдельный stable choice parameter `fx_preset` с десятью factory IDs; state дополнительно сохраняет string preset ID/schema, чтобы не зависеть от порядка choice.
- Macro gestures и preset selection начинают/заканчивают host gestures один раз на пользовательское действие; внутренний mapping обновляет DSP parameter targets без вызова UI из audio thread. Текущие четыре parameter IDs остаются compatibility controls, не показываются как отдельные Basic knobs для нового preset runtime.

## 4. Macro mapping contract

Для macro `m∈[0,1]` и каждого target определены `from`, `to`, `curve`, `unit`, `smoothingMs`. `linear`: `from + m*(to-from)`. `log`: exponential interpolation для строго положительных значений. `easeIn`: `t=m²`; `easeOut`: `t=1-(1-m)²`; `stepped`: enum target переключается по заранее заданным порогам с hysteresis или коротким crossfade; `integer`: округлить до ближайшего допустимого целого. Затем интерполяция from→to. Инверсный диапазон допустим. Отсутствие назначения не допускается: каждый macro меняет минимум один активный target. Несколько mappings могут влиять на один параметр, но их композиция задаётся точно: каждый mapping вычисляет `mapped(m)`; относительно preset `initialMacroValue` считается normalized delta `(mapped(m)-mapped(initialMacroValue))/(parameterMax-parameterMin)`. Складываются все deltas и добавляются к preset base parameter, затем выполняется clamp. Discrete enum targets не суммируются: для одного preset один slot владеет этим target эксклюзивно.

Preset задаёт шесть стартовых значений из утверждённой визуальной exploration. При смене preset новые default values загружаются вместе с chain; React отображает только принятый native snapshot. Macro smoothing 10 ms в общем случае; grain/window/step-параметры применяются к новым grains/окнам по границе события. Все target значения clamp-ятся после композиции. Если смотреть на slot изолированно, Macro=0 означает `from`, Macro=100% — `to`; другие одновременно изменённые slots могут сдвинуть финальное значение через описанную delta-композицию. В стартовой позиции всех макросов итог совпадает с preset base. Ни один mapping не подразумевает случайную генерацию или незаявленный gain.

Макро-назначения далее — **предложение**. Каждая строка представляет ровно один из 60 slots; в колонке targets может быть несколько параметров одного или разных nodes.

| Preset / макрос | Material / старт | Назначение | Targets: 0% → 100% (curve) |
|---|---:|---|---|
| **Pink Meltdown — Heat** | heat / 58% | От мягкого к раскалённому насыщению | TapeSat.driveDb 0→18 dB (easeIn); TapeSat.toneHz 16k→6k Hz (log) |
| Pink Meltdown — Crush | crush / 27% | Цифровая деградация | Bitcrush.bitDepth 24→6 bit (integer); Bitcrush.holdRateHz 24k→6k Hz (log) |
| Pink Meltdown — Grain | grain / 42% | Зернистая текстура | GranularTexture.densityHz 2→20 Hz (easeIn); GranularTexture.grainMs 180→45 ms (log) |
| Pink Meltdown — Motion | motion / 64% | Больше движения и ширины | Modulation.rateHz 0.08→2.5 Hz (log); Modulation.depthMs 0→9 ms (easeIn) |
| Pink Meltdown — Space | space / 36% | Раскрытие хвоста | Space.decaySec 0.4→6 s (log); Space.mix 0.04→0.42 (easeIn) |
| Pink Meltdown — Chaos | chaos / 18% | Плотнее стutter и повторы | StutterGate.rateHz 1→12 Hz (log); StutterGate.gateDepth 0→0.85 (easeIn) |
| **Glass Vocal — Air** | air / 64% | Открытый верх без лишнего drive | Filter.cutoffHz 5k→19k Hz (log); TapeSat.driveDb 0→4 dB (easeIn) |
| Glass Vocal — Shine | prism / 38% | Яркость и лёгкая сатурация | Filter.resonanceQ 0.7→2.5 (easeIn); TapeSat.bias −0.05→0.12 (linear) |
| Glass Vocal — Width | motion / 52% | Стерео-движение | Modulation.depthMs 0→8 ms (easeIn); Modulation.phaseDeg 0→120° (linear) |
| Glass Vocal — Delay | echo / 24% | Ясные вокальные повторы | Delay.timeMs 90→520 ms (log); Delay.feedback 0.08→0.48 (easeIn) |
| Glass Vocal — Texture | grain / 17% | Едва заметная зернистость | GranularTexture.mix 0→0.24 (easeIn); GranularTexture.positionSprayMs 0→70 ms (easeIn) |
| Glass Vocal — Bloom | space / 45% | Диффузный вокальный хвост | Space.decaySec 0.5→5.5 s (log); Space.mix 0.05→0.38 (easeIn) |
| **Dreamsick — Drift** | motion / 40% | Медленное раскачивание | Modulation.rateHz 0.05→0.8 Hz (log); Modulation.depthMs 0→12 ms (easeIn) |
| Dreamsick — Blur | air / 62% | Смягчение атаки и верхов | Filter.cutoffHz 18k→3.5k Hz (log); Filter.mix 0.15→0.8 (easeIn) |
| Dreamsick — Shimmer | prism / 29% | Гранулярная высота и воздух | GranularTexture.pitchSemitones 0→+12 st (easeIn); GranularTexture.mix 0→0.3 (easeIn) |
| Dreamsick — Depth | echo / 54% | От отдельных повторов к глубине | Delay.feedback 0.05→0.55 (easeIn); Delay.mix 0.03→0.32 (easeIn) |
| Dreamsick — Motion | energy / 23% | Медленный фильтровый пульс | Filter.resonanceQ 0.5→4 (easeIn); Modulation.rateHz 0.05→0.45 Hz (log) |
| Dreamsick — Atmosphere | space / 72% | Длинное диффузное пространство | Space.decaySec 1→10 s (log); Space.stereoWidth 0.2→1 (easeOut) |
| **Broken CD — Skip** | energy / 31% | Ритмическое пропускание/повтор | StutterGate.repeatWindowMs 500→60 ms (log); StutterGate.repeatCount 1→8 (linear) |
| Broken CD — Chip | crush / 57% | Снижение битности и частоты hold | Bitcrush.bitDepth 24→4 bit (integer); Bitcrush.holdRateHz 32k→2.5k Hz (log) |
| Broken CD — Stutter | echo / 43% | Частые короткие захваты | StutterGate.rateHz 0.5→16 Hz (log); StutterGate.mix 0→0.75 (easeIn) |
| Broken CD — Swing | chrome / 22% | Сужение и цифровой сдвиг | Modulation.depthMs 0→5 ms (easeIn); Bitcrush.jitter 0→0.55 (easeIn) |
| Broken CD — Smear | space / 33% | Размывание фрагментов | Space.preDelayMs 0→120 ms (easeIn); Space.decaySec 0.25→3 s (log) |
| Broken CD — Scatter | chaos / 68% | Раздвинутые гранулярные зерна | GranularTexture.positionSprayMs 0→220 ms (easeIn); GranularTexture.densityHz 2→24 Hz (easeIn) |
| **Tape Memories — Bias** | film / 51% | Тёплая лента с явной насыщенностью | TapeSat.driveDb 0→14 dB (easeIn); TapeSat.bias −0.15→+0.25 (linear) |
| Tape Memories — Dust | grain / 20% | Потеря верхов без добавления шума | Filter.cutoffHz 18k→5k Hz (log); Bitcrush.bitDepth 24→16 bit (linear) |
| Tape Memories — Wow | motion / 38% | Неспешная модуляция высоты/тембра | Modulation.rateHz 0.05→1.2 Hz (log); Modulation.phaseDeg 0→90° (linear) |
| Tape Memories — Flutter | heat / 14% | Более быстрая лёгкая нестабильность | Modulation.depthMs 0→3 ms (easeIn); Modulation.feedback 0→0.3 (easeIn) |
| Tape Memories — Echo | echo / 44% | Затемняющиеся повторы | Delay.feedback 0.08→0.65 (easeIn); Delay.toneHz 14k→2.2k Hz (log) |
| Tape Memories — Wear | crush / 30% | Изношенность и узкая полоса | Bitcrush.holdRateHz 30k→7k Hz (log); Bitcrush.mix 0→0.65 (easeIn) |
| **Liquid Motion — Shape** | prism / 36% | Резонансный фокус | Filter.cutoffHz 500→12k Hz (log); Filter.resonanceQ 0.7→7 (easeIn) |
| Liquid Motion — Pulse | energy / 58% | Более частый открывающийся фильтр | Modulation.rateHz 0.15→5 Hz (log); Modulation.depthMs 0→6 ms (easeIn) |
| Liquid Motion — Phase | echo / 46% | Глубина chorus/flanger | Modulation.depthMs 0→14 ms (easeIn); Modulation.feedback 0→0.55 (easeIn) |
| Liquid Motion — Flow | motion / 63% | Непрерывное стерео-движение | Modulation.rateHz 0.08→3 Hz (log); Modulation.phaseDeg 0→180° (linear) |
| Liquid Motion — Width | chrome / 33% | Стерео-ширина wet component | Modulation.phaseDeg 0→150° (linear); Space.stereoWidth 0→1 (easeOut) |
| Liquid Motion — Focus | air / 47% | Сужение спектра к ясному центру | Filter.cutoffHz 20k→2.5k Hz (log); Filter.mix 0.2→1 (easeIn) |
| **Chrome Tears — Chrome** | chrome / 74% | Металлическое отражение | Modulation.mode chorus→flanger (stepped); Modulation.feedback 0→0.68 (easeIn) |
| Chrome Tears — Bend | motion / 32% | Нестабильность высоты через delay modulation | Modulation.rateHz 0.05→1.4 Hz (log); Modulation.depthMs 0→12 ms (easeIn) |
| Chrome Tears — Gleam | prism / 56% | Блестящий верх | Filter.cutoffHz 4k→20k Hz (log); TapeSat.driveDb 0→5 dB (easeIn) |
| Chrome Tears — Tears | air / 46% | Широкий modulated echo | Delay.timeMs 80→440 ms (log); Delay.mix 0.02→0.4 (easeIn) |
| Chrome Tears — Rattle | grain / 23% | Стеклянный granular edge | GranularTexture.grainMs 220→30 ms (log); GranularTexture.densityHz 2→18 Hz (easeIn) |
| Chrome Tears — Mirror | echo / 61% | Длинный отражённый tail | Space.preDelayMs 0→160 ms (easeIn); Space.mix 0.05→0.46 (easeIn) |
| **Infinite Space — Horizon** | space / 78% | Размер и длинный хвост | Space.size 0.5→2 (easeIn); Space.decaySec 1→12 s (log) |
| Infinite Space — Mist | air / 54% | Рассеивание и затемнение | Space.dampingHz 16k→2k Hz (log); Space.mix 0.08→0.5 (easeIn) |
| Infinite Space — Freeze | prism / 37% | От обычных grains к зависающей текстуре | GranularTexture.densityHz 2→28 Hz (easeIn); GranularTexture.grainMs 80→250 ms (log) |
| Infinite Space — Distance | echo / 62% | Предзадержка дальнего отражения | Space.preDelayMs 0→200 ms (easeIn); Delay.timeMs 180→1200 ms (log) |
| Infinite Space — Gravity | chrome / 29% | Низкий тёмный спектр | Filter.cutoffHz 18k→800 Hz (log); Space.dampingHz 18k→1.5k Hz (log) |
| Infinite Space — Stars | grain / 48% | Редкие мелкие зерна в хвосте | GranularTexture.densityHz 2→14 Hz (easeIn); GranularTexture.positionSprayMs 0→250 ms (easeIn) |
| **Digital Heartbeat — Heart** | energy / 71% | Глубина ритмического gate | StutterGate.gateDepth 0→1 (easeIn); StutterGate.duty 0.8→0.2 (easeOut) |
| Digital Heartbeat — Clock | crush / 56% | Скорость повторения и digital hold | StutterGate.rateHz 1→18 Hz (log); Bitcrush.holdRateHz 24k→4k Hz (log) |
| Digital Heartbeat — Snap | heat / 44% | Быстрый transient через drive | TapeSat.driveDb 0→10 dB (easeIn); Filter.cutoffHz 5k→16k Hz (log) |
| Digital Heartbeat — Steps | echo / 27% | Смена размера повторяемого окна | StutterGate.repeatWindowMs 700→50 ms (log); StutterGate.repeatCount 1→6 (integer) |
| Digital Heartbeat — Glitch | chaos / 19% | Глубина и интенсивность прерывания | StutterGate.gateDepth 0→0.75 (easeIn); Bitcrush.jitter 0→0.65 (easeIn) |
| Digital Heartbeat — Push | motion / 63% | Подвижные повторы | Modulation.rateHz 0.08→4 Hz (log); Delay.feedback 0.05→0.72 (easeIn) |
| **Angel.exe — Halo** | air / 72% | Гранулярный ореол | GranularTexture.mix 0→0.45 (easeIn); GranularTexture.stereoSpread 0→1 (easeOut) |
| Angel.exe — Grace | prism / 52% | Светлый верх без жёсткой сатурации | Filter.cutoffHz 6k→20k Hz (log); Space.dampingHz 4k→18k Hz (log) |
| Angel.exe — Error | crush / 37% | От лёгкого цифрового sheen к деградации | Bitcrush.bitDepth 24→5 bit (integer); Bitcrush.holdRateHz 30k→3k Hz (log) |
| Angel.exe — Flicker | energy / 18% | Прерывистость и ритмический акцент | StutterGate.rateHz 0.5→14 Hz (log); StutterGate.gateDepth 0→0.9 (easeIn) |
| Angel.exe — Stain | film / 28% | Тёплая неравномерная окраска | TapeSat.bias −0.2→+0.35 (linear); TapeSat.driveDb 0→12 dB (easeIn) |
| Angel.exe — Ascend | space / 63% | Светящийся большой хвост | Space.decaySec 0.4→9 s (log); Space.mix 0.04→0.48 (easeIn) |

### Начальные FX chains и base parameters десяти presets

В этих таблицах перечислены только параметры, изменяющие нейтральное значение node; неуказанные параметры используют defaults раздела 3. Порядок в строке — реальный execution order. Полный macro map приведён выше. Модуляция LFO как отдельный global source не используется.

| Preset | Предлагаемая chain и стартовые параметры | Отличие характера |
|---|---|---|
| **Pink Meltdown** | `TapeSat(drive=8 dB, tone=12 kHz)` → `Bitcrush(bits=16, hold=18 kHz)` → `GranularTexture(grain=90 ms, density=8 Hz, mix=.12)` → `Modulation(chorus, rate=.3 Hz, depth=5 ms, mix=.08)` → `Space(decay=1.8 s, mix=.14)` → `Delay(time=280 ms, feedback=.18, mix=.08)` → `StutterGate(rate=2 Hz, depth=.08, mix=.05)` | Насыщение и разрушение транзиентов с умеренной фактурой и короткими повторениями. |
| **Glass Vocal** | `Filter(LP, 17 kHz, Q=.7)` → `TapeSat(drive=1 dB, tone=18 kHz)` → `Modulation(chorus, rate=.18 Hz, depth=4 ms, mix=.12)` → `GranularTexture(grain=180 ms, density=3 Hz, mix=.03)` → `Delay(time=340 ms, feedback=.22, mix=.15)` → `Space(decay=2.6 s, predelay=28 ms, mix=.18)` | Ясная центральная атака, боковое движение и разнесённые вокальные хвосты. |
| **Dreamsick** | `Filter(LP, 11 kHz, Q=.8)` → `Modulation(chorus, rate=.12 Hz, depth=8 ms, mix=.22)` → `GranularTexture(grain=150 ms, density=5 Hz, pitch=+3 st, mix=.16)` → `Delay(time=420 ms, feedback=.2, mix=.08)` → `Space(decay=6 s, damping=6 kHz, mix=.28)` | Медленный дрейф и длинная мягкая гранулярная атмосфера. |
| **Angel.exe** | `Bitcrush(bits=18, hold=32 kHz, mix=.16)` → `Filter(LP, 19 kHz, Q=.7)` → `TapeSat(drive=3 dB, bias=.08)` → `StutterGate(rate=1.2 Hz, depth=.04, mix=.03)` → `GranularTexture(grain=55 ms, density=12 Hz, spread=.6, mix=.12)` → `Space(decay=3.5 s, damping=10 kHz, mix=.2)` | Светлая основа с контролируемой цифровой трещиной, отдельно от Broken CD. |
| **Broken CD** | `StutterGate(rate=5 Hz, window=180 ms, count=3, depth=.55, mix=.35)` → `Bitcrush(bits=8, hold=8 kHz, mix=.65)` → `Modulation(flanger, rate=.7 Hz, depth=2 ms, mix=.12)` → `Filter(LP, 9 kHz, Q=1.2)` → `GranularTexture(grain=45 ms, density=18 Hz, spray=100 ms, mix=.08)` → `Space(decay=.7 s, mix=.08)` → `Delay(time=120 ms, feedback=.32, mix=.2)` | Явная gate/repeat структура и узкая цифровая деградация. |
| **Liquid Motion** | `Filter(LP, 14 kHz, Q=1.1)` → `Modulation(chorus, rate=.35 Hz, depth=7 ms, phase=120°, mix=.3)` → `Delay(time=220 ms, feedback=.24, width=.7, mix=.12)` → `Space(decay=1.5 s, width=.8, mix=.12)` | Ритмичное стерео-движение без длинного ambient tail. |
| **Chrome Tears** | `TapeSat(drive=4 dB, bias=.1, tone=18 kHz)` → `Filter(LP, 20 kHz, Q=.7)` → `Modulation(flanger, rate=.22 Hz, depth=5 ms, feedback=.42, mix=.28)` → `GranularTexture(grain=140 ms, density=3 Hz, mix=.02)` → `Delay(time=410 ms, feedback=.2, pingPong, mix=.16)` → `Space(decay=2.2 s, predelay=45 ms, mix=.16)` | Узкая металлическая comb texture и яркие, но разреженные отражения. |
| **Digital Heartbeat** | `Filter(LP, 16 kHz, Q=1.4)` → `TapeSat(drive=2 dB, tone=18 kHz)` → `Modulation(chorus, rate=.5 Hz, depth=1 ms, mix=.04)` → `StutterGate(rate=4 Hz, duty=.45, window=125 ms, count=4, depth=.72, mix=.5)` → `Bitcrush(bits=12, hold=12 kHz, mix=.25)` → `Delay(time=250 ms, feedback=.38, mix=.2)` | Чёткая gate пульсация с повтором в ритмической сетке без BPM lock. |
| **Tape Memories** | `TapeSat(drive=6 dB, bias=.12, tone=9.5 kHz)` → `Modulation(chorus, rate=.32 Hz, depth=2.2 ms, mix=.14)` → `Filter(LP, 12 kHz, Q=.7)` → `Bitcrush(bits=20, hold=30 kHz, mix=.04)` → `Delay(time=310 ms, feedback=.3, tone=5 kHz, mix=.18)` | Сатурация, лёгкое wow-like движение и темнеющие повторы. |
| **Infinite Space** | `Filter(LP, 12 kHz, Q=.7)` → `GranularTexture(grain=210 ms, density=7 Hz, spray=160 ms, mix=.2)` → `Delay(time=740 ms, feedback=.35, mix=.24)` → `Space(decay=10 s, damping=4 kHz, predelay=80 ms, mix=.36)` | Длинная тёмная глубина с крупными, разнесёнными зернами. |

### Предлагаемые initial macro values

Сохранить значения из exploration, интерпретируя их как initial normalized values, а не доказанные оптимумы: Pink Meltdown `[58,27,42,64,36,18]`; Glass Vocal `[64,38,52,24,17,45]`; Dreamsick `[40,62,29,54,23,72]`; Broken CD `[31,57,43,22,33,68]`; Tape Memories `[51,20,38,14,44,30]`; Liquid Motion `[36,58,46,63,33,47]`; Chrome Tears `[74,32,56,46,23,61]`; Infinite Space `[78,54,37,62,29,48]`; Digital Heartbeat `[71,56,44,27,19,63]`; Angel.exe `[72,52,37,18,28,63]`. Индексы идут в порядке шести macro rows соответствующего preset.

## 5. Per-slice и global FX

- Global chain одна на текущий экземпляр плагина и обрабатывает смешанный выход всех voices. Это единственный путь для Space, Delay и GranularTexture в v1, ограничивающий хвостовые буферы и CPU.
- Per-slice FX settings хранятся в `SliceParameters`-совместимой отдельной immutable структуре с версией/revision, не в самом transient analysis. SliceVoice использует настройки своего slice, но runtime buffers принадлежат ограниченному пулу активных voices.
- Per-slice допустимы только Filter, TapeSat, Modulation, Bitcrush и StutterGate. Поддержка типа определяется registry capability, не UI. Per-slice chain: максимум 4 узла; одновременно до 16 voices — максимум 64 node instances. Надо измерять CPU при worst case; в Basic v1 per-slice insert должен быть пуст, кроме если конкретный factory preset явно прошёл polyphony budget.
- Нет отдельного FX instance на каждый slice в загруженном kit. Неактивный slice не занимает runtime audio state; его валидированные параметры становятся частью slice snapshot.
- Basic preset macros управляют только global nodes. Advanced может управлять глобальной chain и выбранными per-slice insert parameters; переключение Basic/Advanced не меняет Slice Plan и не сбрасывает FX state.
- Фейд/kill voice должен освобождать per-voice node state только в аудио-безопасном заранее выделенном pool; UI и worker не меняют память активного voice.

## 6. Визуальный контракт UI-2.4D

Не перерисовывать направление с нуля. Восстановить production-компонент на основе `web-ui/shared/rotary/RotaryArtwork.tsx`, `useRotaryDrag.ts`, `MacroDial.tsx`, `data.ts` и утверждённых screenshots:

- шесть разных organic silhouettes и 12 исходных материалов (`air`, `heat`, `crush`, `grain`, `motion`, `space`, `chaos`, `prism`, `echo`, `chrome`, `energy`, `film`);
- выразительный слойный relief, contact shadows, индивидуальная текстура, гравировка, copper ticks/marker и value-reactive material;
- pointer capture, fine drag, velocity response как согласованное ускорение/чувствительность жеста, double click reset только если это подтвердит production usability;
- slider semantics, keyboard arrows/PageUp/PageDown/Home/End, читаемые value/unit и mapping hint;
- reduced-motion режим выключает/сокращает directional transition, но не убирает текстовую/геометрическую индикацию значения;
- preset сменяет label, hint, material и accepted value после native ACK; визуальное состояние никогда не является DSP source of truth;
- Basic показывает имя sample/preparation, preset browser, ровно шесть MacroDial и playable chops; без waveform boundary handles/editor. Advanced показывает независимый ручной Slice Plan и подробные FX controls.

Существующий `RotaryControl.tsx` можно переиспользовать как основу доступности/жестов, не как визуальную замену. Макросы получают slot index и binding из native snapshot; не копировать значения/назначения в demo-only React data.

## 7. Host automation и сохранение

Рекомендуемый контракт: `fx_preset` — стабильный APVTS choice index с сохранённым string ID/schemaVersion; `fx_macro_1…fx_macro_6` — шесть host-automatable normalized APVTS parameters. Изменение preset применяет preset default values атомарно и публикует новый mapping snapshot; после этого DAW automation может менять slots. Автоматизация macro остаётся назначенной тому же slot, хотя label/targets меняются в зависимости от preset.

Плагин state сохраняет FX schema, chain topology, parameter overrides, выбранный preset, шесть значений, per-slice overrides и старые `fx_tone/drive/echo/blend`. Восстановление сначала валидирует и подготавливает полное состояние; ошибка оставляет прежнюю chain и явно сообщает UI. Нельзя сериализовать указатели, DSP buffers или временные worker objects.

Существующие параметры и slice parameters имеют стабильные host/state IDs. Любое удаление/переименование требует versioned migration, теста открытия старого состояния и automation regression. Preset apply и parameter automation должны отправлять корректный host notification; сообщения в WebView не являются частью аудиопотока.

## 8. Realtime, latency и CPU gates

1. `processBlock()` и voice render не используют `new/delete`, `vector` growth, JSON parsing, files, logging, WebView, blocking mutex или ожидание worker.
2. Все буферы, oversamplers, delay/history rings, grain windows, node instances и per-voice states создаются при `prepare()`/worker подготовке с ограниченными capacities.
3. Audio thread получает immutable graph revision. Точные значения macro targets поступают через bounded lock-free queue или atomic block snapshots; smoothing state audio-owned.
4. Когда очередь управления переполнена, сохраняется последнее значение на каждый parameter (coalescing); command ACK сообщает accepted/rejected, а не блокирует аудиопоток.
5. Граф chain валидируется до публикации. Плохой node, неизвестный параметр, пределы oversampling/voices или превышение budget отвергают новый preset целиком, не частично.
6. Retirement использует фиксированный capacity mechanism и освобождение на control/worker thread. Повторные preset switches тестируются без накопления retired graphs и без audio-thread deletion.
7. Oversampling и другие latency-creating nodes сообщают chain latency. Dry paths компенсируются внутри node/graph, host latency обновляется только по контракту конкретного plugin host; переключение preset не вызывает неожиданный timing jump. Для длиннейшего хвоста plugin объявляет корректный tail через `getTailLengthSeconds()`; v1 upper bound Space — 12 s.
8. CPU gate: профилировать preset с наибольшей стоимостью при 16 voices + 8 global nodes, особенно GranularTexture + Space + oversampled TapeSat. V1 отклоняет конфигурацию, превышающую установленный измерением node/polyphony budget; UI показывает причину. Числовой лимит CPU утвердить после benchmark на минимальной поддерживаемой машине, не назначать произвольный процент.

## 9. Проверка контракта перед реализацией

- Попрослушивать dry, каждую module family, порядок node pairwise и все десять preset starts; сверять целевые звуковые описания, не только параметры.
- Подтвердить понятность шести macro labels и исходных материал/значений; таблица 60 mappings — предложенная реализация концепций, не автоматический user approval.
- Утвердить master volume position и сохранение старых automation clips до migration code.
- Проверить effect ranges и transitions на импульсе, тоне, шуме, vocal phrase, drum loop, melodic loop и one-shot; измерить peaks, tail, latency и CPU.
- Отдельно решить, нужны ли per-slice effects в первой поставке; рекомендуемая v1 ограничивает их пятью дешёвыми узлами и оставляет Basic per-slice chain пустым.

## 10. Проверяемые этапы реализации

1. **FX-1 — Contract fixtures and registry.** Зафиксировать schema, stable IDs, defaults, capabilities, validation/errors и legacy state migration tests. Пока не подключать UI. Gate: unknown nodes/params, duplicates, NaN/Inf, invalid scope и schema rejection.
2. **FX-2 — Stateless/low-state core.** Реализовать Filter, Bitcrush, TapeSat; deterministic offline render, mono/stereo, parameter ramps, level/alias and null tests. Отдельно измерить oversampling latency.
3. **FX-3 — Time/stateful global nodes.** Delay, Space, Modulation, StutterGate, GranularTexture; bounded state, reset/tail semantics, no callback allocations, stress on state retirement.
4. **FX-4 — Chain snapshots and per-slice scope.** Ordered global graph, per-voice allowlist/pool, atomic apply, switching/crossfade/tails, MIDI voices unaffected by slice plan mode. Validate at full polyphony.
5. **FX-5 — Preset catalog, mappings and automation.** Implement ten definitions, 60 proposed mapping rows and initial values, versioned state and host macro parameters. Test endpoints, curves, shared targets, preset ACK, save/reopen, host automation, legacy parameter IDs.
6. **FX-6 — Organic MacroDial production integration.** Reuse approved art assets and behavior, connect only to native accepted macro snapshots, render reduced-motion/keyboard/accessibility and WebView sizing on macOS/Windows.
7. **FX-7 — Musical, DAW and release gate.** Blind level-matched sound review of each preset and macro extremes; Standalone/VST3 host tests; CPU/latency/automation/state restoration; Windows Actions; no release claim until user accepts Basic visual/audio behavior and real host pass.

FX system is not restored by this specification alone. Each gate needs implementation, automated regression and real sound/host verification.
