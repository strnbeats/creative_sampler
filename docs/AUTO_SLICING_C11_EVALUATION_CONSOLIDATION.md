# C.11 — Human Evaluation Consolidation & Algorithm Decision

Сводка сгенерирована из локальных ignored results. Она не включает локальные абсолютные пути, audio или PCM. Пользовательские CSV не изменяются.

## Источники и полнота

- Primary: 15 строк, 15 файлов с оценками; 150 заполненных числовых полей и 30 verdict. Curation status `accepted` хранится отдельно и означает пригодность исходников для тестирования.
- Reserve C.7 authoritative `runner-primary/human_review.csv`: 29 строк; 8 файлов с verdict, 3 только с комментариями, 18 без review data. `review_status=unreviewed` в этих строках не трактуется как отрицательная оценка.
- C.10 decisions: 3 уникальных сравнений; пары A=baseline, B=sensitivity 0.75. Не являются абсолютными verdict.
- Curation CSV: 59 строк; 15 primary-источников помечены `accepted` как пригодные материалы, не как оценка slicing.
- В C.9 local `summary.csv` есть подробный sensitivity 0.75 replay для 16 ID, 88 baseline и 105 экспериментальных slices по этим строкам. Более ранняя C.9 документация также фиксирует отдельный aggregate replay 44 файлов: 296→346; он приводится как ранее сохранённый результат, отдельно от 16-ID detailed export.
- Пустые `runner/human_review.csv`, reproduction copies, `wav-regression` и format smoke review sheets исключены как шаблоны/копии без пользовательских algorithm verdict.
- C.10 IDs проверены на известные sample IDs; duplicate comparison IDs, unknown IDs и invalid choice не обнаружены (при нарушении скрипт завершится ошибкой).

## Primary: человеческие результаты Transient / Hybrid

| Категория | Стратегия | Accept | Needs Improvement | Reject | Средние оценки Boundary / Attack / Tail / Usability / Overall |
|---|---|---:|---:|---:|---|
| Drums | Transient | 5 | 0 | 0 | 5.00 (n=5) / 5.00 (n=5) / 4.80 (n=5) / 4.80 (n=5) / 5.00 (n=5) |
| Drums | Hybrid | 5 | 0 | 0 | 5.00 (n=5) / 5.00 (n=5) / 4.80 (n=5) / 4.80 (n=5) / 5.00 (n=5) |
| Melodic | Transient | 1 | 1 | 3 | 2.60 (n=5) / 2.60 (n=5) / 2.40 (n=5) / 1.80 (n=5) / 2.40 (n=5) |
| Melodic | Hybrid | 1 | 1 | 3 | 2.40 (n=5) / 2.40 (n=5) / 2.40 (n=5) / 2.20 (n=5) / 2.40 (n=5) |
| Vocals / voice-like | Transient | 2 | 1 | 2 | 3.00 (n=5) / 3.40 (n=5) / 3.00 (n=5) / 3.00 (n=5) / 3.20 (n=5) |
| Vocals / voice-like | Hybrid | 2 | 1 | 2 | 3.00 (n=5) / 3.40 (n=5) / 3.00 (n=5) / 3.00 (n=5) / 3.20 (n=5) |
| Всего | Transient | 8 | 2 | 5 | 3.53 (n=15) / 3.67 (n=15) / 3.40 (n=15) / 3.20 (n=15) / 3.53 (n=15) |
| Всего | Hybrid | 8 | 2 | 5 | 3.47 (n=15) / 3.60 (n=15) / 3.40 (n=15) / 3.33 (n=15) / 3.53 (n=15) |

Для 15 primary обе стратегии получили одинаковые verdict распределения: Drums 5/5 Accept; Melodic 1 Accept, 1 Needs Improvement, 3 Reject; Vocals/voice-like 2 Accept, 1 Needs Improvement, 2 Reject. Плановые boundary arrays совпадают на этих 15 файлах, поэтому парного алгоритмического преимущества Hybrid здесь не показано.

## Reserve C.7/C.8 и C.10 preference

| Proposed category | ID | Transient | Hybrid | Pairwise C.10 baseline vs .75 | Комментарии пользователя |
|---|---|---|---|---|---|
| drums (preliminary) | `dru-09` | Reject | Reject | unknown | transient: did not slice at all \| hybrid: did not slice at all |
| melodic (preliminary) | `mel-06` | Reject | Reject | B better | transient: bad slicing \| hybrid: bad slicing \| C.10: в варианте б хоть и лучше но все еще мало слайсов |
| melodic (preliminary) | `mel-11` | Reject | Reject | unknown | transient: did not slice at all \| hybrid: did not slice at all |
| melodic (preliminary) | `mel-12` | Needs Improvement | Needs Improvement | B better | transient: 2 slices is too small<br>needs at least 4-5 \| C.10: в варианте б хоть и лучше но все еще мало слайсов |
| melodic (preliminary) | `mel-13` | Reject | Reject | unknown | transient: only 1 slice \| hybrid: only 1 slice |
| melodic (preliminary) | `mel-14` | unknown | unknown | unknown | transient: only 1 slice |
| melodic (preliminary) | `mel-15` | Accept | Accept | unknown | — |
| vocals (preliminary) | `voc-10` | Accept | unknown | unknown | transient: love it |
| vocals (preliminary) | `voc-11` | unknown | unknown | unknown | transient: no slices |
| vocals (preliminary) | `voc-12` | Needs Improvement | unknown | unknown | transient: could be more slices |
| vocals (preliminary) | `voc-13` | unknown | unknown | B better | transient: no slices \| C.10: в варианте б хоть и лучше но все еще мало слайсов |

В reserve authoritative review CSV 6 файлов имеют verdict обеих стратегий, 2 — только Transient verdict, 3 — только комментарий, 18 — без review data. Классификация файлов всё ещё предварительная. C.10 содержит отдельные B-better решения на `mel-12`, `mel-06`, `voc-13`; во всех трёх комментарий — вариант B лучше, но slices всё ещё мало. Это не переоценка старых Transient/Hybrid verdict.

## Единая таблица по файлам

`unknown` означает отсутствие соответствующей оценки/варианта, а не Accept или Reject. Категории reserve — только proposed labels. Sensitivity .75 verdict не присваивается из pairwise preference.

| ID | Категория | Baseline / Transient verdict | Hybrid verdict | Sensitivity .75 absolute verdict | C.10 pairwise preference | Baseline slices | Sensitivity .75 slices | Boundaries changed | Комментарии пользователя |
|---|---|---|---|---|---|---:|---:|---|---|
| `dru-01` | drums | Accept | Accept | unknown | unknown | 13 | 16 | yes | — |
| `dru-02` | drums | Accept | Accept | unknown | unknown | 12 | 14 | yes | — |
| `dru-03` | drums | Accept | Accept | unknown | unknown | 8 | 8 | no | — |
| `dru-04` | drums | Accept | Accept | unknown | unknown | 15 | 18 | yes | — |
| `dru-05` | drums | Accept | Accept | unknown | unknown | 13 | 15 | yes | — |
| `dru-06` | drums | unknown | unknown | unknown | unknown | 3 | unknown | unknown | — |
| `dru-07` | drums | unknown | unknown | unknown | unknown | 13 | unknown | unknown | — |
| `dru-08` | drums | unknown | unknown | unknown | unknown | 12 | unknown | unknown | — |
| `dru-09` | drums | Reject | Reject | unknown | unknown | 1 | 1 | no | transient: did not slice at all \| hybrid: did not slice at all |
| `dru-10` | drums | unknown | unknown | unknown | unknown | 8 | unknown | unknown | — |
| `dru-11` | drums | unknown | unknown | unknown | unknown | 6 | unknown | unknown | — |
| `dru-12` | drums | unknown | unknown | unknown | unknown | 12 | unknown | unknown | — |
| `dru-13` | drums | unknown | unknown | unknown | unknown | 14 | unknown | unknown | — |
| `dru-14` | drums | unknown | unknown | unknown | unknown | 11 | unknown | unknown | — |
| `dru-15` | drums | unknown | unknown | unknown | unknown | 14 | unknown | unknown | — |
| `mel-01` | melodic | Reject | Reject | unknown | unknown | 1 | unknown | unknown | transient: did not slice at all \| hybrid: no slices |
| `mel-02` | melodic | Needs Improvement | Needs Improvement | unknown | unknown | 14 | unknown | unknown | transient: some slices are tooo long compared to others, but thats almost fine \| hybrid: some transients are having clicking sounds<br>some slices are too long  and some are too short, but thats almost fine |
| `mel-03` | melodic | Reject | Reject | unknown | unknown | 1 | unknown | unknown | transient: no slices at all \| hybrid: no slices at all |
| `mel-04` | melodic | Reject | Reject | unknown | unknown | 1 | unknown | unknown | transient: did not slice at all \| hybrid: did not slice at all |
| `mel-05` | melodic | Accept | Accept | unknown | unknown | 5 | unknown | unknown | transient: everything is fine \| hybrid: good |
| `mel-06` | melodic | Reject | Reject | unknown | B better | 2 | 4 | yes | transient: bad slicing \| hybrid: bad slicing \| C.10: в варианте б хоть и лучше но все еще мало слайсов |
| `mel-07` | melodic | unknown | unknown | unknown | unknown | 9 | unknown | unknown | — |
| `mel-08` | melodic | unknown | unknown | unknown | unknown | 7 | unknown | unknown | — |
| `mel-09` | melodic | unknown | unknown | unknown | unknown | 21 | unknown | unknown | — |
| `mel-10` | melodic | unknown | unknown | unknown | unknown | 6 | unknown | unknown | — |
| `mel-11` | melodic | Reject | Reject | unknown | unknown | 1 | 1 | no | transient: did not slice at all \| hybrid: did not slice at all |
| `mel-12` | melodic | Needs Improvement | Needs Improvement | unknown | B better | 2 | 4 | yes | transient: 2 slices is too small<br>needs at least 4-5 \| C.10: в варианте б хоть и лучше но все еще мало слайсов |
| `mel-13` | melodic | Reject | Reject | unknown | unknown | 1 | 1 | no | transient: only 1 slice \| hybrid: only 1 slice |
| `mel-14` | melodic | unknown | unknown | unknown | unknown | 1 | 1 | no | transient: only 1 slice |
| `mel-15` | melodic | Accept | Accept | unknown | unknown | 4 | 5 | yes | — |
| `voc-01` | vocals | Reject | Reject | unknown | unknown | 1 | unknown | unknown | transient: did not slice at all \| hybrid: did not slice at all |
| `voc-02` | vocals | Accept | Accept | unknown | unknown | 18 | unknown | unknown | transient: very good \| hybrid: good |
| `voc-03` | vocals | Accept | Accept | unknown | unknown | 7 | unknown | unknown | transient: did slice the last slice very bad, i mean it is too long maybe, but that can be fine as this sample is the same all the time \| hybrid: good |
| `voc-04` | vocals | Needs Improvement | Needs Improvement | unknown | unknown | 4 | unknown | unknown | transient: did slice the empty sound<br>first slice has no sound at all and idk why did it slice it \| hybrid: did slice the empty sound<br>first slice has no sound at all and idk why did it slice it |
| `voc-05` | vocals | Reject | Reject | unknown | unknown | 1 | unknown | unknown | transient: did not slice at all \| hybrid: did not slice at all |
| `voc-06` | vocals | unknown | unknown | unknown | unknown | 8 | unknown | unknown | — |
| `voc-07` | vocals | unknown | unknown | unknown | unknown | 1 | unknown | unknown | — |
| `voc-08` | vocals | unknown | unknown | unknown | unknown | 3 | unknown | unknown | — |
| `voc-09` | vocals | unknown | unknown | unknown | unknown | 1 | unknown | unknown | — |
| `voc-10` | vocals | Accept | unknown | unknown | unknown | 10 | 10 | no | transient: love it |
| `voc-11` | vocals | unknown | unknown | unknown | unknown | 1 | 1 | no | transient: no slices |
| `voc-12` | vocals | Needs Improvement | unknown | unknown | unknown | 3 | 4 | yes | transient: could be more slices |
| `voc-13` | vocals | unknown | unknown | unknown | B better | 1 | 2 | yes | transient: no slices \| C.10: в варианте б хоть и лучше но все еще мало слайсов |
| `voc-14` | vocals | unknown | unknown | unknown | unknown | 6 | unknown | unknown | — |

## C.9 offline replay: отдельно от человеческих оценок

| ID | Baseline slices | Sensitivity .75 slices | Added / removed cuts (PCM frames) |
|---|---:|---:|---|
| `dru-01` | 13 | 16 | +105772;193948;524740 / − |
| `dru-02` | 12 | 14 | +30972;155008 / − |
| `dru-03` | 8 | 8 | + / − |
| `dru-04` | 15 | 18 | +72728;185632;443780 / − |
| `dru-05` | 13 | 15 | +114264;162400 / − |
| `dru-09` | 1 | 1 | + / − |
| `mel-06` | 2 | 4 | +148188;169352 / − |
| `mel-11` | 1 | 1 | + / − |
| `mel-12` | 2 | 4 | +46768;129532 / − |
| `mel-13` | 1 | 1 | + / − |
| `mel-14` | 1 | 1 | + / − |
| `mel-15` | 4 | 5 | +222812 / − |
| `voc-10` | 10 | 10 | + / − |
| `voc-11` | 1 | 1 | + / − |
| `voc-12` | 3 | 4 | +148232 / − |
| `voc-13` | 1 | 2 | +106273 / − |

В этих 16 targeted sample replay baseline — 88 slices, sensitivity .75 — 105. Это event-level what-if replay, без подтверждённых reference boundaries. Отдельный C.9 corpus-wide aggregate, указанный в прежних документах, — 296→346 на 44 файлах; его нельзя смешивать с подробной 16-ID таблицей выше.

## Проверка отображения C.10

UI выбирает текущие планы по значениям двух селекторов; `waveformBoundaryData()` берёт `plan('A')` и `plan('B')`, а `drawWaveform()` рисует полученные internal frame arrays. При смене sample селекторы сбрасываются на baseline / sensitivity .75; внутри одного sample сохранённый выбор остаётся. Автотест извлекает эти browser-side helpers из HTML, подаёт реальные планы каждого из трёх C.10 sample, проверяет frame arrays и slice counts после смены sample/plan. Реальная browser-проверка C.10 также показала для MEL–12 2 slices A и 4 B. Если оба селектора вручную установлены на Baseline, одинаковый рисунок ожидаем; это одинаковый выбранный plan, не JSON mismatch.

| ID | A frames (baseline) | B frames (sensitivity .75) | Slices A/B |
|---|---|---|---:|
| `mel-12` | `[0, 61948, 165375]` | `[0, 46768, 61948, 129532, 165375]` | 2 / 4 |
| `mel-06` | `[0, 317544, 338688]` | `[0, 148188, 169352, 317544, 338688]` | 2 / 4 |
| `voc-13` | `[0, 211680]` | `[0, 106273, 211680]` | 1 / 2 |

## Решение по алгоритму

**Не менять production Transient/Hybrid и не принимать sensitivity 0.75 как глобальный default.** Пользователь предпочёл sensitivity .75 во всех трёх C.10 парах, что является прямым свидетельством локального улучшения для этих трёх сравнений; при этом пользователь отдельно отметил, что slicing всё ещё даёт мало slices. C.9 показывает рост общего slice count, но затрагивает 4/5 ранее принятых Drum control boundary plans. Эти контрольные изменения — риск регрессии, но сами по себе не доказывают ухудшение их звучания: human ratings на sensitivity .75 для drums отсутствуют. Безопасного основания для глобальной настройки или автоматического требования 4+ slices пока нет.

Следующий алгоритмический эксперимент — сравнить baseline и sensitivity .75 только на одинаковых PCM/candidate sets с уже имеющейся пользовательской оценкой; отдельно проверить drum controls и отмеченные Melodic/Vocal examples. Затем исследовать локальный/adaptive механизм с tests против принятых drum controls. Не добавлять искусственные cuts и не перенастраивать минимальную длительность ради целевого числа slices.

Hybrid остаётся непроверенным на grid-assisted поведении: предыдущая реальная выборка не содержала reliable Beat Grid. Текущие совпавшие Transient/Hybrid границы не свидетельствуют о grid benefit.

## Ограничения

- C.10 — 3 pairwise preferences, не absolute Accept/Reject для sensitivity .75.
- В 29 reserve samples category/subcategory labels не подтверждены человеком; 18 файлов без оценки не считаются положительными.
- Reference-boundary template пуст; численная близость границ к предпочтительным точкам не измерялась.
- Музыкальная оценка применима только к фактически прослушанным пользовательским файлам, а не ко всему Apple/Logic corpus.
- Для C.9 aggregate на 44 файлах в прежней документации записаны totals 296→346; имеющийся подробный export содержит 16 targeted IDs и не позволяет независимо пересчитать этот aggregate.

## Воспроизводимость

```sh
python3 tools/auto_slicing_validation/consolidate_c11_evaluation.py
```

Команда читает `runner-primary/human_review.csv`, `c7-expansion/runner-primary/human_review.csv`, runner `metrics.csv`, `c9-boundary-experiments/summary.csv` и `c10-listening-decisions.csv`. При дубликатах ID/решений, неизвестном C.10 sample или неожиданной паре планов генератор завершится ошибкой. Пустые шаблоны и reproduction copies не используются как оценки.
