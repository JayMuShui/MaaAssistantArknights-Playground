#!/usr/bin/env python3
"""One-shot CharsNameOcrReplaceHotfix split. 2A: JP full + other langs empty."""

from __future__ import annotations

import argparse
import json
import re
import sys
from collections import defaultdict
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
BATTLE = ROOT / "resource" / "battle_data.json"
HOTFIX = {
    "zh": ROOT / "resource" / "tasks" / "hotfix" / "ocr_replace.json",
    "jp": ROOT / "resource" / "global" / "YoStarJP" / "resource" / "tasks" / "hotfix" / "ocr_replace.json",
    "en": ROOT / "resource" / "global" / "YoStarEN" / "resource" / "tasks" / "hotfix" / "ocr_replace.json",
    "kr": ROOT / "resource" / "global" / "YoStarKR" / "resource" / "tasks" / "hotfix" / "ocr_replace.json",
    "tw": ROOT / "resource" / "global" / "txwy" / "resource" / "tasks" / "hotfix" / "ocr_replace.json",
}
LANG_FIELD = {"zh": "name", "en": "name_en", "jp": "name_jp", "kr": "name_kr", "tw": "name_tw"}

DOC = {
    "zh": (
        "干员名 OCR 数据体，经 tasks.json 的 CharsNameOcrReplace 转发。"
        "ocrReplace 只将误识别校正为 ocrReplaceLang 对应的标准名称；"
        "标准名称到中文名由 battle_data.json 在加载时派生。"
        "新增干员或官方改名不要在本表重复维护映射。"
        "仅在确实出现 OCR 误识别、缺字或字符混淆时增加校正规则，并检查与其他标准名及已有规则的误匹配。"
        "ocrReplacePre / ocrReplaceOther 分别用于匹配前原文处理和非干员名称（或映射后的原文处理），"
        "不得用来绕过干员名校验。"
    ),
    "jp": (
        "オペレーター名 OCR データ。tasks.json の CharsNameOcrReplace から参照。"
        "ocrReplace は誤認識を ocrReplaceLang の標準名へ校正するだけ。"
        "標準名から中国語名への写像は読み込み時に battle_data.json から派生する。"
        "新規オペレーターや公式改名の写像を本表で重複維持しない。"
        "実際の誤認識・欠字・字形混同があるときだけ校正規則を追加し、他の標準名と既存規則との誤マッチを確認する。"
        "ocrReplacePre / ocrReplaceOther は名称照合前の原文処理と非オペレーター名用。オペレーター名検証の回避に使わない。"
    ),
    "en": (
        "Operator-name OCR table, referenced by CharsNameOcrReplace."
        "ocrReplace only corrects misreads to the standard name of ocrReplaceLang."
        "Standard-name to Chinese mapping is derived from battle_data.json at load."
        "Do not re-maintain that mapping here for new operators or official renames."
        "Add correction rules only for real OCR errors, and check collisions with other names."
        "ocrReplacePre / ocrReplaceOther are for pre-name cleanup and non-operator names; not a bypass."
    ),
    "kr": (
        "오퍼레이터 이름 OCR 테이블. CharsNameOcrReplace 에서 참조."
        "ocrReplace 는 오인식만 ocrReplaceLang 표준 이름으로 교정한다."
        "표준 이름 → 중국어 매핑은 로드 시 battle_data.json 에서 파생한다."
        "신규 오퍼레이터나 공식 개명을 이 표에서 중복 유지하지 않는다."
        "실제 OCR 오류가 있을 때만 규칙을 추가하고 충돌을 확인한다."
        "ocrReplacePre / ocrReplaceOther 는 이름 매칭 전 처리와 비오퍼레이터 이름용이며 검증 우회가 아니다."
    ),
    "tw": (
        "幹員名 OCR 資料體，由 CharsNameOcrReplace 轉發。"
        "ocrReplace 只將誤識別校正為 ocrReplaceLang 對應的標準名稱；"
        "標準名稱到中文名由 battle_data.json 在載入時派生。"
        "新增幹員或官方改名不要在本表重複維護對映。"
        "僅在確實出現 OCR 誤識別時增加校正規則，並檢查誤匹配。"
        "ocrReplacePre / ocrReplaceOther 用於比對前原文處理與非幹員名稱，不得繞過幹員名校驗。"
    ),
}

PRE_DOC = "名称匹配前的原文处理（清理、反引用）。目标不作干员名解析。"
OTHER_DOC = "非干员名称替换，以及必须在名称映射之后执行的原文处理。目标不作干员名解析。"
LANG_DOC = "本任务校正目标所属语言：zh / en / jp / kr / tw，对应 battle_data.json 的 name / name_en / name_jp / name_kr / name_tw"


def load_battle():
    chars = json.loads(BATTLE.read_text(encoding="utf-8"))["chars"]
    return chars


def local_of(entry: dict, lang: str) -> str:
    name = entry.get(LANG_FIELD[lang], "") or ""
    if lang == "kr":
        name = name.replace(" ", "")
    return name


def indexes(chars: dict, lang: str):
    local_to_cn: dict[str, set[str]] = defaultdict(set)
    cn_to_local: dict[str, set[str]] = defaultdict(set)
    oper_cn: set[str] = set()
    oper_local: set[str] = set()
    for entry in chars.values():
        cn = entry.get("name") or ""
        local = local_of(entry, lang)
        if not cn or not local:
            continue
        local_to_cn[local].add(cn)
        cn_to_local[cn].add(local)
        if entry.get("profession") != "TOKEN" and not str(entry.get("profession", "")).startswith("TRAP"):
            # battle_data uses profession; drones are TOKEN-like. Oper roles are CASTER etc.
            prof = entry.get("profession", "")
            if prof not in ("TOKEN", "TRAP", "NONE") and not str(entry.get("id", "")).startswith("token_"):
                pass
        # profession in battle_data: CASTER/WARRIOR/... or maybe missing for traps
        if entry.get("profession") not in ("TOKEN",) and not (
            isinstance(entry.get("profession"), str) and entry["profession"] == "NONE"
        ):
            # still include traps as non-oper if profession is trap-like; battle uses profession from char table
            pass
    # Use same rule as C++: we don't have role in json easily... profession TOKEN? Check samples.
    return local_to_cn, cn_to_local


def is_drone_prof(entry: dict) -> bool:
    prof = entry.get("profession", "")
    return prof in ("TOKEN", "TRAP", "NONE", "")


def build_oper_sets(chars: dict, lang: str):
    oper_cn = set()
    oper_local = set()
    local_to_cn: dict[str, set[str]] = defaultdict(set)
    cn_to_locals: dict[str, set[str]] = defaultdict(set)
    for entry in chars.values():
        cn = entry.get("name") or ""
        local = local_of(entry, lang)
        if not cn or not local:
            continue
        local_to_cn[local].add(cn)
        cn_to_locals[cn].add(local)
        # C++ uses Role::Drone. battle_data profession for operators is WARRIOR etc.
        # tokens/traps: often TOKEN or similar. Inspect: traps have profession?
        if not is_drone_entry(entry):
            oper_cn.add(cn)
            oper_local.add(local)
    return local_to_cn, cn_to_locals, oper_cn, oper_local


def is_drone_entry(entry: dict) -> bool:
    return entry.get("profession", "") not in {
        "CASTER",
        "MEDIC",
        "PIONEER",
        "SNIPER",
        "SPECIAL",
        "SUPPORT",
        "TANK",
        "WARRIOR",
    }


def unique_local(cn: str, cn_to_locals: dict[str, set[str]]) -> str | None:
    locs = cn_to_locals.get(cn, set())
    if len(locs) == 1:
        return next(iter(locs))
    if not locs:
        return None
    # same CN with multiple locals (shouldn't for one lang except data bugs)
    if len({x for x in locs}) == 1:
        return next(iter(locs))
    return None if len(locs) != 1 else next(iter(locs))


def classify_jp(chars: dict, rules: list) -> tuple[list, list, list, dict]:
    local_to_cn, cn_to_locals, oper_cn, oper_local = build_oper_sets(chars, "jp")
    pre, corr, other = [], [], []
    stats = defaultdict(int)
    for pat, tgt in rules:
        if tgt == "" or "$" in tgt:
            pre.append([pat, tgt])
            stats["pre"] += 1
            continue
        if pat in local_to_cn and tgt in local_to_cn[pat]:
            stats["drop_derived"] += 1
            continue
        local = None
        if tgt in local_to_cn and len(local_to_cn[tgt]) == 1:
            local = tgt
        else:
            locs = cn_to_locals.get(tgt, set())
            if len(locs) == 1:
                local = next(iter(locs))
            elif len(locs) > 1:
                # Amiya-like: all locals identical
                if len(set(locs)) == 1:
                    local = next(iter(locs))
        if local is not None:
            corr.append([pat, local])
            stats["corr"] += 1
        else:
            other.append([pat, tgt])
            stats["other"] += 1
    return pre, corr, other, stats


def dump_pairs(pairs: list) -> str:
    if not pairs:
        return "[]"
    lines = ["["]
    for pat, tgt in pairs:
        lines.append(f"            {json.dumps([pat, tgt], ensure_ascii=False)},")
    lines[-1] = lines[-1][:-1]
    lines.append("        ]")
    return "\n".join(lines)


def hotfix_object(lang: str, pre, corr, other, extra: dict) -> dict:
    obj = {
        "Doc": DOC[lang],
        "ocrReplaceLang": lang,
        "ocrReplaceLang_Doc": LANG_DOC,
        "ocrReplacePre": pre,
        "ocrReplacePre_Doc": PRE_DOC,
        "ocrReplace": corr,
        "ocrReplaceOther": other,
        "ocrReplaceOther_Doc": OTHER_DOC,
    }
    # keep existing algorithm / replaceFull / text / fullMatch
    for k in ("algorithm", "text", "fullMatch", "replaceFull", "isAscii", "roi"):
        if k in extra:
            obj[k] = extra[k]
    # order keys
    ordered = {}
    for k in [
        "Doc",
        "algorithm",
        "text",
        "fullMatch",
        "replaceFull",
        "isAscii",
        "roi",
        "ocrReplaceLang",
        "ocrReplaceLang_Doc",
        "ocrReplacePre",
        "ocrReplacePre_Doc",
        "ocrReplace",
        "ocrReplaceOther",
        "ocrReplaceOther_Doc",
    ]:
        if k in obj:
            ordered[k] = obj[k]
    return ordered


def dump_hotfix_obj(obj: dict) -> str:
    dumped = json.dumps(obj, ensure_ascii=False, indent=4)
    dumped = re.sub(
        r"\[\s*\n\s*(\"(?:\\.|[^\"\\])*\")\s*,\s*\n\s*(\"(?:\\.|[^\"\\])*\")\s*\n\s*\]",
        r"[\1, \2]",
        dumped,
    )
    return "\n".join("    " + ln if ln else ln for ln in dumped.splitlines())


def replace_named_object(text: str, key: str, new_obj: dict) -> str:
    token = f'"{key}"'
    idx = text.find(token)
    if idx < 0:
        raise SystemExit(f"key not found: {key}")
    brace = text.find("{", idx)
    depth = 0
    end = None
    for i in range(brace, len(text)):
        if text[i] == "{":
            depth += 1
        elif text[i] == "}":
            depth -= 1
            if depth == 0:
                end = i + 1
                break
    if end is None:
        raise SystemExit("unbalanced brace")
    return text[:idx] + f'"{key}": ' + dump_hotfix_obj(new_obj).lstrip() + text[end:]


def compile_rules(rules: list) -> list:
    out = []
    for pat, tgt in rules:
        try:
            out.append((re.compile(pat), tgt, pat))
        except re.error as e:
            print("bad regex", pat, e)
    return out


def apply_replace(text: str, compiled: list, replace_full: bool) -> str:
    for rx, tgt, _ in compiled:
        if replace_full:
            if rx.search(text):
                text = tgt
        else:
            text = rx.sub(tgt, text)
    return text


def compose_py(chars, lang, pre, corr, other):
    local_to_cn, _, oper_cn, oper_local = build_oper_sets(chars, lang)
    composed = list(pre)
    exists_cn = set()
    for pat, tgt in corr:
        cns = local_to_cn.get(tgt)
        if not cns or len(cns) != 1:
            raise SystemExit(f"compose fail: {tgt}")
        cn = next(iter(cns))
        composed.append((pat, cn))
        exists_cn.add(cn)
    derived = []
    skipped_amb = []
    for local, cns in local_to_cn.items():
        if len(cns) > 1:
            skipped_amb.append((local, cns))
            continue
        cn = next(iter(cns))
        if local == cn or cn in exists_cn:
            continue
        derived.append((local, cn))
    derived.sort(key=lambda x: x[0])
    composed.extend(derived)
    composed.extend(other)
    return composed, skipped_amb, oper_cn, oper_local


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--migrate", action="store_true")
    ap.add_argument("--verify", action="store_true")
    args = ap.parse_args()
    chars = load_battle()
    sys.stdout.reconfigure(encoding="utf-8")

    if args.migrate:
        # JP full
        jp_path = HOTFIX["jp"]
        jp_text = jp_path.read_text(encoding="utf-8")
        jp_json = json.loads(jp_text)
        old = jp_json["CharsNameOcrReplaceHotfix"]
        pre, corr, other, stats = classify_jp(chars, old["ocrReplace"])
        print("JP stats", dict(stats), "pre", len(pre), "corr", len(corr), "other", len(other))
        extra = {k: old[k] for k in old if k != "ocrReplace"}
        new_obj = hotfix_object("jp", pre, corr, other, extra)
        jp_path.write_text(replace_named_object(jp_text, "CharsNameOcrReplaceHotfix", new_obj) + (
            "" if jp_text.endswith("\n") else "\n"
        ), encoding="utf-8")

        for lang in ("zh", "en", "kr", "tw"):
            path = HOTFIX[lang]
            text = path.read_text(encoding="utf-8")
            data = json.loads(text)
            old = data["CharsNameOcrReplaceHotfix"]
            extra = {k: old[k] for k in old if k != "ocrReplace"}
            new_obj = hotfix_object(lang, [], [], [], extra)
            path.write_text(replace_named_object(text, "CharsNameOcrReplaceHotfix", new_obj), encoding="utf-8")
            print("placeholder", lang)

    if args.verify:
        # old JP from git is already overwritten; expect --verify after copying old
        old_path = ROOT / "test-local" / "jp_ocr_replace_old.json"
        if not old_path.exists():
            print("missing", old_path)
            return 1
        old_rules = json.loads(old_path.read_text(encoding="utf-8"))
        jp = json.loads(HOTFIX["jp"].read_text(encoding="utf-8"))["CharsNameOcrReplaceHotfix"]
        composed, amb, oper_cn, oper_local = compose_py(
            chars, "jp", jp["ocrReplacePre"], jp["ocrReplace"], jp["ocrReplaceOther"]
        )
        print("derived skip amb", len(amb), "composed", len(composed), "old", len(old_rules))
        replace_full = bool(jp.get("replaceFull"))
        old_compiled = compile_rules(old_rules)
        new_compiled = compile_rules(composed)
        samples = []
        for e in chars.values():
            n = e.get("name_jp") or ""
            if n:
                samples.append(n)
        samples.extend(
            [
                "エフライター",
                "食铁兽",
                "シヴィライト・エテルナ",
                "ゥィラィト・エテルナ",
                "ウィシャデル",
                "リイシャテル",
                "焔狐竜オーキッド",
                "焔狐竜オーキッドナラントウヤスノーハンター",
                "予備隊員-近距離",
                "シルバーアッシュ",
                "ブレイズ",
            ]
        )
        mismatch = 0
        for s in samples:
            a = apply_replace(s, old_compiled, replace_full)
            b = apply_replace(s, new_compiled, replace_full)
            if a != b:
                mismatch += 1
                if mismatch <= 20:
                    print("DIFF", repr(s), "-> old", repr(a), "new", repr(b))
        print("samples", len(samples), "mismatch", mismatch)
        # bypass check
        for bucket in ("ocrReplacePre", "ocrReplaceOther"):
            for pat, tgt in jp[bucket]:
                if tgt and "$" not in tgt and (tgt in oper_cn or tgt in oper_local):
                    print("BYPASS", bucket, tgt)
        return 0 if mismatch == 0 else 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
