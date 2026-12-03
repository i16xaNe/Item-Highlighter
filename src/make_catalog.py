"""Build the bilingual lookup file from the installed Fixer's Resources (read only)."""
import argparse
import hashlib
import json
from pathlib import Path

RU_FALLBACK = {
    "#% increased Expedition Explosive Area of Effect in Map": "#% увеличение области действия взрывчатки Экспедиции на карте",
    "Expeditions contain 1 Vaal Relic in Map": "Экспедиции на карте содержат 1 реликвию ваал",
}


def read(path):
    return json.loads(path.read_text(encoding="utf-8-sig"))


def names(resources, locale):
    prefix = "balance/baseitemtypes/"
    result = {}
    for row in read(resources / "text" / locale / "catalog.json")["entries"]:
        for source in row[-1] if isinstance(row[-1], list) else ():
            if source.startswith(prefix) and source.endswith("/Name"):
                result[source[len(prefix):-5]] = row[1]
    return result


DEFENCE_CATEGORIES = {"Body Armours", "Gloves", "Boots", "Helmets"}


def defence_mask(item):
    properties = item.get("properties", {})
    mask = sum(bit for key, bit in (("armour", 1), ("evasion", 2), ("energy_shield", 4))
               if (properties.get(key) or {}).get("max", 0) > 0)
    if mask:
        return mask
    for tag in item.get("tags", []):
        parts = tag.removesuffix("_armour").split("_")
        if tag.endswith("_armour") and all(p in ("str", "dex", "int") for p in parts):
            return sum(bit for attr, bit in (("str", 1), ("dex", 2), ("int", 4)) if attr in parts)
    return 0


def generate(resources, base_items=None):
    folder = resources / "mod_categories"
    local = read(resources / "autocraft/i18n/ru.json")
    index = read(folder / "base_index.min.json")
    en, ru = names(resources, "en"), names(resources, "ru")
    result = {"format": 1, "categories": {}}
    defences = ({key: defence_mask(item) for key, item in read(base_items).items()
                 if index.get(key) in DEFENCE_CATEGORIES}
                if base_items else read(Path(__file__).with_name("base_defences.json")))
    for path in sorted(folder.glob("*.json")):
        if path.name == "base_index.min.json":
            continue
        data = read(path)
        cat = data["category"]
        entry = {"ru": local["categories"].get(cat, cat), "bases": {}, "mods": {}}
        result["categories"][cat] = entry
        for base, category in sorted(index.items()):
            if category == cat:
                short = base.rsplit("/", 1)[-1]
                entry["bases"][base] = [en.get(base, short), ru.get(base, en.get(base, short))]
        if cat in DEFENCE_CATEGORIES:
            entry["defences"] = {base: defences.get(base, 0) for base in entry["bases"]}
        for section in ("prefixes", "suffixes", "essenceOnlyPrefixes", "essenceOnlySuffixes", "runePrefixes", "runeSuffixes"):
            for mod in data.get(section, []):
                if not mod["tiers"]:
                    continue
                signature = [mod.get(k) for k in ("affix", "family", "statKeys", "raw", "rune", "radiusJewelType", "sign")]
                key = hashlib.sha256(json.dumps(signature, ensure_ascii=False).encode()).hexdigest()[:20]
                rows = mod["tiers"]
                translated = next((local["mods"][str(t["hash32"])]["text"] for t in rows if str(t["hash32"]) in local["mods"]), RU_FALLBACK.get(mod["text"], mod["text"]))
                text = [mod["text"], translated]
                if mod.get("rune"):
                    rune = mod["rune"]
                    text = [text[0] + " · " + rune, text[1] + " · " + local["runes"].get(rune, rune)]
                block = entry["mods"].setdefault(key, {"text": text, "tiers": {}, "stats": mod["statKeys"], "affix": mod["affix"]})
                for t in rows:
                    names_for_tier = [t.get("name", "")] + list(local["affixes"].get(str(t["hash32"]), []))
                    block["tiers"][t["id"]] = [t["tier"], t["hash32"], names_for_tier, t.get("values", [])[:2]]
        by_label = {}
        for mod in entry["mods"].values():
            by_label.setdefault(mod["text"][0], []).append(mod)
        for duplicates in by_label.values():
            if len(duplicates) < 2:
                continue
            for mod in duplicates:
                affix = mod["affix"]
                mod["text"][0] += " · " + affix
                mod["text"][1] += " · " + {"prefix": "префикс", "suffix": "суффикс"}.get(affix, affix)
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("resources", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--base-items", type=Path, help="Override the bundled defence map with a full base-item export")
    args = parser.parse_args()
    catalog = generate(args.resources, args.base_items)
    args.output.write_text(json.dumps(catalog, ensure_ascii=False, separators=(",", ":")), encoding="utf-8")
    cats = catalog["categories"]
    print(len(cats), "categories,", sum(len(c["bases"]) for c in cats.values()), "bases,", sum(len(c["mods"]) for c in cats.values()), "category/mod combinations")
