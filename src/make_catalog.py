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


def add_mod_pools(entry, items, mod_tags, mods):
    bases_by_tags = {}
    for path in entry["bases"]:
        bases_by_tags.setdefault(frozenset(items[path]["tags"]), []).append(path)
    pools = {}
    for tags, paths in bases_by_tags.items():
        allowed = []
        for key, block in entry["mods"].items():
            active_tags = tags | mod_tags[key]
            if any(next((w["weight"] for w in mods[id]["spawn_weights"]
                         if w["tag"] in active_tags), 0) > 0 for id in block["tiers"]):
                allowed.append(key)
        pools.setdefault(tuple(allowed), []).extend(paths)
    entry["pools"] = [{"bases": paths, "mods": keys} for keys, paths in pools.items()]


def generate(resources, base_items, mod_export):
    folder = resources / "mod_categories"
    local = read(resources / "autocraft/i18n/ru.json")
    index = read(folder / "base_index.min.json")
    en, ru = names(resources, "en"), names(resources, "ru")
    result = {"format": 2, "categories": {}}
    items, mods = read(base_items), read(mod_export)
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
            entry["defences"] = {base: defence_mask(items[base]) for base in entry["bases"]}
        mod_tags = {}
        for section in ("prefixes", "suffixes", "essenceOnlyPrefixes", "essenceOnlySuffixes", "runePrefixes", "runeSuffixes"):
            for mod in data.get(section, []):
                if not mod["tiers"]:
                    continue
                signature = [mod.get(k) for k in ("affix", "family", "statKeys", "raw", "rune", "radiusJewelType", "sign")]
                key = hashlib.sha256(json.dumps(signature, ensure_ascii=False).encode()).hexdigest()[:20]
                tags = mod_tags.setdefault(key, set())
                if mod.get("runeTag"):
                    tags.add(mod["runeTag"])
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
        add_mod_pools(entry, items, mod_tags, mods)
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
    parser.add_argument("--base-items", required=True, type=Path, help="RePoE PoE 2 base_items export")
    parser.add_argument("--mods", required=True, type=Path, help="RePoE PoE 2 mods export")
    args = parser.parse_args()
    catalog = generate(args.resources, args.base_items, args.mods)
    args.output.write_text(json.dumps(catalog, ensure_ascii=False, separators=(",", ":")), encoding="utf-8")
    cats = catalog["categories"]
    print(len(cats), "categories,", sum(len(c["bases"]) for c in cats.values()), "bases,", sum(len(c["mods"]) for c in cats.values()), "category/mod combinations")
