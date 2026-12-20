# Fast start pack

Client-compatible campaign data mod. One folder combines a menu label, campaign timing and an escape bonus rule across all three Stage 1 Luau phases. It has no control script, textures or extra dependencies.

## Use

Set `BOF3_DISC` and run the following command from the checkout root.

```sh
make run ARGS="--mod games/bof3/packs/fast_start"
```

Edit a script and press **F6** to reload the selection. Add `--vanilla` to ignore selected packs. A `.pk4` with the same files at its root works too. Copy this folder to start another campaign data pack. Keep `type = "mod"` and omit `scripts/control.luau`.

## Stages

| File | Phase | Contribution |
| --- | --- | --- |
| `scripts/data.luau` | `data` | Declares `timing/campaign` with quick values and `menu_label/command.quit` = `Done`. |
| `scripts/data-updates.luau` | `data-updates` | Patches `title_banner`, `repeat_delay` and the final label `Exit`. |
| `scripts/data-final-fixes.luau` | `data-final-fixes` | Computes and extends `combat_formula/escape` from strict Luau functions. |

## Final values and defaults

Omitted timing fields keep game defaults. Use whole numbers. Only `reward_duration` accepts zero in a timing record.

| Record | Field | Default | This pack |
| --- | --- | ---: | ---: |
| `menu_label/command.quit` | `text` | `Quit` | `Exit` |
| `timing/campaign` | `title_banner` | 360 | 120 |
| `timing/campaign` | `title_prompt` | 900 | 900 (omitted) |
| `timing/campaign` | `repeat_delay` | 12 | 4 |
| `timing/campaign` | `repeat_interval` | 3 | 2 |
| `timing/campaign` | `reward_duration` | 30 | 0 |

`combat_formula/escape` adds a bonus to the agility escape result. Attempt 2 and low HP select the matching value. Each must be a whole number from 0 to 64.

| Escape bonus | Built-in default | This pack |
| --- | ---: | ---: |
| First attempt | 0 | 1 |
| Second attempt | 8 | 12 |
| First attempt, low HP | 8 | 5 |
| Second attempt, low HP | 16 | 16 |

Command labels fit 4 characters of ASCII letters, digits and spaces with at least one letter or digit. For example, change `text` in `scripts/data-updates.luau` to `Back` and press **F6**.
