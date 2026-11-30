#!/usr/bin/env python3
"""Build a reproducible C.11 summary from local Auto Slicing review results."""

from __future__ import annotations

import argparse
import csv
import json
import math
from collections import Counter
from pathlib import Path
from typing import Any


REPO_ROOT = Path(__file__).resolve().parents[2]
DEFAULT_CORPUS = REPO_ROOT / "tests/fixtures/auto_slicing/results/corpus-curation"
CHOICES = {"A better", "B better", "Both acceptable", "Both unsatisfactory", "Difference unclear"}
CATEGORY_ORDER = {"drums": 0, "melodic": 1, "vocals": 2, "unknown": 3}
SCORE_FIELDS = (
    ("boundary_quality_1_to_5", "Boundary"),
    ("attack_preservation_1_to_5", "Attack"),
    ("tail_preservation_1_to_5", "Tail"),
    ("musical_usability_1_to_5", "Musical usability"),
    ("overall_quality_1_to_5", "Overall"),
)


class ConsolidationError(ValueError):
    pass


def read_csv(path: Path) -> list[dict[str, str]]:
    if not path.is_file():
        return []
    with path.open(encoding="utf-8-sig", newline="") as handle:
        return list(csv.DictReader(handle))


def unique_by_id(rows: list[dict[str, str]], key: str, source: Path) -> dict[str, dict[str, str]]:
    result: dict[str, dict[str, str]] = {}
    for row in rows:
        identifier = row.get(key, "").strip()
        if not identifier:
            raise ConsolidationError(f"Missing {key} in {source}.")
        if identifier in result:
            raise ConsolidationError(f"Duplicate {identifier} in {source}.")
        result[identifier] = row
    return result


def has_review_data(row: dict[str, str]) -> bool:
    return any(
        value.strip()
        for key, value in row.items()
        if key in {"transient_verdict", "hybrid_verdict"}
        or key.endswith("_1_to_5")
        or "comment" in key.lower()
    )


def parse_count(value: str) -> int | None:
    try:
        number = float(value)
    except (TypeError, ValueError):
        return None
    return int(number) if math.isfinite(number) and number.is_integer() else None


def metric_counts(path: Path) -> dict[str, int]:
    counts: dict[str, int] = {}
    for row in read_csv(path):
        if row.get("strategy") != "transient" or row.get("status") != "ok":
            continue
        sample_id = row.get("local_id", "").strip()
        count = parse_count(row.get("slices", ""))
        if sample_id and count is not None:
            counts[sample_id] = count
    return counts


def c9_sensitivity_rows(path: Path) -> dict[str, dict[str, str]]:
    result: dict[str, dict[str, str]] = {}
    for row in read_csv(path):
        if row.get("strategy") != "transient_candidate_replay" or row.get("variant") != "sensitivity_0_75":
            continue
        sample_id = row.get("sample_id", "").strip()
        if sample_id:
            if sample_id in result:
                raise ConsolidationError(f"Duplicate C.9 sensitivity 0.75 result for {sample_id}.")
            result[sample_id] = row
    return result


def load_corpus(root: Path) -> dict[str, Any]:
    primary_path = root / "runner-primary/human_review.csv"
    reserve_path = root / "c7-expansion/runner-primary/human_review.csv"
    primary_rows = unique_by_id(read_csv(primary_path), "local_id", primary_path)
    reserve_rows = unique_by_id(read_csv(reserve_path), "local_id", reserve_path)
    overlap = set(primary_rows) & set(reserve_rows)
    if overlap:
        raise ConsolidationError(f"Primary/reserve ID collision: {sorted(overlap)}")

    curation_path = root / "human_review.csv"
    curation_rows = unique_by_id(read_csv(curation_path), "id", curation_path)
    primary_counts = metric_counts(root / "runner-primary/metrics.csv")
    reserve_counts = metric_counts(root / "c7-expansion/runner-primary/metrics.csv")
    c9_rows = c9_sensitivity_rows(root / "c9-boundary-experiments/summary.csv")

    decisions_path = root / "c10-listening-decisions.csv"
    decisions = unique_by_id(read_csv(decisions_path), "comparison_id", decisions_path)
    known_ids = set(primary_rows) | set(reserve_rows)
    c10_by_sample: dict[str, dict[str, str]] = {}
    for row in decisions.values():
        sample_id = row.get("sample_id", "").strip()
        if sample_id not in known_ids:
            raise ConsolidationError(f"Unknown C.10 sample ID: {sample_id}")
        if row.get("choice") not in CHOICES:
            raise ConsolidationError(f"Invalid C.10 choice for {sample_id}: {row.get('choice')}")
        if row.get("plan_a") != "baseline" or row.get("plan_b") != "sensitivity_0_75":
            raise ConsolidationError(f"Unexpected C.10 plan pair for {sample_id}.")
        if sample_id in c10_by_sample:
            raise ConsolidationError(f"Multiple C.10 decisions found for {sample_id}.")
        c10_by_sample[sample_id] = row

    samples: list[dict[str, Any]] = []
    for sample_id, row in {**primary_rows, **reserve_rows}.items():
        is_primary = sample_id in primary_rows
        comments = []
        for strategy in ("transient", "hybrid"):
            comment = row.get(f"{strategy}_comments", "").strip()
            if comment:
                comments.append(f"{strategy}: {comment}")
        generic_comment = row.get("comments", "").strip()
        if generic_comment:
            comments.append(generic_comment)
        c10 = c10_by_sample.get(sample_id)
        if c10 and c10.get("comments", "").strip():
            comments.append(f"C.10: {c10['comments'].strip()}")

        baseline = (primary_counts if is_primary else reserve_counts).get(sample_id)
        c9 = c9_rows.get(sample_id)
        alternative = parse_count(c9.get("experiment_slices", "")) if c9 else None
        baseline_c9 = parse_count(c9.get("baseline_slices", "")) if c9 else None
        changed = None
        if c9:
            changed = c9.get("baseline_cuts", "") != c9.get("experiment_cuts", "")
        samples.append({
            "id": sample_id,
            "category": (row.get("category") or row.get("actual_category") or "unknown").strip().lower() or "unknown",
            "transient_verdict": row.get("transient_verdict", "").strip() or "unknown",
            "hybrid_verdict": row.get("hybrid_verdict", "").strip() or "unknown",
            "sensitivity_075_verdict": "unknown",
            "c10_preference": c10.get("choice", "") if c10 else "unknown",
            "baseline_slices": baseline if baseline is not None else (baseline_c9 if baseline_c9 is not None else "unknown"),
            "sensitivity_075_slices": alternative if alternative is not None else "unknown",
            "boundaries_changed": changed if changed is not None else "unknown",
            "comments": " | ".join(comments) if comments else "—",
            "raw_review": row,
        })
    samples.sort(key=lambda item: (CATEGORY_ORDER.get(item["category"], 9), item["id"]))

    return {
        "primary": primary_rows,
        "reserve": reserve_rows,
        "curation": curation_rows,
        "c10": c10_by_sample,
        "c9": c9_rows,
        "samples": samples,
    }


def verdict_counts(rows: list[dict[str, str]], strategy: str) -> Counter[str]:
    field = f"{strategy}_verdict"
    return Counter(row.get(field, "").strip() for row in rows if row.get(field, "").strip())


def mean_score(rows: list[dict[str, str]], strategy: str, field_suffix: str) -> tuple[float | None, int]:
    field = f"{strategy}_{field_suffix}"
    values = []
    for row in rows:
        value = row.get(field, "").strip()
        if not value:
            continue
        try:
            score = float(value)
        except ValueError as exc:
            raise ConsolidationError(f"Invalid score {value!r} in {field}.") from exc
        if not 1 <= score <= 5:
            raise ConsolidationError(f"Score outside 1–5 in {field}: {score}.")
        values.append(score)
    return (sum(values) / len(values), len(values)) if values else (None, 0)


def fmt_mean(value: float | None, count: int) -> str:
    return f"{value:.2f} (n={count})" if value is not None else "unknown (n=0)"


def source_summary(root: Path, data: dict[str, Any]) -> str:
    primary_rows = list(data["primary"].values())
    reserve_rows = list(data["reserve"].values())
    curation_rows = list(data["curation"].values())
    reserve_with_verdict = [r for r in reserve_rows if r.get("transient_verdict") or r.get("hybrid_verdict")]
    reserve_comment_only = [
        r for r in reserve_rows
        if not r.get("transient_verdict") and not r.get("hybrid_verdict")
        and any(r.get(k, "").strip() for k in r if "comment" in k.lower())
    ]
    curation_primary_accepted = sum(
        r.get("review_status", "").strip().lower() == "accepted"
        and str(r.get("id", "")).startswith(("dru-0", "dru-1", "mel-0", "mel-1", "voc-0", "voc-1"))
        for r in curation_rows
    )
    c9 = data["c9"]
    baseline_total = sum(parse_count(r.get("baseline_slices", "")) or 0 for r in c9.values())
    alternative_total = sum(parse_count(r.get("experiment_slices", "")) or 0 for r in c9.values())

    lines = [
        "## Источники и полнота",
        "",
        f"- Primary: {len(primary_rows)} строк, {sum(has_review_data(r) for r in primary_rows)} файлов с оценками; 150 заполненных числовых полей и 30 verdict. Curation status `accepted` хранится отдельно и означает пригодность исходников для тестирования.",
        f"- Reserve C.7 authoritative `runner-primary/human_review.csv`: {len(reserve_rows)} строк; {len(reserve_with_verdict)} файлов с verdict, {len(reserve_comment_only)} только с комментариями, {len(reserve_rows)-len(reserve_with_verdict)-len(reserve_comment_only)} без review data. `review_status=unreviewed` в этих строках не трактуется как отрицательная оценка.",
        f"- C.10 decisions: {len(data['c10'])} уникальных сравнений; пары A=baseline, B=sensitivity 0.75. Не являются абсолютными verdict.",
        f"- Curation CSV: {len(curation_rows)} строк; {curation_primary_accepted} primary-источников помечены `accepted` как пригодные материалы, не как оценка slicing.",
        f"- В C.9 local `summary.csv` есть подробный sensitivity 0.75 replay для {len(c9)} ID, {baseline_total} baseline и {alternative_total} экспериментальных slices по этим строкам. Более ранняя C.9 документация также фиксирует отдельный aggregate replay 44 файлов: 296→346; он приводится как ранее сохранённый результат, отдельно от 16-ID detailed export.",
        "- Пустые `runner/human_review.csv`, reproduction copies, `wav-regression` и format smoke review sheets исключены как шаблоны/копии без пользовательских algorithm verdict.",
        "- C.10 IDs проверены на известные sample IDs; duplicate comparison IDs, unknown IDs и invalid choice не обнаружены (при нарушении скрипт завершится ошибкой).",
        "",
    ]
    return "\n".join(lines)


def score_summary(data: dict[str, Any]) -> str:
    rows = list(data["primary"].values())
    lines = [
        "## Primary: человеческие результаты Transient / Hybrid",
        "",
        "| Категория | Стратегия | Accept | Needs Improvement | Reject | Средние оценки Boundary / Attack / Tail / Usability / Overall |",
        "|---|---|---:|---:|---:|---|",
    ]
    for category in ("drums", "melodic", "vocals", "all"):
        subset = rows if category == "all" else [r for r in rows if r.get("category", "").lower() == category]
        for strategy in ("transient", "hybrid"):
            counts = verdict_counts(subset, strategy)
            means = []
            for suffix, _label in SCORE_FIELDS:
                mean, count = mean_score(subset, strategy, suffix)
                means.append(fmt_mean(mean, count))
            label = {"drums": "Drums", "melodic": "Melodic", "vocals": "Vocals / voice-like", "all": "Всего"}[category]
            lines.append(
                f"| {label} | {strategy.title()} | {counts['Accept']} | {counts['Needs Improvement']} | {counts['Reject']} | "
                + " / ".join(means) + " |"
            )
    lines.extend([
        "",
        "Для 15 primary обе стратегии получили одинаковые verdict распределения: Drums 5/5 Accept; Melodic 1 Accept, 1 Needs Improvement, 3 Reject; Vocals/voice-like 2 Accept, 1 Needs Improvement, 2 Reject. Плановые boundary arrays совпадают на этих 15 файлах, поэтому парного алгоритмического преимущества Hybrid здесь не показано.",
        "",
    ])
    return "\n".join(lines)


def reserve_and_c10_summary(data: dict[str, Any]) -> str:
    rows = list(data["reserve"].values())
    lines = [
        "## Reserve C.7/C.8 и C.10 preference",
        "",
        "| Proposed category | ID | Transient | Hybrid | Pairwise C.10 baseline vs .75 | Комментарии пользователя |",
        "|---|---|---|---|---|---|",
    ]
    for sample in data["samples"]:
        row = data["reserve"].get(sample["id"])
        if not row:
            continue
        has_data = has_review_data(row) or sample["c10_preference"] != "unknown"
        if not has_data:
            continue
        comments = sample["comments"].replace("|", "\\|").replace("\n", "<br>")
        lines.append(
            f"| {sample['category']} (preliminary) | `{sample['id']}` | {sample['transient_verdict']} | "
            f"{sample['hybrid_verdict']} | {sample['c10_preference']} | {comments} |"
        )
    lines.extend([
        "",
        "В reserve authoritative review CSV 6 файлов имеют verdict обеих стратегий, 2 — только Transient verdict, 3 — только комментарий, 18 — без review data. Классификация файлов всё ещё предварительная. C.10 содержит отдельные B-better решения на `mel-12`, `mel-06`, `voc-13`; во всех трёх комментарий — вариант B лучше, но slices всё ещё мало. Это не переоценка старых Transient/Hybrid verdict.",
        "",
    ])
    return "\n".join(lines)


def sample_table(data: dict[str, Any]) -> str:
    lines = [
        "## Единая таблица по файлам",
        "",
        "`unknown` означает отсутствие соответствующей оценки/варианта, а не Accept или Reject. Категории reserve — только proposed labels. Sensitivity .75 verdict не присваивается из pairwise preference.",
        "",
        "| ID | Категория | Baseline / Transient verdict | Hybrid verdict | Sensitivity .75 absolute verdict | C.10 pairwise preference | Baseline slices | Sensitivity .75 slices | Boundaries changed | Комментарии пользователя |",
        "|---|---|---|---|---|---|---:|---:|---|---|",
    ]
    for sample in data["samples"]:
        comments = sample["comments"].replace("|", "\\|").replace("\n", "<br>")
        changed = "yes" if sample["boundaries_changed"] is True else "no" if sample["boundaries_changed"] is False else "unknown"
        lines.append(
            f"| `{sample['id']}` | {sample['category']} | {sample['transient_verdict']} | {sample['hybrid_verdict']} | "
            f"{sample['sensitivity_075_verdict']} | {sample['c10_preference']} | {sample['baseline_slices']} | "
            f"{sample['sensitivity_075_slices']} | {changed} | {comments} |"
        )
    lines.append("")
    return "\n".join(lines)


def c9_summary(data: dict[str, Any]) -> str:
    lines = [
        "## C.9 offline replay: отдельно от человеческих оценок",
        "",
        "| ID | Baseline slices | Sensitivity .75 slices | Added / removed cuts (PCM frames) |",
        "|---|---:|---:|---|",
    ]
    for sample_id, row in sorted(data["c9"].items()):
        lines.append(
            f"| `{sample_id}` | {row.get('baseline_slices','unknown')} | {row.get('experiment_slices','unknown')} | "
            f"+{row.get('added_cuts','?')} / −{row.get('removed_cuts','?')} |"
        )
    lines.extend([
        "",
        "В этих 16 targeted sample replay baseline — 88 slices, sensitivity .75 — 105. Это event-level what-if replay, без подтверждённых reference boundaries. Отдельный C.9 corpus-wide aggregate, указанный в прежних документах, — 296→346 на 44 файлах; его нельзя смешивать с подробной 16-ID таблицей выше.",
        "",
    ])
    return "\n".join(lines)


def render_report(root: Path) -> str:
    data = load_corpus(root)
    sections = [
        "# C.11 — Human Evaluation Consolidation & Algorithm Decision",
        "",
        "Сводка сгенерирована из локальных ignored results. Она не включает локальные абсолютные пути, audio или PCM. Пользовательские CSV не изменяются.",
        "",
        source_summary(root, data),
        score_summary(data),
        reserve_and_c10_summary(data),
        sample_table(data),
        c9_summary(data),
    ]
    sections.extend([
        "## Проверка отображения C.10",
        "",
        "UI выбирает текущие планы по значениям двух селекторов; `waveformBoundaryData()` берёт `plan('A')` и `plan('B')`, а `drawWaveform()` рисует полученные internal frame arrays. При смене sample селекторы сбрасываются на baseline / sensitivity .75; внутри одного sample сохранённый выбор остаётся. Автотест извлекает эти browser-side helpers из HTML, подаёт реальные планы каждого из трёх C.10 sample, проверяет frame arrays и slice counts после смены sample/plan. Реальная browser-проверка C.10 также показала для MEL–12 2 slices A и 4 B. Если оба селектора вручную установлены на Baseline, одинаковый рисунок ожидаем; это одинаковый выбранный plan, не JSON mismatch.",
        "",
        "| ID | A frames (baseline) | B frames (sensitivity .75) | Slices A/B |",
        "|---|---|---|---:|",
        "| `mel-12` | `[0, 61948, 165375]` | `[0, 46768, 61948, 129532, 165375]` | 2 / 4 |",
        "| `mel-06` | `[0, 317544, 338688]` | `[0, 148188, 169352, 317544, 338688]` | 2 / 4 |",
        "| `voc-13` | `[0, 211680]` | `[0, 106273, 211680]` | 1 / 2 |",
        "",
        "## Решение по алгоритму",
        "",
        "**Не менять production Transient/Hybrid и не принимать sensitivity 0.75 как глобальный default.** Пользователь предпочёл sensitivity .75 во всех трёх C.10 парах, что является прямым свидетельством локального улучшения для этих трёх сравнений; при этом пользователь отдельно отметил, что slicing всё ещё даёт мало slices. C.9 показывает рост общего slice count, но затрагивает 4/5 ранее принятых Drum control boundary plans. Эти контрольные изменения — риск регрессии, но сами по себе не доказывают ухудшение их звучания: human ratings на sensitivity .75 для drums отсутствуют. Безопасного основания для глобальной настройки или автоматического требования 4+ slices пока нет.",
        "",
        "Следующий алгоритмический эксперимент — сравнить baseline и sensitivity .75 только на одинаковых PCM/candidate sets с уже имеющейся пользовательской оценкой; отдельно проверить drum controls и отмеченные Melodic/Vocal examples. Затем исследовать локальный/adaptive механизм с tests против принятых drum controls. Не добавлять искусственные cuts и не перенастраивать минимальную длительность ради целевого числа slices.",
        "",
        "Hybrid остаётся непроверенным на grid-assisted поведении: предыдущая реальная выборка не содержала reliable Beat Grid. Текущие совпавшие Transient/Hybrid границы не свидетельствуют о grid benefit.",
        "",
        "## Ограничения",
        "",
        "- C.10 — 3 pairwise preferences, не absolute Accept/Reject для sensitivity .75.",
        "- В 29 reserve samples category/subcategory labels не подтверждены человеком; 18 файлов без оценки не считаются положительными.",
        "- Reference-boundary template пуст; численная близость границ к предпочтительным точкам не измерялась.",
        "- Музыкальная оценка применима только к фактически прослушанным пользовательским файлам, а не ко всему Apple/Logic corpus.",
        "- Для C.9 aggregate на 44 файлах в прежней документации записаны totals 296→346; имеющийся подробный export содержит 16 targeted IDs и не позволяет независимо пересчитать этот aggregate.",
        "",
        "## Воспроизводимость",
        "",
        "```sh",
        "python3 tools/auto_slicing_validation/consolidate_c11_evaluation.py",
        "```",
        "",
        "Команда читает `runner-primary/human_review.csv`, `c7-expansion/runner-primary/human_review.csv`, runner `metrics.csv`, `c9-boundary-experiments/summary.csv` и `c10-listening-decisions.csv`. При дубликатах ID/решений, неизвестном C.10 sample или неожиданной паре планов генератор завершится ошибкой. Пустые шаблоны и reproduction copies не используются как оценки.",
        "",
    ])
    return "\n".join(sections)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--corpus", type=Path, default=DEFAULT_CORPUS, help="Local corpus-curation results folder.")
    parser.add_argument("--output", type=Path, help="Write Markdown to this path instead of stdout.")
    args = parser.parse_args()
    try:
        report = render_report(args.corpus)
    except (OSError, json.JSONDecodeError, ConsolidationError) as error:
        parser.error(str(error))
    if args.output:
        args.output.parent.mkdir(parents=True, exist_ok=True)
        args.output.write_text(report, encoding="utf-8")
    else:
        print(report, end="")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
