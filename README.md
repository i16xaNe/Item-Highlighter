# Item Highlighter

Item Highlighter is a Windows x64 plugin for PoE 2 Fixer. It highlights items that match your active profile in the inventory, stash, and vendor windows. It supports English and Russian in the game and settings.

Set rarity to **Unique** to choose a named item and filter its rolls. The catalog pairs [PoE2DB unique items](https://poe2db.tw/us/Unique_item) with modifier IDs from [RePoE](https://repoe-fork.github.io/).

Open **Ground uniques** to choose which unique drops to track for the active profile. Their names appear on the ground, including on unidentified drops that Fixer recognizes. Drop notifications point toward each item until pickup. You can turn notifications off, adjust their size, or hold Shift and drag one to move them. The move key is configurable.

## Install

Download the Windows x64 ZIP from the [latest release](https://github.com/i16xaNe/Item-Highlighter/releases/latest). Close Fixer, extract the included `ItemHighlighter` folder into `Fixer\Plugins`, and restart Fixer. Profiles are stored in the plugin's `config\profiles.json` file.

## Build

Use the x64 Developer PowerShell for Visual Studio 2022 with MSVC and the Windows SDK. Pass the `POEFixer` folder from the [Fixer SDK example](https://github.com/POEFixer/ExamplePlugin/tree/84ac5ccfb3f9f06c259e38c684bf5d9b834e0204) to the build script.

```powershell
.\build.ps1 -Sdk 'C:\SDK\ExamplePlugin\POEFixer'
```

The script writes the DLL and catalog to `build/<plugin-version>/`. Use `-Out` to choose another folder.

To regenerate the bundled catalog, use Fixer's resources and the PoE 2 `base_items.min.json` and `mods.min.json` exports from [RePoE](https://repoe-fork.github.io/).

```powershell
python .\src\make_catalog.py 'C:\Fixer\Resources' .\catalog.json --base-items .\base_items.min.json --mods .\mods.min.json
```
