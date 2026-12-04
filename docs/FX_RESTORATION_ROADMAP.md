# Creative Sampler — FX Restoration Roadmap

План реализации новой production FX-подсистемы по утверждённому контракту [FX_DSP_CONTRACT.md](FX_DSP_CONTRACT.md). Спецификация и этапы не означают, что FX уже реализованы или прошли прослушивание.

## Текущее состояние

- Production runtime: `legacy-basic` обслуживает прежние APVTS Tone/Drive/Echo/Blend; immutable global chains исполняют зарегистрированные DSP modules, а slice scope доступен только для Filter, Bitcrush, Modulation и StutterGate. FX-5 добавляет десять factory definitions, шесть host-automatable macro slots и worker-prepared preset changes. FX-6 подключил production preset browser и Organic MacroDial к native state/runtime; проверка в DAW относится к FX-7.
- Basic/Advanced: независимые Slice Plan модели добавлены в текущую незакоммиченную рабочую копию, но ещё требуют Windows CI и пользовательской проверки в DAW.
- UI: FX-6 подключил shared Organic Depth artwork и preset-specific MacroDial к factory FX-5 в production Basic; проверка в реальном VST3 host остаётся FX-7.
- FX-7.2 implementation status: рабочая копия добавляет independent playback revision domains, additive polyphonic voice mixing, per-trigger/channel Note Off, factory bypass `Initial`, Basic Slice Keyboard и Gate-default voice Envelope. Локальные Release builds, FX/playback tests, полный CTest и Web UI checks прошли после этих изменений. Windows Actions и FL Studio не запускались: изменения остаются незакоммиченными, а прежний RC не содержит их. FX-7 и C.24 остаются открытыми. Фактические причины, ограничения и ручные проверки: [FX-7.2 report](FX7_2_FL_FEEDBACK_FIXES.md) и [FX-7 acceptance checklist](FX7_RELEASE_DAW_ACCEPTANCE.md).
- Нельзя удалять или переписывать текущие dirty changes Auto Slicing и Basic/Advanced state.

## Очерёдность

### FX-0 — Утверждение контракта и sound targets

Проверить таблицу модулей, chain order, 60 macro assignments, host automation, latency и переход старых проектов. Подтвердить прослушиванием хотя бы стартовые значения и крайние положения каждого macro. Если mappings требуют правок, сделать их здесь до кода.

**Выход:** согласованный DSP contract и frozen render fixtures. Никаких UI обещаний о неготовых функциях.

### FX-1 — Schema, registry и migration

Сделать типизированные definitions, registry capabilities, node IDs, scope validation, ranges, serialization/migration для старого `fx_*` состояния и отказ без изменения активной цепи.

**Проверки:** валидные/невалидные presets, schema versions, duplicate/missing node IDs, NaN/Inf, unsupported scope, opening old state, сохранность host IDs.

**Реализация в текущей рабочей копии:** control/state-thread registry содержит восемь типов с проверенными DSP processors и compatibility type `legacy-basic`; capabilities отдельно указывают global и slice runtime. Старое состояние без schema мигрирует в `legacy-basic`, существующие APVTS IDs не менялись. Некорректные и неисполняемые конфигурации отклоняются до публикации. Factory presets, макросы и новый UI этим шагом не добавлены.

### FX-2 — Основные лёгкие эффекты

Реализовать Filter, Bitcrush и TapeSat; добавить детерминированные offline renders и measured latency/alias/CPU baseline. Сначала подключить к Offline Runner, не менять UI.

**Проверки:** mono/stereo, neutral mix, bypass, param ramps, clipping/headroom, oversampling latency и порядок chain.

**Реализация в текущей рабочей копии:** Filter (TPT SVF), Bitcrush (quantization/sample hold) и TapeSat (2x FIR oversampling, 15-frame latency) добавлены с DSP tests. С FX-4 они доступны активному global runtime; только Filter и Bitcrush из этих трёх допускаются per-slice. `FxModuleTests` проверяет спектр/квантование/нелинейность, mono/stereo, silence, экстремумы, sample-rate/block-size и reset. Отдельных музыкальных renders и измерения aliasing на музыкальном материале нет; это не является заявлением о музыкальной пригодности.

### FX-3 — Stateful modules

Реализовать Delay, Space, Modulation и StutterGate, затем GranularTexture с жёстким grain bound. Подготовка памяти выполняется вне audio thread; узлы хранят state независимо для каждого instance.

**Проверки:** tail, feedback stability, rapid parameter changes, preset-switch transitions, CPU при крайних настройках, отсутствие callback allocation/lock.

**Реализация в текущей рабочей копии:** на этапе FX-3 были добавлены самостоятельные offline processors для Delay, Space, Modulation, StutterGate и GranularTexture. Их интеграция в global runtime выполнена на FX-4; это историческое описание FX-3, а не текущий runtime status. `legacy-basic`, существующие APVTS IDs, Basic/Advanced Slice Plans, UI и playback не менялись в рамках FX-3.

- Delay: стерео-кольцевой буфер до 2 секунд на канал, feedback/tone/width/mix smoothing, cross-feedback/ping-pong режим и 30 ms crossfade при смене delay tap; дополнительной алгоритмической задержки нет.
- Space: predelay до 200 ms, восемь коротких FDN линий с нормализованным Hadamard feedback, damping, allpass diffuser, size/decay/width/mix; алгоритмическая задержка не добавляется. Feedback gain вычисляется по decay и сглаживается.
- Modulation: chorus/flanger с cubic fractional-delay чтением, стереофазой, ограниченным feedback и сглаженным переходом режима; задержка пути не добавляется. Максимальный буфер учитывает базовые 6 ms плюс глубину до 15 ms.
- StutterGate: gate и повтор захваченного окна без BPM sync, с буфером до 1 секунды на канал и сглаживанием rate/duty/window/count/depth/mix.
- GranularTexture: предвыделенная история PCM, максимум 8 Hann-grains на канал, детерминированный scheduler/seed, density/grain/spray/pitch/spread/mix. История рассчитана на максимальное сочетание 250 ms grain, +12 semitones и 250 ms spray.

Память кольцевых буферов выделяется в `prepare()`, DSP `process()` использует фиксированное состояние и не вызывает файловый ввод-вывод или блокирующие mutex. Тестовый allocation guard не обнаружил C++ heap allocations в повторных callback-вызовах, включая переключение крайних значений параметров. Тесты проверяют обработку моно/стерео, частоты 44.1/48/96 kHz, блоки 32/64/256, детерминированность после reset и разбиение потока на блоки.

Локальный offline CPU baseline в Release, стерео, 48 kHz, block 64, на максимальных значениях параметров в этой сборке: Delay 0.028%, Space 0.173%, Modulation 0.119%, StutterGate 0.026%, GranularTexture 0.178% от времени аудио для одного экземпляра каждого процессора. Это ориентировочное измерение одной машины и одного узла; оно не является бюджетом продукта и не заменяет тест нескольких узлов, 16 voices, chain runtime, минимальной поддерживаемой машины или аудио-хоста. Автоматические стресс-прогоны подтверждают конечность сигнала при смене крайних настроек, но не заменяют измерение блокировок системным профилировщиком.

Проверено: `FxModuleTests`, schema/runtime capability tests и полный CTest. Stateful tests покрывают impulse/tail, максимальный feedback Space на длительном прогоне, быстро меняющиеся параметры, mono/stereo, reset и split blocks. Отдельно измерен single-instance CPU при максимальных параметрах. Release VST3 и Standalone собраны; полный Python validation suite прошёл. Вызов `process()` не использует mutex или динамические контейнерные операции; allocation guard подтвердил ноль C++ heap allocations в проверенных callback loops. Это не системное профилирование блокировок и не тест под нагрузкой плагин-хоста.

Preset-level transitions намеренно не проверялись: preset catalog и смена целого chain относятся к FX-5/FX-4 и ещё не существуют. Внутреннее переключение Chorus/Flanger у Modulation сглаживается и проверяется DSP-тестом. Музыкальное прослушивание и DAW-проверка новых модулей не выполнялись.

FX-3 добавил offline processors; их global runtime integration описана ниже в статусе FX-4. Пользовательская цепочка и UI пока не предоставляют пресеты или новые controls.

### FX-4 — Immutable chain runtime

Добавить preallocated global graph и ограниченный per-voice FX pool; подготовить graph в worker, публиковать atomic snapshot на block boundary, освобождать retired graph вне callback. Не затрагивать существующий `SlicePlaybackSnapshot` ownership contract без интеграционных тестов.

**Проверки:** repeated preset swaps, max polyphony, stale revisions, no partial apply, old-tail policy, CPU budget и отсутствие audio-thread destruction.

**Реализация в текущей рабочей копии завершена по объёму FX-4:** global `FxChainRuntime` и bounded per-voice pool подключены к production playback. Global graph сохраняет `legacy-basic`, поддерживает до восьми узлов, 30 ms equal-power crossfade, суммарную компенсацию объявленной latency и существующий `SpscPointerQueue`. Per-voice pool готовится вместе с `SlicePlaybackSnapshot`, ограничен 16 голосами × 4 узлами; каждый голос имеет независимые DSP instances и заранее выделенный stereo workspace. Filter, Bitcrush, Modulation и StutterGate допущены к slice scope. TapeSat остаётся global-only из-за его latency 15 PCM frames; Delay, Space и GranularTexture — global-only из-за стоимости и хвостового состояния. Global FX обрабатывается post-mix, slice FX — в voice path до суммирования.

Snapshot revision включает отдельную FX revision; новые voices получают новую цепь, активные завершаются со старой. Существующее удержание snapshot при active voices и SPSC retirement используется без освобождения DSP в callback; при заполненной очереди публикация задерживается. Callback allocation hook подтвердил 0 allocations на сценарии 16 голосов/4 nodes. Release tests, CTest, VST3/Standalone и Python results — в `docs/FX4_IMMUTABLE_CHAIN_RUNTIME.md`.

**Ограничения:** slice-scoped эффекты поддерживают только нулевую latency; подготовка нового slice pool через текущий внутренний API выполняется на message/control thread и не должна вызываться из audio callback. Factory global preset chains из FX-5 подготавливаются на worker; подготовку будущих user-facing slice-scoped изменений всё ещё нужно переносить на worker с повторной проверкой sample/plan/FX revision. CPU требуется измерить на минимально поддерживаемом устройстве. DAW-проверка изменения host latency остаётся отдельной проверкой FX-7.

### FX-5 — Factory presets и macro runtime

Загрузить 10 factory definitions и 60 предложенных mappings. Добавить стабильные APVTS slots `fx_macro_1…6` и preset choice, динамический label/hint snapshot, ValueTree persistence и обратную совместимость текущих FX parameter IDs.

**Проверки:** macro endpoints/curves, preset-specific assignments, all node targets exist, host automation, save/reopen, preset change during playback, legacy sessions.

**Реализация в текущей рабочей копии завершена по объёму FX-5:** добавлены десять исполняемых factory chains из DSP-контракта и ровно 60 mapping rows. Stable APVTS IDs `fx_preset` и `fx_macro_1…6` добавлены; прежние `fx_tone`, `fx_drive`, `fx_echo`, `fx_blend` сохранены, а preset choice включает отдельный `Legacy Basic` compatibility slot. Macro target resolution проверяет реальные node/parameter targets и ranges; runtime хранит не более 12 фиксированных bindings на цепь и вычисляет preset-relative deltas, clamping и integer steps без callback allocations. Macro значения читаются как атомарные APVTS значения в audio callback и реально меняют аудиовыход. Новые global chains подготавливаются через async worker, принимаются только после публикации immutable snapshot, а runtime делает штатный preset transition. Native snapshot выдаёт активные preset label/hints, revision, pending и error. `FX_FACTORY_STATE` с versioned preset ID и chain сериализуется отдельно; существующий `FX_ENGINE_STATE` остаётся legacy mirror. State без factory tree мигрирует в `legacy-basic-v0`.

FX-5 тесты покрывают 10 цепей/60 targets, разрешение реальных параметров, стартовые значения, endpoints и кривые, integer/discrete quantization, versioned ValueTree round-trip, различие звукового выхода при macro automation, замену preset chain во время потока и 0 callback allocations в проверяемых runtime циклах. Реальный VST3-host automation/state recall и музыкальное прослушивание factory catalog остаются частью FX-7; ни один пресет не объявляется музыкально подтверждённым. UI, MacroDial и preset browser не добавлены — это FX-6.

### FX-6 — Organic MacroDial production UI

Перенести approved artwork/material archetypes и interaction semantics из `web-ui/exploration/basic-mode/`. UI остаётся presentation layer; отображает только native-accepted values и назначение текущего preset. Сохранить Basic auto chops и Advanced independent manual plan.

**Проверки:** pointer capture, velocity/fine drag, keyboard, reduced motion, accessibility, pending/error, preset browsing и WebView layout на 620/900/1440 px.

**Реализация в текущей рабочей копии:** `OrganicMacroDial` переиспользует shared UI-2.4D `RotaryArtwork`, `SurfaceInlay`, drag и material-motion primitives в production Basic. Он показывает шесть native FX-5 macro slots, target pairs и активный preset; browser показывает все десять catalog entries. Typed JUCE bridge меняет `fx_macro_1…6` и `fx_preset`, а snapshot/events возвращают принятые значения, mappings и pending/error. Legacy Basic state показывает явное сообщение до выбора factory preset; Advanced controls и обе Slice Plan модели не менялись. Keyboard controls, fine drag, Enter/double-click reset и reduced motion сохранены.

Production VST3 host automation/state recall, быстрые переключения в DAW, layout QA в загруженном WebView на трёх размерах и музыкальное прослушивание ещё не подтверждены. See [FX-6 report](FX6_ORGANIC_MACRODIAL_PRODUCTION_UI.md); эти проверки входят в FX-7 acceptance.

### FX-7 — Release / DAW acceptance

Профилировать и прослушать весь preset catalog. Проверить Windows и macOS VST3, Standalone, state/automation, MIDI, цепи и transitions в реальных хостах. Отдельно выполнить пользовательскую проверку Basic visual concept и sound.

**Gate:** не включать Experimental FX controls или объявлять восстановление завершённым до подтверждённых аудиорезультатов, тестов и DAW проверки.

**FX-7.2 feedback fixes (local working copy):** исправлены сравнение независимых Basic/Advanced playback revisions и ослабление каждого голоса при layering. Добавлен отдельный dry bypass factory choice `Initial`, а intensity macro targets для mix/feedback доведены до точного нуля. Basic получил Slice Keyboard и независимый Gate-default voice envelope. Эти изменения прошли локальный macOS CTest/UI/build набор, но пока не собраны Windows CI и не проверены в FL Studio. Layered full-scale headroom, Note Off вместе с живыми FX tails, host automation/state recall новых параметров и реальный WebView layout остаются ручной acceptance-проверкой. См. [FX-7.2 report](FX7_2_FL_FEEDBACK_FIXES.md).

## Не входит в первую поставку

- Пользовательские загружаемые эффекты, plug-in hosting, пользовательские presets и cloud library.
- XY Macro, независимые/Custom LFO, arbitrary modulation graph. Архитектура оставляет расширение, но не показывает эти источники как активные до отдельного этапа.
- BPM-synced delay/stutter; это не должно менять отдельную функцию Sync with BPM.
- Per-slice Reverb, Delay и GranularTexture; стоимость и хвосты требуют отдельного design review.

## Изменения рабочего дерева

Этот roadmap не коммитится на данном этапе. Существующие незакоммиченные изменения Basic/Advanced и Auto Slicing должны сохраниться отдельно от будущей FX-реализации.
