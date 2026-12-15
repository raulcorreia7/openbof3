# OpenBOF Complete Mechanically Generated Rewrite Leaves (`REWRITE_LEAVES.md`)

**Unit / Retail-Decoder Parity: 974 / 974 leaves** · **Interactive Playable Runtime: 753 / 974 leaves** (back to 50-family dashboard: [`REWRITE.md`](REWRITE.md))

## RW-01

**Boot sequence & frontend state machine** — Unit/Decoder: `14 / 14` · Interactive Playable: `14 / 14` · Closure: `Individual` · Parity test: `bof3_boot_title_parity_test`

| Leaf ID | Kind | Decomp Reference | Unit / Decoder Status | Interactive Runtime | Parity Test |
| --- | --- | --- | --- | --- | --- |
| `RW-01.001` | `engine_module` | `decomp/src/engine/state/mode/game_action_requests.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boot_title_controls + bof3_client_field_traversal` |
| `RW-01.002` | `engine_module` | `decomp/src/engine/state/mode/game_area_change.c` | Unit/Decoder Tested | Interactive Playable | `bof3_scenario_dialogue_menus_parity + bof3_client_boot_title_controls + bof3_client_boot_title_controls` |
| `RW-01.003` | `engine_module` | `decomp/src/engine/state/mode/game_frame.c` | Unit/Decoder Tested | Interactive Playable | `bof3_scenario_dialogue_menus_parity + bof3_client_boot_title_controls + bof3_client_boot_title_controls` |
| `RW-01.004` | `engine_module` | `decomp/src/engine/state/mode/game_requests.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boot_title_controls + bof3_client_field_traversal` |
| `RW-01.005` | `engine_module` | `decomp/src/engine/state/mode/game_update.c` | Unit/Decoder Tested | Interactive Playable | `bof3_scenario_dialogue_menus_parity + bof3_client_boot_title_controls + bof3_client_boot_title_controls` |
| `RW-01.006` | `engine_module` | `decomp/src/engine/sys/boot/boot.c` | Unit/Decoder Tested | Interactive Playable | `bof3_scenario_dialogue_menus_parity + bof3_client_boot_title_controls + bof3_client_boot_title_controls` |
| `RW-01.007` | `engine_module` | `decomp/src/engine/sys/boot/sys_copy_bytes.c` | Unit/Decoder Tested | Interactive Playable | `bof3_scenario_dialogue_menus_parity + bof3_client_boot_title_controls + bof3_client_boot_title_controls` |
| `RW-01.008` | `engine_module` | `decomp/src/engine/sys/boot/sys_copy_string.c` | Unit/Decoder Tested | Interactive Playable | `bof3_scenario_dialogue_menus_parity + bof3_client_boot_title_controls + bof3_client_boot_title_controls` |
| `RW-01.009` | `engine_module` | `decomp/src/engine/sys/boot/sys_frontend.c` | Unit/Decoder Tested | Interactive Playable | `bof3_scenario_dialogue_menus_parity + bof3_client_boot_title_controls + bof3_client_boot_title_controls` |
| `RW-01.010` | `engine_module` | `decomp/src/engine/sys/boot/sys_load_exe.c` | Unit/Decoder Tested | Interactive Playable | `bof3_scenario_dialogue_menus_parity + bof3_client_boot_title_controls + bof3_client_boot_title_controls` |
| `RW-01.011` | `engine_module` | `decomp/src/engine/sys/boot/sys_scratchpad.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boot_title_controls + bof3_client_field_traversal` |
| `RW-01.012` | `engine_module` | `decomp/src/engine/sys/boot/sys_show_file_not_found.c` | Unit/Decoder Tested | Interactive Playable | `bof3_scenario_dialogue_menus_parity + bof3_client_boot_title_controls + bof3_client_boot_title_controls` |
| `RW-01.013` | `engine_module` | `decomp/src/engine/sys/math/math_swap_vectors.c` | Unit/Decoder Tested | Interactive Playable | `bof3_scenario_dialogue_menus_parity + bof3_client_boot_title_controls + bof3_client_boot_title_controls` |
| `RW-01.014` | `engine_module` | `decomp/src/engine/sys/math/math_vector.c` | Unit/Decoder Tested | Interactive Playable | `bof3_scenario_dialogue_menus_parity + bof3_client_boot_title_controls + bof3_client_boot_title_controls` |

## RW-02

**Title screen, New Game & Name Entry** — Unit/Decoder: `10 / 10` · Interactive Playable: `10 / 10` · Closure: `Individual` · Parity test: `bof3_boot_title_parity_test`

| Leaf ID | Kind | Decomp Reference | Unit / Decoder Status | Interactive Runtime | Parity Test |
| --- | --- | --- | --- | --- | --- |
| `RW-02.001` | `menu_module` | `decomp/src/overlays/menu/start/08/menu_name_entry.c` | Unit/Decoder Tested | Interactive Playable | `bof3_scenario_dialogue_menus_parity + bof3_client_boot_title_controls + bof3_client_boot_title_controls` |
| `RW-02.002` | `menu_module` | `decomp/src/overlays/menu/start/08/menu_name_entry_screen.c` | Unit/Decoder Tested | Interactive Playable | `bof3_scenario_dialogue_menus_parity + bof3_client_boot_title_controls + bof3_client_boot_title_controls` |
| `RW-02.003` | `menu_module` | `decomp/src/overlays/menu/start/08/menu_new_game.c` | Unit/Decoder Tested | Interactive Playable | `bof3_scenario_dialogue_menus_parity + bof3_client_boot_title_controls + bof3_client_boot_title_controls` |
| `RW-02.004` | `menu_module` | `decomp/src/overlays/menu/start/08/new_game_characters.c` | Unit/Decoder Tested | Interactive Playable | `bof3_scenario_dialogue_menus_parity + bof3_client_boot_title_controls + bof3_client_boot_title_controls` |
| `RW-02.005` | `title_module` | `decomp/src/overlays/title/game/01/frontend.c` | Unit/Decoder Tested | Interactive Playable | `bof3_scenario_dialogue_menus_parity + bof3_client_boot_title_controls + bof3_client_boot_title_controls` |
| `RW-02.006` | `title_module` | `decomp/src/overlays/title/game/01/title_data.c` | Unit/Decoder Tested | Interactive Playable | `bof3_scenario_dialogue_menus_parity + bof3_client_boot_title_controls + bof3_client_boot_title_controls` |
| `RW-02.007` | `title_module` | `decomp/src/overlays/title/game/01/title_draw.c` | Unit/Decoder Tested | Interactive Playable | `bof3_scenario_dialogue_menus_parity + bof3_client_boot_title_controls + bof3_client_boot_title_controls` |
| `RW-02.008` | `title_module` | `decomp/src/overlays/title/game/01/title_selection.c` | Unit/Decoder Tested | Interactive Playable | `bof3_scenario_dialogue_menus_parity + bof3_client_boot_title_controls + bof3_client_boot_title_controls` |
| `RW-02.009` | `title_module` | `decomp/src/overlays/title/game/01/title_update_start_button.c` | Unit/Decoder Tested | Interactive Playable | `bof3_scenario_dialogue_menus_parity + bof3_client_boot_title_controls + bof3_client_boot_title_controls` |
| `RW-02.010` | `title_module` | `decomp/src/overlays/title/game/01/title_wait_fade.c` | Unit/Decoder Tested | Interactive Playable | `bof3_scenario_dialogue_menus_parity + bof3_client_boot_title_controls + bof3_client_boot_title_controls` |

## RW-03

**Input mapping, button repeat & action bindings** — Unit/Decoder: `2 / 2` · Interactive Playable: `2 / 2` · Closure: `Individual` · Parity test: `bof3_input_repeat_parity_test`

| Leaf ID | Kind | Decomp Reference | Unit / Decoder Status | Interactive Runtime | Parity Test |
| --- | --- | --- | --- | --- | --- |
| `RW-03.001` | `engine_module` | `decomp/src/engine/input/pad/input_repeated_buttons.c` | Unit/Decoder Tested | Interactive Playable | `bof3_scenario_dialogue_menus_parity + engine_client_platform + bof3_client_boot_title_controls` |
| `RW-03.002` | `engine_module` | `decomp/src/engine/state/mode/game_read_command.c` | Unit/Decoder Tested | Interactive Playable | `bof3_scenario_dialogue_menus_parity + engine_client_platform + bof3_client_boot_title_controls` |

## RW-04

**Global flags, scenario progress & script variables** — Unit/Decoder: `5 / 5` · Interactive Playable: `5 / 5` · Closure: `Individual` · Parity test: `bof3_flags_progress_parity_test`

| Leaf ID | Kind | Decomp Reference | Unit / Decoder Status | Interactive Runtime | Parity Test |
| --- | --- | --- | --- | --- | --- |
| `RW-04.001` | `engine_module` | `decomp/src/engine/state/progress/game_is_scenario_at_most.c` | Unit/Decoder Tested | Interactive Playable | `bof3_scenario_dialogue_menus_parity + bof3_diary + bof3_client_boot_title_controls` |
| `RW-04.002` | `engine_module` | `decomp/src/engine/state/progress/game_placement_test.c` | Unit/Decoder Tested | Interactive Playable | `bof3_scenario_dialogue_menus_parity + bof3_diary + bof3_client_boot_title_controls` |
| `RW-04.003` | `engine_module` | `decomp/src/engine/state/progress/game_scenario_tests.c` | Unit/Decoder Tested | Interactive Playable | `bof3_scenario_dialogue_menus_parity + bof3_diary + bof3_client_boot_title_controls` |
| `RW-04.004` | `engine_module` | `decomp/src/engine/state/progress/game_script_vars.c` | Unit/Decoder Tested | Interactive Playable | `bof3_scenario_dialogue_menus_parity + bof3_diary + bof3_client_boot_title_controls` |
| `RW-04.005` | `engine_module` | `decomp/src/engine/sys/flags/flags.c` | Unit/Decoder Tested | Interactive Playable | `bof3_scenario_dialogue_menus_parity + bof3_diary + bof3_client_boot_title_controls` |

## RW-05

**Game clock, play timer & fade/lock transitions** — Unit/Decoder: `2 / 2` · Interactive Playable: `2 / 2` · Closure: `Individual` · Parity test: `bof3_clock_fade_parity_test`

| Leaf ID | Kind | Decomp Reference | Unit / Decoder Status | Interactive Runtime | Parity Test |
| --- | --- | --- | --- | --- | --- |
| `RW-05.001` | `engine_module` | `decomp/src/engine/state/mode/game_clock.c` | Unit/Decoder Tested | Interactive Playable | `bof3_scenario_dialogue_menus_parity + bof3_client_boot_title_controls` |
| `RW-05.002` | `engine_module` | `decomp/src/engine/state/mode/game_fade.c` | Unit/Decoder Tested | Interactive Playable | `bof3_scenario_dialogue_menus_parity + bof3_client_boot_title_controls` |

## RW-06

**Scene dispatch (inn, gene-found, chapter advance, return points)** — Unit/Decoder: `11 / 11` · Interactive Playable: `3 / 11` · Closure: `Individual` · Parity test: `bof3_scene_dispatch_parity_test`

| Leaf ID | Kind | Decomp Reference | Unit / Decoder Status | Interactive Runtime | Parity Test |
| --- | --- | --- | --- | --- | --- |
| `RW-06.001` | `engine_module` | `decomp/src/engine/state/scene/scene_event.c` | Unit/Decoder Tested | Not Yet Wired | `bof3_scenario_dialogue_menus_parity + bof3_client_boot_title_controls + bof3_client_gene` |
| `RW-06.002` | `engine_module` | `decomp/src/engine/state/scene/scene_object.c` | Unit/Decoder Tested | Not Yet Wired | `bof3_scenario_dialogue_menus_parity + bof3_client_boot_title_controls + bof3_client_gene` |
| `RW-06.003` | `engine_module` | `decomp/src/engine/state/scene/scene_request_chapter_advance.c` | Unit/Decoder Tested | Interactive Playable | `bof3_scenario_dialogue_menus_parity + bof3_client_boot_title_controls + bof3_client_gene` |
| `RW-06.004` | `engine_module` | `decomp/src/engine/state/scene/scene_return_point.c` | Unit/Decoder Tested | Not Yet Wired | `bof3_scenario_dialogue_menus_parity + bof3_client_boot_title_controls + bof3_client_gene` |
| `RW-06.005` | `engine_module` | `decomp/src/engine/state/scene/scene_run_gene_found.c` | Unit/Decoder Tested | Interactive Playable | `bof3_scenario_dialogue_menus_parity + bof3_client_boot_title_controls + bof3_client_gene` |
| `RW-06.006` | `engine_module` | `decomp/src/engine/state/scene/scene_run_inn.c` | Unit/Decoder Tested | Interactive Playable | `bof3_scenario_dialogue_menus_parity + bof3_client_boot_title_controls + bof3_client_gene` |
| `RW-06.007` | `engine_module` | `decomp/src/engine/state/scene/scene_run_mine_entry.c` | Unit/Decoder Tested | Not Yet Wired | `bof3_scenario_dialogue_menus_parity + bof3_client_boot_title_controls + bof3_client_gene` |
| `RW-06.008` | `engine_module` | `decomp/src/engine/state/scene/scene_run_scenario.c` | Unit/Decoder Tested | Not Yet Wired | `bof3_scenario_dialogue_menus_parity + bof3_client_boot_title_controls + bof3_client_gene` |
| `RW-06.009` | `engine_module` | `decomp/src/engine/state/scene/scene_setup_party.c` | Unit/Decoder Tested | Not Yet Wired | `bof3_scenario_dialogue_menus_parity + bof3_client_boot_title_controls + bof3_client_gene` |
| `RW-06.010` | `engine_module` | `decomp/src/engine/state/scene/scene_start.c` | Unit/Decoder Tested | Not Yet Wired | `bof3_scenario_dialogue_menus_parity + bof3_client_boot_title_controls + bof3_client_gene` |
| `RW-06.011` | `engine_module` | `decomp/src/engine/state/scene/scene_toggle_lock.c` | Unit/Decoder Tested | Not Yet Wired | `bof3_scenario_dialogue_menus_parity + bof3_client_boot_title_controls + bof3_client_gene` |

## RW-07

**Disc/EMI archive streaming & LZ77 decompression** — Unit/Decoder: `19 / 19` · Interactive Playable: `19 / 19` · Closure: `Individual` · Parity test: `games_bof3_legacy_test`

| Leaf ID | Kind | Decomp Reference | Unit / Decoder Status | Interactive Runtime | Parity Test |
| --- | --- | --- | --- | --- | --- |
| `RW-07.001` | `engine_module` | `decomp/src/engine/cd/drive/cd_idle.c` | Unit/Decoder Tested | Interactive Playable | `games_bof3_legacy + games_bof3_areas_enumerating_parity` |
| `RW-07.002` | `engine_module` | `decomp/src/engine/cd/drive/cd_on_pause.c` | Unit/Decoder Tested | Interactive Playable | `games_bof3_legacy + games_bof3_areas_enumerating_parity` |
| `RW-07.003` | `engine_module` | `decomp/src/engine/cd/drive/cd_on_read.c` | Unit/Decoder Tested | Interactive Playable | `games_bof3_legacy + games_bof3_areas_enumerating_parity` |
| `RW-07.004` | `engine_module` | `decomp/src/engine/cd/drive/cd_on_ready.c` | Unit/Decoder Tested | Interactive Playable | `games_bof3_legacy + games_bof3_areas_enumerating_parity` |
| `RW-07.005` | `engine_module` | `decomp/src/engine/cd/drive/cd_on_seek.c` | Unit/Decoder Tested | Interactive Playable | `games_bof3_legacy + games_bof3_areas_enumerating_parity` |
| `RW-07.006` | `engine_module` | `decomp/src/engine/cd/drive/cd_on_sync.c` | Unit/Decoder Tested | Interactive Playable | `games_bof3_legacy + games_bof3_areas_enumerating_parity` |
| `RW-07.007` | `engine_module` | `decomp/src/engine/cd/drive/cd_pause.c` | Unit/Decoder Tested | Interactive Playable | `games_bof3_legacy + games_bof3_areas_enumerating_parity` |
| `RW-07.008` | `engine_module` | `decomp/src/engine/cd/drive/cd_read.c` | Unit/Decoder Tested | Interactive Playable | `games_bof3_legacy + games_bof3_areas_enumerating_parity` |
| `RW-07.009` | `engine_module` | `decomp/src/engine/cd/drive/cd_seek.c` | Unit/Decoder Tested | Interactive Playable | `games_bof3_legacy + games_bof3_areas_enumerating_parity` |
| `RW-07.010` | `engine_module` | `decomp/src/engine/cd/drive/cd_set_speed.c` | Unit/Decoder Tested | Interactive Playable | `games_bof3_legacy + games_bof3_areas_enumerating_parity` |
| `RW-07.011` | `engine_module` | `decomp/src/engine/cd/drive/cd_update.c` | Unit/Decoder Tested | Interactive Playable | `games_bof3_legacy + games_bof3_areas_enumerating_parity` |
| `RW-07.012` | `engine_module` | `decomp/src/engine/cd/lz77/lz77_decode_begin.c` | Unit/Decoder Tested | Interactive Playable | `games_bof3_legacy + games_bof3_areas_enumerating_parity` |
| `RW-07.013` | `engine_module` | `decomp/src/engine/cd/lz77/lz77_decode_step.c` | Unit/Decoder Tested | Interactive Playable | `games_bof3_legacy + games_bof3_areas_enumerating_parity` |
| `RW-07.014` | `engine_module` | `decomp/src/engine/emi/loader/emi.c` | Unit/Decoder Tested | Interactive Playable | `games_bof3_legacy + games_bof3_areas_enumerating_parity` |
| `RW-07.015` | `engine_module` | `decomp/src/engine/emi/loader/emi_do_nothing.c` | Unit/Decoder Tested | Interactive Playable | `games_bof3_legacy + games_bof3_areas_enumerating_parity` |
| `RW-07.016` | `engine_module` | `decomp/src/engine/emi/loader/emi_party_load.c` | Unit/Decoder Tested | Interactive Playable | `games_bof3_legacy + games_bof3_areas_enumerating_parity` |
| `RW-07.017` | `engine_module` | `decomp/src/engine/slus/LZ77_CopyBytes.c` | Unit/Decoder Tested | Interactive Playable | `games_bof3_legacy + games_bof3_areas_enumerating_parity` |
| `RW-07.018` | `engine_module` | `decomp/src/engine/slus/LZ77_RestoreRegisters.c` | Unit/Decoder Tested | Interactive Playable | `games_bof3_legacy + games_bof3_areas_enumerating_parity` |
| `RW-07.019` | `engine_module` | `decomp/src/engine/slus/cd_emi_handlers.c` | Unit/Decoder Tested | Interactive Playable | `games_bof3_legacy + games_bof3_areas_enumerating_parity` |

## RW-08

**Area maps, cell meshes, textures & palettes adapter** — Unit/Decoder: `15 / 15` · Interactive Playable: `15 / 15` · Closure: `Bulk Enumerating` · Parity test: `games_bof3_legacy_test`

| Leaf ID | Kind | Decomp Reference | Unit / Decoder Status | Interactive Runtime | Parity Test |
| --- | --- | --- | --- | --- | --- |
| `RW-08.001` | `engine_module` | `decomp/src/engine/area/map/area_cell_corners.c` | Unit/Decoder Tested | Interactive Playable | `games_bof3_legacy + games_bof3_areas_enumerating_parity` |
| `RW-08.002` | `engine_module` | `decomp/src/engine/area/map/area_cell_draw_ring.c` | Unit/Decoder Tested | Interactive Playable | `games_bof3_legacy + games_bof3_areas_enumerating_parity` |
| `RW-08.003` | `engine_module` | `decomp/src/engine/area/map/area_cell_get_code.c` | Unit/Decoder Tested | Interactive Playable | `games_bof3_legacy + games_bof3_areas_enumerating_parity` |
| `RW-08.004` | `engine_module` | `decomp/src/engine/area/map/area_cell_load_column_next.c` | Unit/Decoder Tested | Interactive Playable | `games_bof3_legacy + games_bof3_areas_enumerating_parity` |
| `RW-08.005` | `engine_module` | `decomp/src/engine/area/map/area_cell_load_column_prev.c` | Unit/Decoder Tested | Interactive Playable | `games_bof3_legacy + games_bof3_areas_enumerating_parity` |
| `RW-08.006` | `engine_module` | `decomp/src/engine/area/map/area_cell_load_rows_next.c` | Unit/Decoder Tested | Interactive Playable | `games_bof3_legacy + games_bof3_areas_enumerating_parity` |
| `RW-08.007` | `engine_module` | `decomp/src/engine/area/map/area_cell_load_rows_prev.c` | Unit/Decoder Tested | Interactive Playable | `games_bof3_legacy + games_bof3_areas_enumerating_parity` |
| `RW-08.008` | `engine_module` | `decomp/src/engine/area/map/area_cell_reset_packet_lists.c` | Unit/Decoder Tested | Interactive Playable | `games_bof3_legacy + games_bof3_areas_enumerating_parity` |
| `RW-08.009` | `engine_module` | `decomp/src/engine/area/map/area_cell_sort_packets.c` | Unit/Decoder Tested | Interactive Playable | `games_bof3_legacy + games_bof3_areas_enumerating_parity` |
| `RW-08.010` | `engine_module` | `decomp/src/engine/area/map/area_cell_tiles.c` | Unit/Decoder Tested | Interactive Playable | `games_bof3_legacy + games_bof3_areas_enumerating_parity` |
| `RW-08.011` | `engine_module` | `decomp/src/engine/area/map/area_cell_upload.c` | Unit/Decoder Tested | Interactive Playable | `games_bof3_legacy + games_bof3_areas_enumerating_parity` |
| `RW-08.012` | `engine_module` | `decomp/src/engine/area/map/area_draw_parts.c` | Unit/Decoder Tested | Interactive Playable | `games_bof3_areas_enumerating_parity + bof3_client_rendering_media_parity` |
| `RW-08.013` | `engine_module` | `decomp/src/engine/area/map/area_run_cell_hook.c` | Unit/Decoder Tested | Interactive Playable | `games_bof3_areas_enumerating_parity + bof3_client_rendering_media_parity` |
| `RW-08.014` | `engine_module` | `decomp/src/engine/area/map/area_scene_draw.c` | Unit/Decoder Tested | Interactive Playable | `games_bof3_legacy + games_bof3_areas_enumerating_parity` |
| `RW-08.015` | `engine_module` | `decomp/src/engine/area/map/area_sprite_draw.c` | Unit/Decoder Tested | Interactive Playable | `games_bof3_legacy + games_bof3_areas_enumerating_parity` |

## RW-09

**Retail tables (items, abilities, enemies, shops, encounters) adapter** — Unit/Decoder: `20 / 20` · Interactive Playable: `19 / 20` · Closure: `Bulk Enumerating` · Parity test: `bof3_tables_parity_test`

| Leaf ID | Kind | Decomp Reference | Unit / Decoder Status | Interactive Runtime | Parity Test |
| --- | --- | --- | --- | --- | --- |
| `RW-09.001` | `engine_module` | `decomp/src/engine/game/00/area_run_setup_branch_data.c` | Unit/Decoder Tested | Interactive Playable | `games_bof3_retail_tables_parity + bof3_rpg_systems_parity` |
| `RW-09.002` | `engine_module` | `decomp/src/engine/game/00/area_run_setup_chain_body_data.c` | Unit/Decoder Tested | Interactive Playable | `games_bof3_retail_tables_parity + bof3_rpg_systems_parity` |
| `RW-09.003` | `engine_module` | `decomp/src/engine/game/00/area_run_setup_record_data.c` | Unit/Decoder Tested | Interactive Playable | `games_bof3_retail_tables_parity + bof3_rpg_systems_parity` |
| `RW-09.004` | `engine_module` | `decomp/src/engine/game/00/area_skip_setup_branch_data.c` | Unit/Decoder Tested | Interactive Playable | `games_bof3_retail_tables_parity + bof3_rpg_systems_parity` |
| `RW-09.005` | `engine_module` | `decomp/src/engine/game/00/area_skip_setup_chain_body_data.c` | Unit/Decoder Tested | Interactive Playable | `games_bof3_retail_tables_parity + bof3_rpg_systems_parity` |
| `RW-09.006` | `engine_module` | `decomp/src/engine/game/00/area_skip_setup_if_chain_data.c` | Unit/Decoder Tested | Interactive Playable | `games_bof3_retail_tables_parity + bof3_rpg_systems_parity` |
| `RW-09.007` | `engine_module` | `decomp/src/engine/game/00/data.c` | Unit/Decoder Tested | Not Yet Wired | `games_bof3_retail_tables_parity + bof3_rpg_systems_parity` |
| `RW-09.008` | `engine_module` | `decomp/src/engine/game/00/game_reward_zenny_format.c` | Unit/Decoder Tested | Interactive Playable | `games_bof3_retail_tables_parity + bof3_rpg_systems_parity` |
| `RW-09.009` | `engine_module` | `decomp/src/engine/slus/SquareRoot0_ReturnZero.c` | Unit/Decoder Tested | Interactive Playable | `games_bof3_retail_tables_parity + bof3_rpg_systems_parity` |
| `RW-09.010` | `engine_module` | `decomp/src/engine/slus/data_80149F9C.c` | Unit/Decoder Tested | Interactive Playable | `games_bof3_retail_tables_parity + bof3_rpg_systems_parity` |
| `RW-09.011` | `engine_module` | `decomp/src/engine/slus/data_8014AAB8.c` | Unit/Decoder Tested | Interactive Playable | `games_bof3_retail_tables_parity + bof3_rpg_systems_parity` |
| `RW-09.012` | `table` | `table:abilities (sdk/content/src/retail/abilities.cpp)` | Unit/Decoder Tested | Interactive Playable | `games_bof3_retail_tables_parity + bof3_rpg_systems_parity` |
| `RW-09.013` | `table` | `table:dragon_genes (overlays/battle/battle/15/battle_gene_menu.c)` | Unit/Decoder Tested | Interactive Playable | `games_bof3_retail_tables_parity + bof3_rpg_systems_parity` |
| `RW-09.014` | `table` | `table:encounters (sdk/content/src/retail/encounters.cpp)` | Unit/Decoder Tested | Interactive Playable | `games_bof3_retail_tables_parity + bof3_rpg_systems_parity` |
| `RW-09.015` | `table` | `table:enemies (overlays/battle/battle/15/battle_enemy_records.c)` | Unit/Decoder Tested | Interactive Playable | `games_bof3_retail_tables_parity + bof3_rpg_systems_parity` |
| `RW-09.016` | `table` | `table:equipment (weapons/armor/accessories, sdk/content/src/retail/records.cpp)` | Unit/Decoder Tested | Interactive Playable | `games_bof3_retail_tables_parity + bof3_rpg_systems_parity` |
| `RW-09.017` | `table` | `table:fishing_catalog (overlays/area/area030/04/data.c)` | Unit/Decoder Tested | Interactive Playable | `games_bof3_retail_tables_parity + bof3_rpg_systems_parity` |
| `RW-09.018` | `table` | `table:items (SLUS + sdk/content/src/retail/records.cpp)` | Unit/Decoder Tested | Interactive Playable | `games_bof3_retail_tables_parity + bof3_rpg_systems_parity` |
| `RW-09.019` | `table` | `table:masters (overlays/menu/sisyou/00/master_stock.c)` | Unit/Decoder Tested | Interactive Playable | `games_bof3_retail_tables_parity + bof3_rpg_systems_parity` |
| `RW-09.020` | `table` | `table:shops (overlays/menu/shop/00/shop.c + shop_data_2.c)` | Unit/Decoder Tested | Interactive Playable | `games_bof3_retail_tables_parity + bof3_rpg_systems_parity` |

## RW-10

**Retail script bytecode -> ScenarioIR / Luau lowerer** — Unit/Decoder: `1 / 1` · Interactive Playable: `1 / 1` · Closure: `Bulk Enumerating` · Parity test: `bof3_script_lowerer_parity_test`

| Leaf ID | Kind | Decomp Reference | Unit / Decoder Status | Interactive Runtime | Parity Test |
| --- | --- | --- | --- | --- | --- |
| `RW-10.001` | `adapter` | `decomp/src/engine/actor/script/` | Unit/Decoder Tested | Interactive Playable | `games_bof3_script_lowerer_parity + bof3_scenario_dialogue_menus_parity` |

## RW-11

**Area loading, cell ring streaming & 201 area transitions** — Unit/Decoder: `231 / 231` · Interactive Playable: `42 / 231` · Closure: `Bulk Enumerating` · Parity test: `bof3_areas_enumerating_parity_test`

| Leaf ID | Kind | Decomp Reference | Unit / Decoder Status | Interactive Runtime | Parity Test |
| --- | --- | --- | --- | --- | --- |
| `RW-11.001` | `area_overlay` | `decomp/src/overlays/area/area000/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.002` | `area_overlay` | `decomp/src/overlays/area/area001/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.003` | `area_overlay` | `decomp/src/overlays/area/area002/` | Unit/Decoder Tested | Interactive Playable | `bof3_areas_enumerating_parity_test` |
| `RW-11.004` | `area_overlay` | `decomp/src/overlays/area/area003/` | Unit/Decoder Tested | Interactive Playable | `bof3_areas_enumerating_parity_test` |
| `RW-11.005` | `area_overlay` | `decomp/src/overlays/area/area004/` | Unit/Decoder Tested | Interactive Playable | `bof3_areas_enumerating_parity_test` |
| `RW-11.006` | `area_overlay` | `decomp/src/overlays/area/area005/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.007` | `area_overlay` | `decomp/src/overlays/area/area006/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.008` | `area_overlay` | `decomp/src/overlays/area/area007/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.009` | `area_overlay` | `decomp/src/overlays/area/area008/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.010` | `area_overlay` | `decomp/src/overlays/area/area009/` | Unit/Decoder Tested | Interactive Playable | `bof3_areas_enumerating_parity_test` |
| `RW-11.011` | `area_overlay` | `decomp/src/overlays/area/area010/` | Unit/Decoder Tested | Interactive Playable | `bof3_areas_enumerating_parity_test` |
| `RW-11.012` | `area_overlay` | `decomp/src/overlays/area/area011/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.013` | `area_overlay` | `decomp/src/overlays/area/area012/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.014` | `area_overlay` | `decomp/src/overlays/area/area013/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.015` | `area_overlay` | `decomp/src/overlays/area/area014/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.016` | `area_overlay` | `decomp/src/overlays/area/area015/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.017` | `area_overlay` | `decomp/src/overlays/area/area017/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.018` | `area_overlay` | `decomp/src/overlays/area/area018/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.019` | `area_overlay` | `decomp/src/overlays/area/area019/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.020` | `area_overlay` | `decomp/src/overlays/area/area020/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.021` | `area_overlay` | `decomp/src/overlays/area/area021/` | Unit/Decoder Tested | Interactive Playable | `bof3_areas_enumerating_parity_test` |
| `RW-11.022` | `area_overlay` | `decomp/src/overlays/area/area022/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.023` | `area_overlay` | `decomp/src/overlays/area/area023/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.024` | `area_overlay` | `decomp/src/overlays/area/area024/` | Unit/Decoder Tested | Interactive Playable | `bof3_areas_enumerating_parity_test` |
| `RW-11.025` | `area_overlay` | `decomp/src/overlays/area/area025/` | Unit/Decoder Tested | Interactive Playable | `bof3_areas_enumerating_parity_test` |
| `RW-11.026` | `area_overlay` | `decomp/src/overlays/area/area026/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.027` | `area_overlay` | `decomp/src/overlays/area/area027/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.028` | `area_overlay` | `decomp/src/overlays/area/area028/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.029` | `area_overlay` | `decomp/src/overlays/area/area029/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.030` | `area_overlay` | `decomp/src/overlays/area/area031/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.031` | `area_overlay` | `decomp/src/overlays/area/area032/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.032` | `area_overlay` | `decomp/src/overlays/area/area033/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.033` | `area_overlay` | `decomp/src/overlays/area/area034/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.034` | `area_overlay` | `decomp/src/overlays/area/area035/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.035` | `area_overlay` | `decomp/src/overlays/area/area036/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.036` | `area_overlay` | `decomp/src/overlays/area/area037/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.037` | `area_overlay` | `decomp/src/overlays/area/area038/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.038` | `area_overlay` | `decomp/src/overlays/area/area039/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.039` | `area_overlay` | `decomp/src/overlays/area/area040/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.040` | `area_overlay` | `decomp/src/overlays/area/area041/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.041` | `area_overlay` | `decomp/src/overlays/area/area042/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.042` | `area_overlay` | `decomp/src/overlays/area/area043/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.043` | `area_overlay` | `decomp/src/overlays/area/area044/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.044` | `area_overlay` | `decomp/src/overlays/area/area045/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.045` | `area_overlay` | `decomp/src/overlays/area/area046/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.046` | `area_overlay` | `decomp/src/overlays/area/area047/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.047` | `area_overlay` | `decomp/src/overlays/area/area048/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.048` | `area_overlay` | `decomp/src/overlays/area/area049/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.049` | `area_overlay` | `decomp/src/overlays/area/area050/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.050` | `area_overlay` | `decomp/src/overlays/area/area051/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.051` | `area_overlay` | `decomp/src/overlays/area/area052/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.052` | `area_overlay` | `decomp/src/overlays/area/area053/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.053` | `area_overlay` | `decomp/src/overlays/area/area054/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.054` | `area_overlay` | `decomp/src/overlays/area/area055/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.055` | `area_overlay` | `decomp/src/overlays/area/area056/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.056` | `area_overlay` | `decomp/src/overlays/area/area057/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.057` | `area_overlay` | `decomp/src/overlays/area/area058/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.058` | `area_overlay` | `decomp/src/overlays/area/area059/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.059` | `area_overlay` | `decomp/src/overlays/area/area060/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.060` | `area_overlay` | `decomp/src/overlays/area/area061/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.061` | `area_overlay` | `decomp/src/overlays/area/area062/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.062` | `area_overlay` | `decomp/src/overlays/area/area063/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.063` | `area_overlay` | `decomp/src/overlays/area/area064/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.064` | `area_overlay` | `decomp/src/overlays/area/area065/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.065` | `area_overlay` | `decomp/src/overlays/area/area066/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.066` | `area_overlay` | `decomp/src/overlays/area/area067/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.067` | `area_overlay` | `decomp/src/overlays/area/area068/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.068` | `area_overlay` | `decomp/src/overlays/area/area069/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.069` | `area_overlay` | `decomp/src/overlays/area/area070/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.070` | `area_overlay` | `decomp/src/overlays/area/area071/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.071` | `area_overlay` | `decomp/src/overlays/area/area072/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.072` | `area_overlay` | `decomp/src/overlays/area/area073/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.073` | `area_overlay` | `decomp/src/overlays/area/area074/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.074` | `area_overlay` | `decomp/src/overlays/area/area075/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.075` | `area_overlay` | `decomp/src/overlays/area/area076/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.076` | `area_overlay` | `decomp/src/overlays/area/area077/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.077` | `area_overlay` | `decomp/src/overlays/area/area078/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.078` | `area_overlay` | `decomp/src/overlays/area/area079/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.079` | `area_overlay` | `decomp/src/overlays/area/area080/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.080` | `area_overlay` | `decomp/src/overlays/area/area081/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.081` | `area_overlay` | `decomp/src/overlays/area/area082/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.082` | `area_overlay` | `decomp/src/overlays/area/area083/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.083` | `area_overlay` | `decomp/src/overlays/area/area084/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.084` | `area_overlay` | `decomp/src/overlays/area/area085/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.085` | `area_overlay` | `decomp/src/overlays/area/area086/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.086` | `area_overlay` | `decomp/src/overlays/area/area087/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.087` | `area_overlay` | `decomp/src/overlays/area/area088/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.088` | `area_overlay` | `decomp/src/overlays/area/area089/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.089` | `area_overlay` | `decomp/src/overlays/area/area090/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.090` | `area_overlay` | `decomp/src/overlays/area/area091/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.091` | `area_overlay` | `decomp/src/overlays/area/area092/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.092` | `area_overlay` | `decomp/src/overlays/area/area093/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.093` | `area_overlay` | `decomp/src/overlays/area/area094/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.094` | `area_overlay` | `decomp/src/overlays/area/area095/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.095` | `area_overlay` | `decomp/src/overlays/area/area096/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.096` | `area_overlay` | `decomp/src/overlays/area/area097/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.097` | `area_overlay` | `decomp/src/overlays/area/area098/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.098` | `area_overlay` | `decomp/src/overlays/area/area099/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.099` | `area_overlay` | `decomp/src/overlays/area/area100/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.100` | `area_overlay` | `decomp/src/overlays/area/area101/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.101` | `area_overlay` | `decomp/src/overlays/area/area102/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.102` | `area_overlay` | `decomp/src/overlays/area/area103/` | Unit/Decoder Tested | Interactive Playable | `bof3_areas_enumerating_parity_test` |
| `RW-11.103` | `area_overlay` | `decomp/src/overlays/area/area104/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.104` | `area_overlay` | `decomp/src/overlays/area/area105/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.105` | `area_overlay` | `decomp/src/overlays/area/area106/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.106` | `area_overlay` | `decomp/src/overlays/area/area107/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.107` | `area_overlay` | `decomp/src/overlays/area/area108/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.108` | `area_overlay` | `decomp/src/overlays/area/area109/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.109` | `area_overlay` | `decomp/src/overlays/area/area110/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.110` | `area_overlay` | `decomp/src/overlays/area/area111/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.111` | `area_overlay` | `decomp/src/overlays/area/area112/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.112` | `area_overlay` | `decomp/src/overlays/area/area113/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.113` | `area_overlay` | `decomp/src/overlays/area/area114/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.114` | `area_overlay` | `decomp/src/overlays/area/area115/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.115` | `area_overlay` | `decomp/src/overlays/area/area116/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.116` | `area_overlay` | `decomp/src/overlays/area/area117/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.117` | `area_overlay` | `decomp/src/overlays/area/area118/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.118` | `area_overlay` | `decomp/src/overlays/area/area119/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.119` | `area_overlay` | `decomp/src/overlays/area/area120/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.120` | `area_overlay` | `decomp/src/overlays/area/area121/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.121` | `area_overlay` | `decomp/src/overlays/area/area122/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.122` | `area_overlay` | `decomp/src/overlays/area/area123/` | Unit/Decoder Tested | Interactive Playable | `bof3_areas_enumerating_parity_test` |
| `RW-11.123` | `area_overlay` | `decomp/src/overlays/area/area124/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.124` | `area_overlay` | `decomp/src/overlays/area/area125/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.125` | `area_overlay` | `decomp/src/overlays/area/area126/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.126` | `area_overlay` | `decomp/src/overlays/area/area127/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.127` | `area_overlay` | `decomp/src/overlays/area/area128/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.128` | `area_overlay` | `decomp/src/overlays/area/area129/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.129` | `area_overlay` | `decomp/src/overlays/area/area130/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.130` | `area_overlay` | `decomp/src/overlays/area/area131/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.131` | `area_overlay` | `decomp/src/overlays/area/area132/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.132` | `area_overlay` | `decomp/src/overlays/area/area133/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.133` | `area_overlay` | `decomp/src/overlays/area/area134/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.134` | `area_overlay` | `decomp/src/overlays/area/area135/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.135` | `area_overlay` | `decomp/src/overlays/area/area136/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.136` | `area_overlay` | `decomp/src/overlays/area/area137/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.137` | `area_overlay` | `decomp/src/overlays/area/area138/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.138` | `area_overlay` | `decomp/src/overlays/area/area139/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.139` | `area_overlay` | `decomp/src/overlays/area/area140/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.140` | `area_overlay` | `decomp/src/overlays/area/area141/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.141` | `area_overlay` | `decomp/src/overlays/area/area142/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.142` | `area_overlay` | `decomp/src/overlays/area/area143/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.143` | `area_overlay` | `decomp/src/overlays/area/area144/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.144` | `area_overlay` | `decomp/src/overlays/area/area145/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.145` | `area_overlay` | `decomp/src/overlays/area/area146/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.146` | `area_overlay` | `decomp/src/overlays/area/area147/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.147` | `area_overlay` | `decomp/src/overlays/area/area148/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.148` | `area_overlay` | `decomp/src/overlays/area/area149/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.149` | `area_overlay` | `decomp/src/overlays/area/area150/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.150` | `area_overlay` | `decomp/src/overlays/area/area151/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.151` | `area_overlay` | `decomp/src/overlays/area/area152/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.152` | `area_overlay` | `decomp/src/overlays/area/area153/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.153` | `area_overlay` | `decomp/src/overlays/area/area154/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.154` | `area_overlay` | `decomp/src/overlays/area/area155/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.155` | `area_overlay` | `decomp/src/overlays/area/area156/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.156` | `area_overlay` | `decomp/src/overlays/area/area157/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.157` | `area_overlay` | `decomp/src/overlays/area/area158/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.158` | `area_overlay` | `decomp/src/overlays/area/area159/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.159` | `area_overlay` | `decomp/src/overlays/area/area160/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.160` | `area_overlay` | `decomp/src/overlays/area/area161/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.161` | `area_overlay` | `decomp/src/overlays/area/area162/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.162` | `area_overlay` | `decomp/src/overlays/area/area163/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.163` | `area_overlay` | `decomp/src/overlays/area/area164/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.164` | `area_overlay` | `decomp/src/overlays/area/area165/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.165` | `area_overlay` | `decomp/src/overlays/area/area166/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.166` | `area_overlay` | `decomp/src/overlays/area/area167/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.167` | `area_overlay` | `decomp/src/overlays/area/area168/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.168` | `area_overlay` | `decomp/src/overlays/area/area169/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.169` | `area_overlay` | `decomp/src/overlays/area/area170/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.170` | `area_overlay` | `decomp/src/overlays/area/area171/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.171` | `area_overlay` | `decomp/src/overlays/area/area172/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.172` | `area_overlay` | `decomp/src/overlays/area/area173/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.173` | `area_overlay` | `decomp/src/overlays/area/area174/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.174` | `area_overlay` | `decomp/src/overlays/area/area175/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.175` | `area_overlay` | `decomp/src/overlays/area/area176/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.176` | `area_overlay` | `decomp/src/overlays/area/area177/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.177` | `area_overlay` | `decomp/src/overlays/area/area178/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.178` | `area_overlay` | `decomp/src/overlays/area/area179/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.179` | `area_overlay` | `decomp/src/overlays/area/area180/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.180` | `area_overlay` | `decomp/src/overlays/area/area181/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.181` | `area_overlay` | `decomp/src/overlays/area/area182/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.182` | `area_overlay` | `decomp/src/overlays/area/area183/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.183` | `area_overlay` | `decomp/src/overlays/area/area184/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.184` | `area_overlay` | `decomp/src/overlays/area/area185/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.185` | `area_overlay` | `decomp/src/overlays/area/area186/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.186` | `area_overlay` | `decomp/src/overlays/area/area187/` | Unit/Decoder Tested | Interactive Playable | `bof3_areas_enumerating_parity_test` |
| `RW-11.187` | `area_overlay` | `decomp/src/overlays/area/area188/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.188` | `area_overlay` | `decomp/src/overlays/area/area189/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.189` | `area_overlay` | `decomp/src/overlays/area/area190/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.190` | `area_overlay` | `decomp/src/overlays/area/area191/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.191` | `area_overlay` | `decomp/src/overlays/area/area192/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.192` | `area_overlay` | `decomp/src/overlays/area/area193/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.193` | `area_overlay` | `decomp/src/overlays/area/area194/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.194` | `area_overlay` | `decomp/src/overlays/area/area195/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.195` | `area_overlay` | `decomp/src/overlays/area/area196/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.196` | `area_overlay` | `decomp/src/overlays/area/area197/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.197` | `area_overlay` | `decomp/src/overlays/area/area198/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.198` | `area_overlay` | `decomp/src/overlays/area/area199/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.199` | `area_overlay` | `decomp/src/overlays/area/worlds/` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.200` | `engine_module` | `decomp/src/engine/area/map/area_actor_facing_step_x.c` | Unit/Decoder Tested | Not Yet Wired | `bof3_areas_enumerating_parity_test` |
| `RW-11.201` | `engine_module` | `decomp/src/engine/area/map/area_frame.c` | Unit/Decoder Tested | Interactive Playable | `bof3_areas_enumerating_parity_test` |
| `RW-11.202` | `engine_module` | `decomp/src/engine/area/map/area_grab_ladder.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_field_traversal + games_bof3_areas_enumerating_parity` |
| `RW-11.203` | `engine_module` | `decomp/src/engine/area/map/area_idle_actor.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_field_traversal + games_bof3_areas_enumerating_parity` |
| `RW-11.204` | `engine_module` | `decomp/src/engine/area/map/area_idle_actor_update.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_field_traversal + games_bof3_areas_enumerating_parity` |
| `RW-11.205` | `engine_module` | `decomp/src/engine/area/map/area_init_map_renderer.c` | Unit/Decoder Tested | Interactive Playable | `bof3_areas_enumerating_parity_test` |
| `RW-11.206` | `engine_module` | `decomp/src/engine/area/map/area_is_step_too_high.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_field_traversal + games_bof3_areas_enumerating_parity` |
| `RW-11.207` | `engine_module` | `decomp/src/engine/area/map/area_link_request.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_field_traversal + games_bof3_areas_enumerating_parity` |
| `RW-11.208` | `engine_module` | `decomp/src/engine/area/map/area_move_route.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_field_traversal + games_bof3_areas_enumerating_parity` |
| `RW-11.209` | `engine_module` | `decomp/src/engine/area/map/area_party_update.c` | Unit/Decoder Tested | Interactive Playable | `bof3_areas_enumerating_parity_test` |
| `RW-11.210` | `engine_module` | `decomp/src/engine/area/map/area_run_setup_branch.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_field_traversal + games_bof3_areas_enumerating_parity` |
| `RW-11.211` | `engine_module` | `decomp/src/engine/area/map/area_run_setup_chain_body.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_field_traversal + games_bof3_areas_enumerating_parity` |
| `RW-11.212` | `engine_module` | `decomp/src/engine/area/map/area_run_setup_record.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_field_traversal + games_bof3_areas_enumerating_parity` |
| `RW-11.213` | `engine_module` | `decomp/src/engine/area/map/area_scene_dispatch.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_field_traversal + games_bof3_areas_enumerating_parity` |
| `RW-11.214` | `engine_module` | `decomp/src/engine/area/map/area_scene_record.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_field_traversal + games_bof3_areas_enumerating_parity` |
| `RW-11.215` | `engine_module` | `decomp/src/engine/area/map/area_scene_reset.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_field_traversal + games_bof3_areas_enumerating_parity` |
| `RW-11.216` | `engine_module` | `decomp/src/engine/area/map/area_scroll_advance.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_field_traversal + games_bof3_areas_enumerating_parity` |
| `RW-11.217` | `engine_module` | `decomp/src/engine/area/map/area_scroll_route.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_field_traversal + games_bof3_areas_enumerating_parity` |
| `RW-11.218` | `engine_module` | `decomp/src/engine/area/map/area_scroll_start.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_field_traversal + games_bof3_areas_enumerating_parity` |
| `RW-11.219` | `engine_module` | `decomp/src/engine/area/map/area_set_x_fixed.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_field_traversal + games_bof3_areas_enumerating_parity` |
| `RW-11.220` | `engine_module` | `decomp/src/engine/area/map/area_setup_record.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_field_traversal + games_bof3_areas_enumerating_parity` |
| `RW-11.221` | `engine_module` | `decomp/src/engine/area/map/area_setup_script.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_field_traversal + games_bof3_areas_enumerating_parity` |
| `RW-11.222` | `engine_module` | `decomp/src/engine/area/map/area_setup_skip_branch.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_field_traversal + games_bof3_areas_enumerating_parity` |
| `RW-11.223` | `engine_module` | `decomp/src/engine/area/map/area_setup_skip_chain.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_field_traversal + games_bof3_areas_enumerating_parity` |
| `RW-11.224` | `engine_module` | `decomp/src/engine/area/map/area_skip_setup_branch.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_field_traversal + games_bof3_areas_enumerating_parity` |
| `RW-11.225` | `engine_module` | `decomp/src/engine/area/map/area_skip_setup_chain_body.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_field_traversal + games_bof3_areas_enumerating_parity` |
| `RW-11.226` | `engine_module` | `decomp/src/engine/area/map/area_skip_setup_if_chain.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_field_traversal + games_bof3_areas_enumerating_parity` |
| `RW-11.227` | `engine_module` | `decomp/src/engine/area/map/area_wait_window_effect.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_field_traversal + games_bof3_areas_enumerating_parity` |
| `RW-11.228` | `engine_module` | `decomp/src/engine/area/map/area_walk.c` | Unit/Decoder Tested | Interactive Playable | `bof3_areas_enumerating_parity_test` |
| `RW-11.229` | `engine_module` | `decomp/src/engine/area/map/area_walk_turn.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_field_traversal + games_bof3_areas_enumerating_parity` |
| `RW-11.230` | `engine_module` | `decomp/src/engine/area/map/area_width.c` | Unit/Decoder Tested | Interactive Playable | `bof3_areas_enumerating_parity_test` |
| `RW-11.231` | `engine_module` | `decomp/src/engine/state/mode/game_call_area.c` | Unit/Decoder Tested | Interactive Playable | `bof3_areas_enumerating_parity_test` |

## RW-12

**Field movement, walkability, heightfield, ladders & climbing** — Unit/Decoder: `14 / 14` · Interactive Playable: `14 / 14` · Closure: `Individual` · Parity test: `bof3_field_collision_parity_test`

| Leaf ID | Kind | Decomp Reference | Unit / Decoder Status | Interactive Runtime | Parity Test |
| --- | --- | --- | --- | --- | --- |
| `RW-12.001` | `engine_module` | `decomp/src/engine/area/collision/area_can_step_between.c` | Unit/Decoder Tested | Interactive Playable | `bof3_field_collision_parity_test` |
| `RW-12.002` | `engine_module` | `decomp/src/engine/area/collision/area_can_walk_between.c` | Unit/Decoder Tested | Interactive Playable | `bof3_field_collision_parity_test` |
| `RW-12.003` | `engine_module` | `decomp/src/engine/area/collision/area_cell_blocked.c` | Unit/Decoder Tested | Interactive Playable | `bof3_field_collision_parity_test` |
| `RW-12.004` | `engine_module` | `decomp/src/engine/area/collision/area_climb.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_field_traversal + bof3_field_worldmap_parity` |
| `RW-12.005` | `engine_module` | `decomp/src/engine/area/collision/area_climb_follower.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_field_traversal + bof3_field_worldmap_parity` |
| `RW-12.006` | `engine_module` | `decomp/src/engine/area/collision/area_climb_ladder.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_field_traversal + bof3_field_worldmap_parity` |
| `RW-12.007` | `engine_module` | `decomp/src/engine/area/collision/area_climb_start.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_field_traversal + bof3_field_worldmap_parity` |
| `RW-12.008` | `engine_module` | `decomp/src/engine/area/collision/area_height_sample.c` | Unit/Decoder Tested | Interactive Playable | `bof3_field_collision_parity_test` |
| `RW-12.009` | `engine_module` | `decomp/src/engine/area/collision/area_height_set.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_field_traversal + bof3_field_worldmap_parity` |
| `RW-12.010` | `engine_module` | `decomp/src/engine/area/collision/area_height_sync_scroll.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_field_traversal + bof3_field_worldmap_parity` |
| `RW-12.011` | `engine_module` | `decomp/src/engine/area/collision/area_is_within_reach.c` | Unit/Decoder Tested | Interactive Playable | `bof3_field_collision_parity_test` |
| `RW-12.012` | `engine_module` | `decomp/src/engine/area/collision/area_project_position.c` | Unit/Decoder Tested | Interactive Playable | `bof3_field_collision_parity_test` |
| `RW-12.013` | `engine_module` | `decomp/src/engine/area/collision/area_reach_check.c` | Unit/Decoder Tested | Interactive Playable | `bof3_field_collision_parity_test` |
| `RW-12.014` | `engine_module` | `decomp/src/engine/area/collision/area_step_blocked.c` | Unit/Decoder Tested | Interactive Playable | `bof3_field_collision_parity_test` |

## RW-13

**Party leader & follower chain traversal + leader switching** — Unit/Decoder: `13 / 13` · Interactive Playable: `13 / 13` · Closure: `Individual` · Parity test: `bof3_party_field_parity_test`

| Leaf ID | Kind | Decomp Reference | Unit / Decoder Status | Interactive Runtime | Parity Test |
| --- | --- | --- | --- | --- | --- |
| `RW-13.001` | `engine_module` | `decomp/src/engine/party/party/party_can_switch_leader.c` | Unit/Decoder Tested | Interactive Playable | `bof3_party_field_parity_test` |
| `RW-13.002` | `engine_module` | `decomp/src/engine/party/party/party_cell_walk.c` | Unit/Decoder Tested | Interactive Playable | `bof3_party_field_parity_test` |
| `RW-13.003` | `engine_module` | `decomp/src/engine/party/party/party_field_walk.c` | Unit/Decoder Tested | Interactive Playable | `bof3_party_field_parity_test` |
| `RW-13.004` | `engine_module` | `decomp/src/engine/party/party/party_follower.c` | Unit/Decoder Tested | Interactive Playable | `bof3_party_field_parity_test` |
| `RW-13.005` | `engine_module` | `decomp/src/engine/party/party/party_jump.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_field_traversal + bof3_client_rendering_media_parity` |
| `RW-13.006` | `engine_module` | `decomp/src/engine/party/party/party_ladder.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_field_traversal + bof3_client_rendering_media_parity` |
| `RW-13.007` | `engine_module` | `decomp/src/engine/party/party/party_leader.c` | Unit/Decoder Tested | Interactive Playable | `bof3_party_field_parity_test` |
| `RW-13.008` | `engine_module` | `decomp/src/engine/party/party/party_script_walk.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_field_traversal + bof3_client_rendering_media_parity` |
| `RW-13.009` | `engine_module` | `decomp/src/engine/party/party/party_sprites.c` | Unit/Decoder Tested | Interactive Playable | `bof3_party_field_parity_test` |
| `RW-13.010` | `engine_module` | `decomp/src/engine/party/party/party_walk_probe.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_field_traversal + bof3_client_rendering_media_parity` |
| `RW-13.011` | `engine_module` | `decomp/src/engine/party/party/party_walk_start.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_field_traversal + bof3_client_rendering_media_parity` |
| `RW-13.012` | `engine_module` | `decomp/src/engine/party/party/party_walk_transit.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_field_traversal + bof3_client_rendering_media_parity` |
| `RW-13.013` | `engine_module` | `decomp/src/engine/state/mode/game_leader_switch.c` | Unit/Decoder Tested | Interactive Playable | `bof3_party_field_parity_test` |

## RW-14

**Field personal actions (slash, bash, push, picklock, cannon, roll, dash)** — Unit/Decoder: `11 / 11` · Interactive Playable: `11 / 11` · Closure: `Individual` · Parity test: `bof3_field_actions_parity_test`

| Leaf ID | Kind | Decomp Reference | Unit / Decoder Status | Interactive Runtime | Parity Test |
| --- | --- | --- | --- | --- | --- |
| `RW-14.001` | `engine_module` | `decomp/src/engine/area/action/AreaAction_Roll.inc.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_field_traversal + bof3_field_worldmap_parity` |
| `RW-14.002` | `engine_module` | `decomp/src/engine/area/action/area_action_fade.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_field_traversal + bof3_field_worldmap_parity` |
| `RW-14.003` | `engine_module` | `decomp/src/engine/area/action/area_action_react.c` | Unit/Decoder Tested | Interactive Playable | `bof3_field_actions_parity_test` |
| `RW-14.004` | `engine_module` | `decomp/src/engine/area/action/area_action_roll_alt_step.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_field_traversal + bof3_field_worldmap_parity` |
| `RW-14.005` | `engine_module` | `decomp/src/engine/area/action/area_action_roll_fade.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_field_traversal + bof3_field_worldmap_parity` |
| `RW-14.006` | `engine_module` | `decomp/src/engine/area/action/area_action_roll_step.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_field_traversal + bof3_field_worldmap_parity` |
| `RW-14.007` | `engine_module` | `decomp/src/engine/area/action/area_action_run.c` | Unit/Decoder Tested | Interactive Playable | `bof3_field_actions_parity_test` |
| `RW-14.008` | `engine_module` | `decomp/src/engine/area/action/area_action_run_fade.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_field_traversal + bof3_field_worldmap_parity` |
| `RW-14.009` | `engine_module` | `decomp/src/engine/game/00/area_action_roll_alt_step_data.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_field_traversal + bof3_field_worldmap_parity` |
| `RW-14.010` | `engine_module` | `decomp/src/engine/game/00/area_action_step_handlers.c` | Unit/Decoder Tested | Interactive Playable | `bof3_field_actions_parity_test` |
| `RW-14.011` | `engine_module` | `decomp/src/engine/state/mode/game_personal_requests.c` | Unit/Decoder Tested | Interactive Playable | `bof3_field_actions_parity_test` |

## RW-15

**Field & battle camera (pan, zoom, orbit, encounter, cut snap)** — Unit/Decoder: `10 / 10` · Interactive Playable: `10 / 10` · Closure: `Individual` · Parity test: `bof3_camera_parity_test`

| Leaf ID | Kind | Decomp Reference | Unit / Decoder Status | Interactive Runtime | Parity Test |
| --- | --- | --- | --- | --- | --- |
| `RW-15.001` | `engine_module` | `decomp/src/engine/camera/camera_apply_matrix.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_field_traversal + bof3_field_worldmap_parity` |
| `RW-15.002` | `engine_module` | `decomp/src/engine/camera/camera_matrix.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_field_traversal + bof3_field_worldmap_parity` |
| `RW-15.003` | `engine_module` | `decomp/src/engine/camera/camera_pan_angle.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_field_traversal + bof3_field_worldmap_parity` |
| `RW-15.004` | `engine_module` | `decomp/src/engine/camera/camera_pan_zoom.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_field_traversal + bof3_field_worldmap_parity` |
| `RW-15.005` | `engine_module` | `decomp/src/engine/camera/camera_set_encounter.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_field_traversal + bof3_field_worldmap_parity` |
| `RW-15.006` | `engine_module` | `decomp/src/engine/camera/camera_turn.c` | Unit/Decoder Tested | Interactive Playable | `bof3_camera_parity_test` |
| `RW-15.007` | `engine_module` | `decomp/src/engine/camera/camera_update.c` | Unit/Decoder Tested | Interactive Playable | `bof3_camera_parity_test` |
| `RW-15.008` | `engine_module` | `decomp/src/engine/state/mode/game_camera_look.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_field_traversal + bof3_field_worldmap_parity` |
| `RW-15.009` | `engine_module` | `decomp/src/engine/state/mode/game_project_world_point.c` | Unit/Decoder Tested | Interactive Playable | `bof3_camera_parity_test` |
| `RW-15.010` | `engine_module` | `decomp/src/engine/state/mode/game_scene_camera.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_field_traversal + bof3_field_worldmap_parity` |

## RW-16

**Random encounter zones, step danger & formation builder** — Unit/Decoder: `3 / 3` · Interactive Playable: `3 / 3` · Closure: `Bulk Enumerating` · Parity test: `bof3_encounter_parity_test`

| Leaf ID | Kind | Decomp Reference | Unit / Decoder Status | Interactive Runtime | Parity Test |
| --- | --- | --- | --- | --- | --- |
| `RW-16.001` | `engine_module` | `decomp/src/engine/area/encounter/area_encounter_build.c` | Unit/Decoder Tested | Interactive Playable | `bof3_encounter_parity_test` |
| `RW-16.002` | `engine_module` | `decomp/src/engine/area/encounter/area_encounter_check.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_field_traversal + bof3_client_unrestricted_battle` |
| `RW-16.003` | `engine_module` | `decomp/src/engine/area/encounter/area_encounter_zone.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_field_traversal + bof3_client_unrestricted_battle` |

## RW-17

**Actor entity spawning (field, party, scene, search spots, def rows)** — Unit/Decoder: `7 / 7` · Interactive Playable: `7 / 7` · Closure: `Individual` · Parity test: `bof3_actor_spawn_parity_test`

| Leaf ID | Kind | Decomp Reference | Unit / Decoder Status | Interactive Runtime | Parity Test |
| --- | --- | --- | --- | --- | --- |
| `RW-17.001` | `engine_module` | `decomp/src/engine/actor/task/actor_spawn_field.c` | Unit/Decoder Tested | Interactive Playable | `bof3_actor_spawn_parity_test` |
| `RW-17.002` | `engine_module` | `decomp/src/engine/actor/task/actor_spawn_from_def_row.c` | Unit/Decoder Tested | Interactive Playable | `bof3_actor_spawn_parity_test` |
| `RW-17.003` | `engine_module` | `decomp/src/engine/actor/task/actor_spawn_party.c` | Unit/Decoder Tested | Interactive Playable | `bof3_actor_spawn_parity_test` |
| `RW-17.004` | `engine_module` | `decomp/src/engine/actor/task/actor_spawn_record.c` | Unit/Decoder Tested | Interactive Playable | `bof3_actor_spawn_parity_test` |
| `RW-17.005` | `engine_module` | `decomp/src/engine/actor/task/actor_spawn_scene.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_field_traversal + games_bof3_areas_enumerating_parity` |
| `RW-17.006` | `engine_module` | `decomp/src/engine/actor/task/actor_spawn_search_spot.c` | Unit/Decoder Tested | Interactive Playable | `bof3_actor_spawn_parity_test` |
| `RW-17.007` | `engine_module` | `decomp/src/engine/actor/task/actor_spawned.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_field_traversal + games_bof3_areas_enumerating_parity` |

## RW-18

**Actor locomotion (velocity, walk step, wander, pace, route, turn)** — Unit/Decoder: `16 / 16` · Interactive Playable: `16 / 16` · Closure: `Individual` · Parity test: `bof3_actor_motion_parity_test`

| Leaf ID | Kind | Decomp Reference | Unit / Decoder Status | Interactive Runtime | Parity Test |
| --- | --- | --- | --- | --- | --- |
| `RW-18.001` | `engine_module` | `decomp/src/engine/actor/motion/actor_apply_velocity.c` | Unit/Decoder Tested | Interactive Playable | `bof3_actor_motion_parity_test` |
| `RW-18.002` | `engine_module` | `decomp/src/engine/actor/motion/actor_cell_staging.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_field_traversal + bof3_field_worldmap_parity` |
| `RW-18.003` | `engine_module` | `decomp/src/engine/actor/motion/actor_facing_pick.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_field_traversal + bof3_field_worldmap_parity` |
| `RW-18.004` | `engine_module` | `decomp/src/engine/actor/motion/actor_in_range.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_field_traversal + bof3_field_worldmap_parity` |
| `RW-18.005` | `engine_module` | `decomp/src/engine/actor/motion/actor_move.c` | Unit/Decoder Tested | Interactive Playable | `bof3_actor_motion_parity_test` |
| `RW-18.006` | `engine_module` | `decomp/src/engine/actor/motion/actor_movement.c` | Unit/Decoder Tested | Interactive Playable | `bof3_actor_motion_parity_test` |
| `RW-18.007` | `engine_module` | `decomp/src/engine/actor/motion/actor_movement_step.c` | Unit/Decoder Tested | Interactive Playable | `bof3_actor_motion_parity_test` |
| `RW-18.008` | `engine_module` | `decomp/src/engine/actor/motion/actor_pace.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_field_traversal + bof3_field_worldmap_parity` |
| `RW-18.009` | `engine_module` | `decomp/src/engine/actor/motion/actor_reset_motion.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_field_traversal + bof3_field_worldmap_parity` |
| `RW-18.010` | `engine_module` | `decomp/src/engine/actor/motion/actor_route_request.c` | Unit/Decoder Tested | Interactive Playable | `bof3_actor_motion_parity_test` |
| `RW-18.011` | `engine_module` | `decomp/src/engine/actor/motion/actor_route_wait.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_field_traversal + bof3_field_worldmap_parity` |
| `RW-18.012` | `engine_module` | `decomp/src/engine/actor/motion/actor_snap_facing.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_field_traversal + bof3_field_worldmap_parity` |
| `RW-18.013` | `engine_module` | `decomp/src/engine/actor/motion/actor_turn.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_field_traversal + bof3_field_worldmap_parity` |
| `RW-18.014` | `engine_module` | `decomp/src/engine/actor/motion/actor_walk_step.c` | Unit/Decoder Tested | Interactive Playable | `bof3_actor_motion_parity_test` |
| `RW-18.015` | `engine_module` | `decomp/src/engine/actor/motion/actor_wander.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_field_traversal + bof3_field_worldmap_parity` |
| `RW-18.016` | `engine_module` | `decomp/src/engine/game/00/actor_walk_step_data.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_field_traversal + bof3_field_worldmap_parity` |

## RW-19

**Actor interactions, facing probes, toss/shatter/popups & proximity SE** — Unit/Decoder: `27 / 27` · Interactive Playable: `27 / 27` · Closure: `Individual` · Parity test: `bof3_actor_interaction_parity_test`

| Leaf ID | Kind | Decomp Reference | Unit / Decoder Status | Interactive Runtime | Parity Test |
| --- | --- | --- | --- | --- | --- |
| `RW-19.001` | `engine_module` | `decomp/src/engine/actor/task/actor_block.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_field_traversal + games_bof3_areas_enumerating_parity` |
| `RW-19.002` | `engine_module` | `decomp/src/engine/actor/task/actor_build_transform_matrix.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_field_traversal + games_bof3_areas_enumerating_parity` |
| `RW-19.003` | `engine_module` | `decomp/src/engine/actor/task/actor_dispatch_all.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_field_traversal + games_bof3_areas_enumerating_parity` |
| `RW-19.004` | `engine_module` | `decomp/src/engine/actor/task/actor_facing_probe.c` | Unit/Decoder Tested | Interactive Playable | `bof3_actor_interaction_parity_test` |
| `RW-19.005` | `engine_module` | `decomp/src/engine/actor/task/actor_facing_script.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_field_traversal + games_bof3_areas_enumerating_parity` |
| `RW-19.006` | `engine_module` | `decomp/src/engine/actor/task/actor_owner_run.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_field_traversal + games_bof3_areas_enumerating_parity` |
| `RW-19.007` | `engine_module` | `decomp/src/engine/actor/task/actor_play_cue_by_distance.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_field_traversal + games_bof3_areas_enumerating_parity` |
| `RW-19.008` | `engine_module` | `decomp/src/engine/actor/task/actor_project_for_draw.c` | Unit/Decoder Tested | Interactive Playable | `bof3_actor_interaction_parity_test` |
| `RW-19.009` | `engine_module` | `decomp/src/engine/actor/task/actor_project_visible.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_field_traversal + games_bof3_areas_enumerating_parity` |
| `RW-19.010` | `engine_module` | `decomp/src/engine/actor/task/actor_read_value.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_field_traversal + games_bof3_areas_enumerating_parity` |
| `RW-19.011` | `engine_module` | `decomp/src/engine/actor/task/actor_rock.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_field_traversal + games_bof3_areas_enumerating_parity` |
| `RW-19.012` | `engine_module` | `decomp/src/engine/actor/task/actor_run_interactions.c` | Unit/Decoder Tested | Interactive Playable | `bof3_actor_interaction_parity_test` |
| `RW-19.013` | `engine_module` | `decomp/src/engine/actor/task/actor_screen_sprite.c` | Unit/Decoder Tested | Interactive Playable | `bof3_actor_interaction_parity_test` |
| `RW-19.014` | `engine_module` | `decomp/src/engine/actor/task/actor_scroll.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_field_traversal + games_bof3_areas_enumerating_parity` |
| `RW-19.015` | `engine_module` | `decomp/src/engine/actor/task/actor_select_sprite.c` | Unit/Decoder Tested | Interactive Playable | `bof3_actor_interaction_parity_test` |
| `RW-19.016` | `engine_module` | `decomp/src/engine/actor/task/actor_set_semi_transparent.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_field_traversal + games_bof3_areas_enumerating_parity` |
| `RW-19.017` | `engine_module` | `decomp/src/engine/actor/task/actor_shatter.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_field_traversal + games_bof3_areas_enumerating_parity` |
| `RW-19.018` | `engine_module` | `decomp/src/engine/actor/task/actor_toss.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_field_traversal + games_bof3_areas_enumerating_parity` |
| `RW-19.019` | `engine_module` | `decomp/src/engine/actor/task/actor_turn_ramp_clear.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_field_traversal + games_bof3_areas_enumerating_parity` |
| `RW-19.020` | `engine_module` | `decomp/src/engine/actor/task/actor_turn_ramp_step.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_field_traversal + games_bof3_areas_enumerating_parity` |
| `RW-19.021` | `engine_module` | `decomp/src/engine/actor/task/actor_turn_random.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_field_traversal + games_bof3_areas_enumerating_parity` |
| `RW-19.022` | `engine_module` | `decomp/src/engine/actor/task/actor_turn_step.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_field_traversal + games_bof3_areas_enumerating_parity` |
| `RW-19.023` | `engine_module` | `decomp/src/engine/actor/task/actor_value_popup.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_field_traversal + games_bof3_areas_enumerating_parity` |
| `RW-19.024` | `engine_module` | `decomp/src/engine/slus/actor_owner_run_data.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_field_traversal + games_bof3_areas_enumerating_parity` |
| `RW-19.025` | `engine_module` | `decomp/src/engine/slus/actor_owner_run_data_2.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_field_traversal + games_bof3_areas_enumerating_parity` |
| `RW-19.026` | `engine_module` | `decomp/src/engine/slus/actor_owner_run_data_3.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_field_traversal + games_bof3_areas_enumerating_parity` |
| `RW-19.027` | `engine_module` | `decomp/src/engine/slus/actor_owner_run_data_4.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_field_traversal + games_bof3_areas_enumerating_parity` |

## RW-20

**Actor script VM opcodes (control, flow, motion, face, spawn, stage, wait, sound, tint)** — Unit/Decoder: `25 / 25` · Interactive Playable: `25 / 25` · Closure: `Individual` · Parity test: `bof3_actor_script_parity_test`

| Leaf ID | Kind | Decomp Reference | Unit / Decoder Status | Interactive Runtime | Parity Test |
| --- | --- | --- | --- | --- | --- |
| `RW-20.001` | `engine_module` | `decomp/src/engine/actor/ops/script_ops_appearance.c` | Unit/Decoder Tested | Interactive Playable | `games_bof3_script_lowerer_parity + bof3_scenario_dialogue_menus_parity` |
| `RW-20.002` | `engine_module` | `decomp/src/engine/actor/ops/script_ops_control.c` | Unit/Decoder Tested | Interactive Playable | `games_bof3_script_lowerer_parity + bof3_scenario_dialogue_menus_parity` |
| `RW-20.003` | `engine_module` | `decomp/src/engine/actor/ops/script_ops_face.c` | Unit/Decoder Tested | Interactive Playable | `games_bof3_script_lowerer_parity + bof3_scenario_dialogue_menus_parity` |
| `RW-20.004` | `engine_module` | `decomp/src/engine/actor/ops/script_ops_flow.c` | Unit/Decoder Tested | Interactive Playable | `games_bof3_script_lowerer_parity + bof3_scenario_dialogue_menus_parity` |
| `RW-20.005` | `engine_module` | `decomp/src/engine/actor/ops/script_ops_motion.c` | Unit/Decoder Tested | Interactive Playable | `games_bof3_script_lowerer_parity + bof3_scenario_dialogue_menus_parity` |
| `RW-20.006` | `engine_module` | `decomp/src/engine/actor/ops/script_ops_sound.c` | Unit/Decoder Tested | Interactive Playable | `games_bof3_script_lowerer_parity + bof3_scenario_dialogue_menus_parity` |
| `RW-20.007` | `engine_module` | `decomp/src/engine/actor/ops/script_ops_spawn.c` | Unit/Decoder Tested | Interactive Playable | `games_bof3_script_lowerer_parity + bof3_scenario_dialogue_menus_parity` |
| `RW-20.008` | `engine_module` | `decomp/src/engine/actor/ops/script_ops_stage.c` | Unit/Decoder Tested | Interactive Playable | `games_bof3_script_lowerer_parity + bof3_scenario_dialogue_menus_parity` |
| `RW-20.009` | `engine_module` | `decomp/src/engine/actor/ops/script_ops_wait.c` | Unit/Decoder Tested | Interactive Playable | `games_bof3_script_lowerer_parity + bof3_scenario_dialogue_menus_parity` |
| `RW-20.010` | `engine_module` | `decomp/src/engine/actor/script/actor_script.c` | Unit/Decoder Tested | Interactive Playable | `games_bof3_script_lowerer_parity + bof3_scenario_dialogue_menus_parity` |
| `RW-20.011` | `engine_module` | `decomp/src/engine/actor/script/script_dispatch_selector.c` | Unit/Decoder Tested | Interactive Playable | `games_bof3_script_lowerer_parity + bof3_scenario_dialogue_menus_parity` |
| `RW-20.012` | `engine_module` | `decomp/src/engine/actor/script/script_find_slot.c` | Unit/Decoder Tested | Interactive Playable | `games_bof3_script_lowerer_parity + bof3_scenario_dialogue_menus_parity` |
| `RW-20.013` | `engine_module` | `decomp/src/engine/actor/script/script_labels.c` | Unit/Decoder Tested | Interactive Playable | `games_bof3_script_lowerer_parity + bof3_scenario_dialogue_menus_parity` |
| `RW-20.014` | `engine_module` | `decomp/src/engine/actor/script/script_read_value.c` | Unit/Decoder Tested | Interactive Playable | `games_bof3_script_lowerer_parity + bof3_scenario_dialogue_menus_parity` |
| `RW-20.015` | `engine_module` | `decomp/src/engine/actor/script/script_run.c` | Unit/Decoder Tested | Interactive Playable | `games_bof3_script_lowerer_parity + bof3_scenario_dialogue_menus_parity` |
| `RW-20.016` | `engine_module` | `decomp/src/engine/actor/script/script_tint.c` | Unit/Decoder Tested | Interactive Playable | `games_bof3_script_lowerer_parity + bof3_scenario_dialogue_menus_parity` |
| `RW-20.017` | `engine_module` | `decomp/src/engine/game/00/script_ops_control_data.c` | Unit/Decoder Tested | Interactive Playable | `games_bof3_script_lowerer_parity + bof3_scenario_dialogue_menus_parity` |
| `RW-20.018` | `engine_module` | `decomp/src/engine/game/00/script_ops_sound_data.c` | Unit/Decoder Tested | Interactive Playable | `games_bof3_script_lowerer_parity + bof3_scenario_dialogue_menus_parity` |
| `RW-20.019` | `engine_module` | `decomp/src/engine/game/00/script_ops_spawn_data.c` | Unit/Decoder Tested | Interactive Playable | `games_bof3_script_lowerer_parity + bof3_scenario_dialogue_menus_parity` |
| `RW-20.020` | `engine_module` | `decomp/src/engine/game/00/script_ops_stage_data.c` | Unit/Decoder Tested | Interactive Playable | `games_bof3_script_lowerer_parity + bof3_scenario_dialogue_menus_parity` |
| `RW-20.021` | `engine_module` | `decomp/src/engine/slus/Script_ReadValue_data.c` | Unit/Decoder Tested | Interactive Playable | `games_bof3_script_lowerer_parity + bof3_scenario_dialogue_menus_parity` |
| `RW-20.022` | `engine_module` | `decomp/src/engine/state/mode/game_scenario_call.c` | Unit/Decoder Tested | Interactive Playable | `bof3_actor_script_parity_test` |
| `RW-20.023` | `engine_module` | `decomp/src/engine/state/mode/game_scenario_dispatch.c` | Unit/Decoder Tested | Interactive Playable | `bof3_actor_script_parity_test` |
| `RW-20.024` | `engine_module` | `decomp/src/engine/state/mode/game_scenario_update.c` | Unit/Decoder Tested | Interactive Playable | `bof3_actor_script_parity_test` |
| `RW-20.025` | `engine_module` | `decomp/src/engine/state/mode/game_script_active.c` | Unit/Decoder Tested | Interactive Playable | `bof3_actor_script_parity_test` |

## RW-21

**20-chapter Scenario overlays & scenario effect scripts** — Unit/Decoder: `21 / 21` · Interactive Playable: `2 / 21` · Closure: `Bulk Enumerating` · Parity test: `bof3_scenario_enumerating_parity_test`

| Leaf ID | Kind | Decomp Reference | Unit / Decoder Status | Interactive Runtime | Parity Test |
| --- | --- | --- | --- | --- | --- |
| `RW-21.001` | `scenario_overlay` | `decomp/src/overlays/scenario/sce10eff/` | Unit/Decoder Tested | Not Yet Wired | `bof3_scenario_enumerating_parity_test` |
| `RW-21.002` | `scenario_overlay` | `decomp/src/overlays/scenario/sce15ef0/` | Unit/Decoder Tested | Not Yet Wired | `bof3_scenario_enumerating_parity_test` |
| `RW-21.003` | `scenario_overlay` | `decomp/src/overlays/scenario/sce15ef1/` | Unit/Decoder Tested | Not Yet Wired | `bof3_scenario_enumerating_parity_test` |
| `RW-21.004` | `scenario_overlay` | `decomp/src/overlays/scenario/sce15ef2/` | Unit/Decoder Tested | Not Yet Wired | `bof3_scenario_enumerating_parity_test` |
| `RW-21.005` | `scenario_overlay` | `decomp/src/overlays/scenario/sce15ef3/` | Unit/Decoder Tested | Not Yet Wired | `bof3_scenario_enumerating_parity_test` |
| `RW-21.006` | `scenario_overlay` | `decomp/src/overlays/scenario/scena00/` | Unit/Decoder Tested | Interactive Playable | `bof3_scenario_enumerating_parity_test` |
| `RW-21.007` | `scenario_overlay` | `decomp/src/overlays/scenario/scena01/` | Unit/Decoder Tested | Interactive Playable | `bof3_scenario_enumerating_parity_test` |
| `RW-21.008` | `scenario_overlay` | `decomp/src/overlays/scenario/scena02/` | Unit/Decoder Tested | Not Yet Wired | `bof3_scenario_enumerating_parity_test` |
| `RW-21.009` | `scenario_overlay` | `decomp/src/overlays/scenario/scena03/` | Unit/Decoder Tested | Not Yet Wired | `bof3_scenario_enumerating_parity_test` |
| `RW-21.010` | `scenario_overlay` | `decomp/src/overlays/scenario/scena04/` | Unit/Decoder Tested | Not Yet Wired | `bof3_scenario_enumerating_parity_test` |
| `RW-21.011` | `scenario_overlay` | `decomp/src/overlays/scenario/scena07/` | Unit/Decoder Tested | Not Yet Wired | `bof3_scenario_enumerating_parity_test` |
| `RW-21.012` | `scenario_overlay` | `decomp/src/overlays/scenario/scena08/` | Unit/Decoder Tested | Not Yet Wired | `bof3_scenario_enumerating_parity_test` |
| `RW-21.013` | `scenario_overlay` | `decomp/src/overlays/scenario/scena09/` | Unit/Decoder Tested | Not Yet Wired | `bof3_scenario_enumerating_parity_test` |
| `RW-21.014` | `scenario_overlay` | `decomp/src/overlays/scenario/scena10/` | Unit/Decoder Tested | Not Yet Wired | `bof3_scenario_enumerating_parity_test` |
| `RW-21.015` | `scenario_overlay` | `decomp/src/overlays/scenario/scena12/` | Unit/Decoder Tested | Not Yet Wired | `bof3_scenario_enumerating_parity_test` |
| `RW-21.016` | `scenario_overlay` | `decomp/src/overlays/scenario/scena13/` | Unit/Decoder Tested | Not Yet Wired | `bof3_scenario_enumerating_parity_test` |
| `RW-21.017` | `scenario_overlay` | `decomp/src/overlays/scenario/scena15/` | Unit/Decoder Tested | Not Yet Wired | `bof3_scenario_enumerating_parity_test` |
| `RW-21.018` | `scenario_overlay` | `decomp/src/overlays/scenario/scena16/` | Unit/Decoder Tested | Not Yet Wired | `bof3_scenario_enumerating_parity_test` |
| `RW-21.019` | `scenario_overlay` | `decomp/src/overlays/scenario/scena17/` | Unit/Decoder Tested | Not Yet Wired | `bof3_scenario_enumerating_parity_test` |
| `RW-21.020` | `scenario_overlay` | `decomp/src/overlays/scenario/scena18/` | Unit/Decoder Tested | Not Yet Wired | `bof3_scenario_enumerating_parity_test` |
| `RW-21.021` | `scenario_overlay` | `decomp/src/overlays/scenario/scena19/` | Unit/Decoder Tested | Not Yet Wired | `bof3_scenario_enumerating_parity_test` |

## RW-22

**Dialogue box state machine, paging, typewriter, wait markers & variables** — Unit/Decoder: `21 / 21` · Interactive Playable: `21 / 21` · Closure: `Individual` · Parity test: `bof3_dialogue_parity_test`

| Leaf ID | Kind | Decomp Reference | Unit / Decoder Status | Interactive Runtime | Parity Test |
| --- | --- | --- | --- | --- | --- |
| `RW-22.001` | `engine_module` | `decomp/src/engine/ui/message/ui_message_close_panel.c` | Unit/Decoder Tested | Interactive Playable | `bof3_dialogue_parity_test` |
| `RW-22.002` | `engine_module` | `decomp/src/engine/ui/message/ui_message_dispatch_state.c` | Unit/Decoder Tested | Interactive Playable | `bof3_dialogue_parity_test` |
| `RW-22.003` | `engine_module` | `decomp/src/engine/ui/message/ui_message_dispatch_step.c` | Unit/Decoder Tested | Interactive Playable | `bof3_dialogue_parity_test` |
| `RW-22.004` | `engine_module` | `decomp/src/engine/ui/message/ui_message_draw_script.c` | Unit/Decoder Tested | Interactive Playable | `bof3_dialogue_parity_test` |
| `RW-22.005` | `engine_module` | `decomp/src/engine/ui/message/ui_message_draw_wait_marker.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_field_traversal + bof3_scenario_dialogue_menus_parity` |
| `RW-22.006` | `engine_module` | `decomp/src/engine/ui/message/ui_message_end.c` | Unit/Decoder Tested | Interactive Playable | `bof3_dialogue_parity_test` |
| `RW-22.007` | `engine_module` | `decomp/src/engine/ui/message/ui_message_get_text.c` | Unit/Decoder Tested | Interactive Playable | `bof3_dialogue_parity_test` |
| `RW-22.008` | `engine_module` | `decomp/src/engine/ui/message/ui_message_page.c` | Unit/Decoder Tested | Interactive Playable | `bof3_dialogue_parity_test` |
| `RW-22.009` | `engine_module` | `decomp/src/engine/ui/message/ui_message_request.c` | Unit/Decoder Tested | Interactive Playable | `bof3_dialogue_parity_test` |
| `RW-22.010` | `engine_module` | `decomp/src/engine/ui/message/ui_message_reset.c` | Unit/Decoder Tested | Interactive Playable | `bof3_dialogue_parity_test` |
| `RW-22.011` | `engine_module` | `decomp/src/engine/ui/message/ui_message_restart_request.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_field_traversal + bof3_scenario_dialogue_menus_parity` |
| `RW-22.012` | `engine_module` | `decomp/src/engine/ui/message/ui_message_resume_script.c` | Unit/Decoder Tested | Interactive Playable | `bof3_dialogue_parity_test` |
| `RW-22.013` | `engine_module` | `decomp/src/engine/ui/message/ui_message_rows.c` | Unit/Decoder Tested | Interactive Playable | `bof3_dialogue_parity_test` |
| `RW-22.014` | `engine_module` | `decomp/src/engine/ui/message/ui_message_run_area.c` | Unit/Decoder Tested | Interactive Playable | `bof3_dialogue_parity_test` |
| `RW-22.015` | `engine_module` | `decomp/src/engine/ui/message/ui_message_run_box_end.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_field_traversal + bof3_scenario_dialogue_menus_parity` |
| `RW-22.016` | `engine_module` | `decomp/src/engine/ui/message/ui_message_run_script.c` | Unit/Decoder Tested | Interactive Playable | `bof3_dialogue_parity_test` |
| `RW-22.017` | `engine_module` | `decomp/src/engine/ui/message/ui_message_set_variable.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_field_traversal + bof3_scenario_dialogue_menus_parity` |
| `RW-22.018` | `engine_module` | `decomp/src/engine/ui/message/ui_message_start_area.c` | Unit/Decoder Tested | Interactive Playable | `bof3_dialogue_parity_test` |
| `RW-22.019` | `engine_module` | `decomp/src/engine/ui/message/ui_message_start_request.c` | Unit/Decoder Tested | Interactive Playable | `bof3_dialogue_parity_test` |
| `RW-22.020` | `engine_module` | `decomp/src/engine/ui/message/ui_message_tick_box_end.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_field_traversal + bof3_scenario_dialogue_menus_parity` |
| `RW-22.021` | `engine_module` | `decomp/src/engine/ui/message/ui_message_update_layout.c` | Unit/Decoder Tested | Interactive Playable | `bof3_dialogue_parity_test` |

## RW-23

**Dialogue choices, scroll choices & answer dispatch** — Unit/Decoder: `21 / 21` · Interactive Playable: `21 / 21` · Closure: `Individual` · Parity test: `bof3_dialogue_choice_parity_test`

| Leaf ID | Kind | Decomp Reference | Unit / Decoder Status | Interactive Runtime | Parity Test |
| --- | --- | --- | --- | --- | --- |
| `RW-23.001` | `engine_module` | `decomp/src/engine/ui/message/ui_message_choice_anim.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_field_traversal + bof3_scenario_dialogue_menus_parity` |
| `RW-23.002` | `engine_module` | `decomp/src/engine/ui/message/ui_message_choice_idle.c` | Unit/Decoder Tested | Interactive Playable | `bof3_dialogue_choice_parity_test` |
| `RW-23.003` | `engine_module` | `decomp/src/engine/ui/message/ui_message_dispatch_answer_step.c` | Unit/Decoder Tested | Interactive Playable | `bof3_dialogue_choice_parity_test` |
| `RW-23.004` | `engine_module` | `decomp/src/engine/ui/message/ui_message_dispatch_choice_mode.c` | Unit/Decoder Tested | Interactive Playable | `bof3_dialogue_choice_parity_test` |
| `RW-23.005` | `engine_module` | `decomp/src/engine/ui/message/ui_message_end_after_choice.c` | Unit/Decoder Tested | Interactive Playable | `bof3_dialogue_choice_parity_test` |
| `RW-23.006` | `engine_module` | `decomp/src/engine/ui/message/ui_message_layout_choice_panel.c` | Unit/Decoder Tested | Interactive Playable | `bof3_dialogue_choice_parity_test` |
| `RW-23.007` | `engine_module` | `decomp/src/engine/ui/message/ui_message_next_choice.c` | Unit/Decoder Tested | Interactive Playable | `bof3_dialogue_choice_parity_test` |
| `RW-23.008` | `engine_module` | `decomp/src/engine/ui/message/ui_message_open_choice.c` | Unit/Decoder Tested | Interactive Playable | `bof3_dialogue_choice_parity_test` |
| `RW-23.009` | `engine_module` | `decomp/src/engine/ui/message/ui_message_prev_choice.c` | Unit/Decoder Tested | Interactive Playable | `bof3_dialogue_choice_parity_test` |
| `RW-23.010` | `engine_module` | `decomp/src/engine/ui/message/ui_message_run_choice.c` | Unit/Decoder Tested | Interactive Playable | `bof3_dialogue_choice_parity_test` |
| `RW-23.011` | `engine_module` | `decomp/src/engine/ui/message/ui_message_run_scroll_choice.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_field_traversal + bof3_scenario_dialogue_menus_parity` |
| `RW-23.012` | `engine_module` | `decomp/src/engine/ui/message/ui_message_run_step_close_choice.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_field_traversal + bof3_scenario_dialogue_menus_parity` |
| `RW-23.013` | `engine_module` | `decomp/src/engine/ui/message/ui_message_scroll_choice.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_field_traversal + bof3_scenario_dialogue_menus_parity` |
| `RW-23.014` | `engine_module` | `decomp/src/engine/ui/message/ui_message_tick_choice_timer.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_field_traversal + bof3_scenario_dialogue_menus_parity` |
| `RW-23.015` | `engine_module` | `decomp/src/engine/ui/message/ui_message_toggle_choice_window.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_field_traversal + bof3_scenario_dialogue_menus_parity` |
| `RW-23.016` | `engine_module` | `decomp/src/engine/ui/message/ui_message_update_choice.c` | Unit/Decoder Tested | Interactive Playable | `bof3_dialogue_choice_parity_test` |
| `RW-23.017` | `engine_module` | `decomp/src/engine/ui/message/ui_message_update_choice_input.c` | Unit/Decoder Tested | Interactive Playable | `bof3_dialogue_choice_parity_test` |
| `RW-23.018` | `engine_module` | `decomp/src/engine/ui/message/ui_message_wait_choice_closed.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_field_traversal + bof3_scenario_dialogue_menus_parity` |
| `RW-23.019` | `engine_module` | `decomp/src/engine/ui/message/ui_message_wait_choice_open.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_field_traversal + bof3_scenario_dialogue_menus_parity` |
| `RW-23.020` | `engine_module` | `decomp/src/engine/ui/message/ui_message_wait_choice_ready.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_field_traversal + bof3_scenario_dialogue_menus_parity` |
| `RW-23.021` | `engine_module` | `decomp/src/engine/ui/message_answers/message_answers.c` | Unit/Decoder Tested | Interactive Playable | `bof3_dialogue_choice_parity_test` |

## RW-24

**13-language text shaping, MSDF fonts & localisation overrides** — Unit/Decoder: `11 / 11` · Interactive Playable: `11 / 11` · Closure: `Bulk Enumerating` · Parity test: `bof3_localisation_13lang_parity_test`

| Leaf ID | Kind | Decomp Reference | Unit / Decoder Status | Interactive Runtime | Parity Test |
| --- | --- | --- | --- | --- | --- |
| `RW-24.001` | `engine_module` | `decomp/src/engine/ui/text/ui_icon_draw_cell.c` | Unit/Decoder Tested | Interactive Playable | `bof3_localisation_13lang_parity_test` |
| `RW-24.002` | `engine_module` | `decomp/src/engine/ui/text/ui_list_draw.c` | Unit/Decoder Tested | Interactive Playable | `bof3_localisation_13lang_parity_test` |
| `RW-24.003` | `engine_module` | `decomp/src/engine/ui/text/ui_mode.c` | Unit/Decoder Tested | Interactive Playable | `engine_client_ui + bof3_scenario_dialogue_menus_parity` |
| `RW-24.004` | `engine_module` | `decomp/src/engine/ui/text/ui_sprite_draw.c` | Unit/Decoder Tested | Interactive Playable | `bof3_localisation_13lang_parity_test` |
| `RW-24.005` | `engine_module` | `decomp/src/engine/ui/text/ui_text_clear_format_buffer.c` | Unit/Decoder Tested | Interactive Playable | `engine_client_ui + bof3_scenario_dialogue_menus_parity` |
| `RW-24.006` | `engine_module` | `decomp/src/engine/ui/text/ui_text_draw.c` | Unit/Decoder Tested | Interactive Playable | `bof3_localisation_13lang_parity_test` |
| `RW-24.007` | `engine_module` | `decomp/src/engine/ui/text/ui_text_draw_glyph.c` | Unit/Decoder Tested | Interactive Playable | `bof3_localisation_13lang_parity_test` |
| `RW-24.008` | `engine_module` | `decomp/src/engine/ui/text/ui_window_box.c` | Unit/Decoder Tested | Interactive Playable | `bof3_localisation_13lang_parity_test` |
| `RW-24.009` | `engine_module` | `decomp/src/engine/ui/text/ui_window_draw.c` | Unit/Decoder Tested | Interactive Playable | `bof3_localisation_13lang_parity_test` |
| `RW-24.010` | `engine_module` | `decomp/src/engine/ui/text/ui_window_line.c` | Unit/Decoder Tested | Interactive Playable | `engine_client_ui + bof3_scenario_dialogue_menus_parity` |
| `RW-24.011` | `table` | `table:locales_13lang (sdk/content/src/localization/)` | Unit/Decoder Tested | Interactive Playable | `engine_client_ui + bof3_scenario_dialogue_menus_parity` |

## RW-25

**Party roster, join/swap, active formation & zenny** — Unit/Decoder: `12 / 12` · Interactive Playable: `12 / 12` · Closure: `Individual` · Parity test: `bof3_party_stats_parity_test`

| Leaf ID | Kind | Decomp Reference | Unit / Decoder Status | Interactive Runtime | Parity Test |
| --- | --- | --- | --- | --- | --- |
| `RW-25.001` | `engine_module` | `decomp/src/engine/party/party/party_battlers_clear.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + bof3_rpg_systems_parity` |
| `RW-25.002` | `engine_module` | `decomp/src/engine/party/party/party_battlers_show.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + bof3_rpg_systems_parity` |
| `RW-25.003` | `engine_module` | `decomp/src/engine/party/party/party_join.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + bof3_rpg_systems_parity` |
| `RW-25.004` | `engine_module` | `decomp/src/engine/party/party/party_member_add.c` | Unit/Decoder Tested | Interactive Playable | `bof3_party_stats_parity_test` |
| `RW-25.005` | `engine_module` | `decomp/src/engine/party/party/party_order.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + bof3_rpg_systems_parity` |
| `RW-25.006` | `engine_module` | `decomp/src/engine/party/party/party_run_frame.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + bof3_rpg_systems_parity` |
| `RW-25.007` | `engine_module` | `decomp/src/engine/party/party/party_swap.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + bof3_rpg_systems_parity` |
| `RW-25.008` | `engine_module` | `decomp/src/engine/party/party/party_zenny.c` | Unit/Decoder Tested | Interactive Playable | `bof3_party_stats_parity_test` |
| `RW-25.009` | `engine_module` | `decomp/src/engine/state/mode/game_has_vital_item.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + bof3_rpg_systems_parity` |
| `RW-25.010` | `engine_module` | `decomp/src/engine/state/mode/game_party_flag.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + bof3_rpg_systems_parity` |
| `RW-25.011` | `engine_module` | `decomp/src/engine/state/mode/game_party_size.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + bof3_rpg_systems_parity` |
| `RW-25.012` | `menu_module` | `decomp/src/overlays/menu/shared/Menu_FormationData.inc.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + bof3_rpg_systems_parity` |

## RW-26

**Character stats, HP/AP, XP curve & level-up growth** — Unit/Decoder: `9 / 9` · Interactive Playable: `9 / 9` · Closure: `Individual` · Parity test: `bof3_levelup_parity_test`

| Leaf ID | Kind | Decomp Reference | Unit / Decoder Status | Interactive Runtime | Parity Test |
| --- | --- | --- | --- | --- | --- |
| `RW-26.001` | `engine_module` | `decomp/src/engine/party/character/char_apply_level_ups.c` | Unit/Decoder Tested | Interactive Playable | `bof3_levelup_parity_test` |
| `RW-26.002` | `engine_module` | `decomp/src/engine/party/character/char_clear_status.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + bof3_client_progression_shops_camp` |
| `RW-26.003` | `engine_module` | `decomp/src/engine/party/character/char_hp_ap.c` | Unit/Decoder Tested | Interactive Playable | `bof3_levelup_parity_test` |
| `RW-26.004` | `engine_module` | `decomp/src/engine/party/character/char_rebuild_stats.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + bof3_client_progression_shops_camp` |
| `RW-26.005` | `engine_module` | `decomp/src/engine/party/character/char_restore.c` | Unit/Decoder Tested | Interactive Playable | `bof3_levelup_parity_test` |
| `RW-26.006` | `engine_module` | `decomp/src/engine/party/character/char_stats_add.c` | Unit/Decoder Tested | Interactive Playable | `bof3_levelup_parity_test` |
| `RW-26.007` | `menu_module` | `decomp/src/overlays/menu/shared/Char_GetExpForLevel.inc.c` | Unit/Decoder Tested | Interactive Playable | `bof3_levelup_parity_test` |
| `RW-26.008` | `menu_module` | `decomp/src/overlays/menu/shared/Char_GetExpProgress.inc.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + bof3_client_progression_shops_camp` |
| `RW-26.009` | `menu_module` | `decomp/src/overlays/menu/shared/Menu_DrawExperienceWindow.inc.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + bof3_client_progression_shops_camp` |

## RW-27

**Inventory, items, equipment slots & stat previews** — Unit/Decoder: `17 / 17` · Interactive Playable: `17 / 17` · Closure: `Bulk Enumerating` · Parity test: `bof3_inventory_equip_parity_test`

| Leaf ID | Kind | Decomp Reference | Unit / Decoder Status | Interactive Runtime | Parity Test |
| --- | --- | --- | --- | --- | --- |
| `RW-27.001` | `engine_module` | `decomp/src/engine/party/character/char_apply_accessories.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_progression_shops_camp + games_bof3_retail_tables_parity` |
| `RW-27.002` | `engine_module` | `decomp/src/engine/party/character/char_apply_armor.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_progression_shops_camp + games_bof3_retail_tables_parity` |
| `RW-27.003` | `engine_module` | `decomp/src/engine/party/character/char_apply_weapon.c` | Unit/Decoder Tested | Interactive Playable | `bof3_inventory_equip_parity_test` |
| `RW-27.004` | `engine_module` | `decomp/src/engine/party/character/char_count_equipped.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_progression_shops_camp + games_bof3_retail_tables_parity` |
| `RW-27.005` | `engine_module` | `decomp/src/engine/party/character/char_preview_equip_stats.c` | Unit/Decoder Tested | Interactive Playable | `bof3_inventory_equip_parity_test` |
| `RW-27.006` | `engine_module` | `decomp/src/engine/party/item/item_add.c` | Unit/Decoder Tested | Interactive Playable | `bof3_inventory_equip_parity_test` |
| `RW-27.007` | `engine_module` | `decomp/src/engine/party/item/item_can_equip.c` | Unit/Decoder Tested | Interactive Playable | `bof3_inventory_equip_parity_test` |
| `RW-27.008` | `engine_module` | `decomp/src/engine/party/item/item_count.c` | Unit/Decoder Tested | Interactive Playable | `bof3_inventory_equip_parity_test` |
| `RW-27.009` | `engine_module` | `decomp/src/engine/party/item/item_description.c` | Unit/Decoder Tested | Interactive Playable | `bof3_inventory_equip_parity_test` |
| `RW-27.010` | `engine_module` | `decomp/src/engine/party/item/item_equipability.c` | Unit/Decoder Tested | Interactive Playable | `bof3_inventory_equip_parity_test` |
| `RW-27.011` | `engine_module` | `decomp/src/engine/party/item/item_flags.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_progression_shops_camp + games_bof3_retail_tables_parity` |
| `RW-27.012` | `engine_module` | `decomp/src/engine/party/item/item_icon.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_progression_shops_camp + games_bof3_retail_tables_parity` |
| `RW-27.013` | `engine_module` | `decomp/src/engine/party/item/item_passes_test.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_progression_shops_camp + games_bof3_retail_tables_parity` |
| `RW-27.014` | `engine_module` | `decomp/src/engine/party/item/item_power.c` | Unit/Decoder Tested | Interactive Playable | `bof3_inventory_equip_parity_test` |
| `RW-27.015` | `engine_module` | `decomp/src/engine/party/item/item_record.c` | Unit/Decoder Tested | Interactive Playable | `bof3_inventory_equip_parity_test` |
| `RW-27.016` | `engine_module` | `decomp/src/engine/party/item/item_remove.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_progression_shops_camp + games_bof3_retail_tables_parity` |
| `RW-27.017` | `engine_module` | `decomp/src/engine/party/item/item_vital.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_progression_shops_camp + games_bof3_retail_tables_parity` |

## RW-28

**Abilities, AP costs, elements & field/battle usability** — Unit/Decoder: `7 / 7` · Interactive Playable: `7 / 7` · Closure: `Bulk Enumerating` · Parity test: `bof3_abilities_parity_test`

| Leaf ID | Kind | Decomp Reference | Unit / Decoder Status | Interactive Runtime | Parity Test |
| --- | --- | --- | --- | --- | --- |
| `RW-28.001` | `engine_module` | `decomp/src/engine/party/character/char_abilities.c` | Unit/Decoder Tested | Interactive Playable | `bof3_abilities_parity_test` |
| `RW-28.002` | `engine_module` | `decomp/src/engine/party/character/char_ability_add.c` | Unit/Decoder Tested | Interactive Playable | `bof3_abilities_parity_test` |
| `RW-28.003` | `engine_module` | `decomp/src/engine/party/character/char_ability_get_cost.c` | Unit/Decoder Tested | Interactive Playable | `bof3_abilities_parity_test` |
| `RW-28.004` | `engine_module` | `decomp/src/engine/party/character/char_ability_get_element.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + bof3_client_progression_shops_camp` |
| `RW-28.005` | `engine_module` | `decomp/src/engine/party/character/char_can_use_ability.c` | Unit/Decoder Tested | Interactive Playable | `bof3_abilities_parity_test` |
| `RW-28.006` | `engine_module` | `decomp/src/engine/party/party/party_abilities.c` | Unit/Decoder Tested | Interactive Playable | `bof3_abilities_parity_test` |
| `RW-28.007` | `engine_module` | `decomp/src/engine/party/party/party_count_abilities.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + bof3_client_progression_shops_camp` |

## RW-29

**Masters apprenticeship, stat growth modifiers & skill rewards** — Unit/Decoder: `4 / 4` · Interactive Playable: `4 / 4` · Closure: `Bulk Enumerating` · Parity test: `bof3_masters_parity_test`

| Leaf ID | Kind | Decomp Reference | Unit / Decoder Status | Interactive Runtime | Parity Test |
| --- | --- | --- | --- | --- | --- |
| `RW-29.001` | `engine_module` | `decomp/src/engine/party/character/char_apply_master.c` | Unit/Decoder Tested | Interactive Playable | `bof3_masters_parity_test` |
| `RW-29.002` | `menu_module` | `decomp/src/overlays/menu/sisyou/00/master.c` | Unit/Decoder Tested | Interactive Playable | `bof3_masters_parity_test` |
| `RW-29.003` | `menu_module` | `decomp/src/overlays/menu/sisyou/00/master_stock.c` | Unit/Decoder Tested | Interactive Playable | `bof3_masters_parity_test` |
| `RW-29.004` | `menu_module` | `decomp/src/overlays/menu/sisyou/00/master_windows.c` | Unit/Decoder Tested | Interactive Playable | `bof3_masters_parity_test` |

## RW-30

**Skill Notes (Skill Ink & Inoculation / transfer)** — Unit/Decoder: `3 / 3` · Interactive Playable: `3 / 3` · Closure: `Individual` · Parity test: `bof3_skill_notes_parity_test`

| Leaf ID | Kind | Decomp Reference | Unit / Decoder Status | Interactive Runtime | Parity Test |
| --- | --- | --- | --- | --- | --- |
| `RW-30.001` | `menu_module` | `decomp/src/overlays/menu/shop/00/menu_ability_stock.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-30.002` | `menu_module` | `decomp/src/overlays/menu/shop/00/menu_inoculation.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-30.003` | `menu_module` | `decomp/src/overlays/menu/shop/00/menu_skill_ink.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |

## RW-31

**Dragon Genes collection, fusion matrix & Dragon Forms** — Unit/Decoder: `2 / 2` · Interactive Playable: `2 / 2` · Closure: `Bulk Enumerating` · Parity test: `bof3_dragon_genes_parity_test`

| Leaf ID | Kind | Decomp Reference | Unit / Decoder Status | Interactive Runtime | Parity Test |
| --- | --- | --- | --- | --- | --- |
| `RW-31.001` | `battle_module` | `decomp/src/overlays/battle/battle/03/battle_form_change.c` | Unit/Decoder Tested | Interactive Playable | `bof3_dragon_genes_parity_test` |
| `RW-31.002` | `battle_module` | `decomp/src/overlays/battle/battle/15/battle_gene_menu.c` | Unit/Decoder Tested | Interactive Playable | `bof3_dragon_genes_parity_test` |

## RW-32

**Main menu (Items, Skills, Equip, Status, Formation, Config)** — Unit/Decoder: `40 / 40` · Interactive Playable: `40 / 40` · Closure: `Individual` · Parity test: `bof3_main_menu_parity_test`

| Leaf ID | Kind | Decomp Reference | Unit / Decoder Status | Interactive Runtime | Parity Test |
| --- | --- | --- | --- | --- | --- |
| `RW-32.001` | `engine_module` | `decomp/src/engine/state/mode/game_menus.c` | Unit/Decoder Tested | Interactive Playable | `bof3_main_menu_parity_test` |
| `RW-32.002` | `engine_module` | `decomp/src/engine/ui/menu/menu_panel.c` | Unit/Decoder Tested | Interactive Playable | `bof3_main_menu_parity_test` |
| `RW-32.003` | `engine_module` | `decomp/src/engine/ui/menu/ui_cursor_draw.c` | Unit/Decoder Tested | Interactive Playable | `bof3_main_menu_parity_test` |
| `RW-32.004` | `engine_module` | `decomp/src/engine/ui/menu/ui_cursor_name.c` | Unit/Decoder Tested | Interactive Playable | `bof3_main_menu_parity_test` |
| `RW-32.005` | `engine_module` | `decomp/src/engine/ui/menu/ui_panel_mode.c` | Unit/Decoder Tested | Interactive Playable | `bof3_main_menu_parity_test` |
| `RW-32.006` | `engine_module` | `decomp/src/engine/ui/menu/ui_panel_open_master.c` | Unit/Decoder Tested | Interactive Playable | `bof3_main_menu_parity_test` |
| `RW-32.007` | `engine_module` | `decomp/src/engine/ui/menu/ui_panel_slide.c` | Unit/Decoder Tested | Interactive Playable | `bof3_main_menu_parity_test` |
| `RW-32.008` | `engine_module` | `decomp/src/engine/ui/menu/ui_scroll_list.c` | Unit/Decoder Tested | Interactive Playable | `bof3_main_menu_parity_test` |
| `RW-32.009` | `engine_module` | `decomp/src/engine/ui/menu/ui_window_wait_effect.c` | Unit/Decoder Tested | Interactive Playable | `bof3_main_menu_parity_test` |
| `RW-32.010` | `menu_module` | `decomp/src/overlays/menu/shared/Menu_DrawAbilityList.inc.c` | Unit/Decoder Tested | Interactive Playable | `bof3_main_menu_parity_test` |
| `RW-32.011` | `menu_module` | `decomp/src/overlays/menu/shared/Menu_DrawCharacterWindow.inc.c` | Unit/Decoder Tested | Interactive Playable | `bof3_main_menu_parity_test` |
| `RW-32.012` | `menu_module` | `decomp/src/overlays/menu/shared/Menu_DrawCommandWindows.inc.c` | Unit/Decoder Tested | Interactive Playable | `bof3_main_menu_parity_test` |
| `RW-32.013` | `menu_module` | `decomp/src/overlays/menu/shared/Menu_DrawCursorFrame.inc.c` | Unit/Decoder Tested | Interactive Playable | `bof3_main_menu_parity_test` |
| `RW-32.014` | `menu_module` | `decomp/src/overlays/menu/shared/Menu_DrawEquipChoiceWindow.inc.c` | Unit/Decoder Tested | Interactive Playable | `bof3_main_menu_parity_test` |
| `RW-32.015` | `menu_module` | `decomp/src/overlays/menu/shared/Menu_DrawEquipCompare.inc.c` | Unit/Decoder Tested | Interactive Playable | `bof3_main_menu_parity_test` |
| `RW-32.016` | `menu_module` | `decomp/src/overlays/menu/shared/Menu_DrawEquipStatWindow.inc.c` | Unit/Decoder Tested | Interactive Playable | `bof3_main_menu_parity_test` |
| `RW-32.017` | `menu_module` | `decomp/src/overlays/menu/shared/Menu_DrawEquipmentRows.inc.c` | Unit/Decoder Tested | Interactive Playable | `bof3_main_menu_parity_test` |
| `RW-32.018` | `menu_module` | `decomp/src/overlays/menu/shared/Menu_DrawInventoryWindow.inc.c` | Unit/Decoder Tested | Interactive Playable | `bof3_main_menu_parity_test` |
| `RW-32.019` | `menu_module` | `decomp/src/overlays/menu/shared/Menu_DrawPanelFrame.inc.c` | Unit/Decoder Tested | Interactive Playable | `bof3_main_menu_parity_test` |
| `RW-32.020` | `menu_module` | `decomp/src/overlays/menu/shared/Menu_DrawPortraitLine.inc.c` | Unit/Decoder Tested | Interactive Playable | `bof3_main_menu_parity_test` |
| `RW-32.021` | `menu_module` | `decomp/src/overlays/menu/shared/Menu_DrawStatPanels.inc.c` | Unit/Decoder Tested | Interactive Playable | `bof3_main_menu_parity_test` |
| `RW-32.022` | `menu_module` | `decomp/src/overlays/menu/shared/Menu_DrawWindowFrames.inc.c` | Unit/Decoder Tested | Interactive Playable | `bof3_main_menu_parity_test` |
| `RW-32.023` | `menu_module` | `decomp/src/overlays/menu/shared/Menu_SwapBytes.inc.c` | Unit/Decoder Tested | Interactive Playable | `bof3_main_menu_parity_test` |
| `RW-32.024` | `menu_module` | `decomp/src/overlays/menu/start/08/menu_ability_use.c` | Unit/Decoder Tested | Interactive Playable | `bof3_main_menu_parity_test` |
| `RW-32.025` | `menu_module` | `decomp/src/overlays/menu/start/08/menu_config.c` | Unit/Decoder Tested | Interactive Playable | `bof3_main_menu_parity_test` |
| `RW-32.026` | `menu_module` | `decomp/src/overlays/menu/start/08/menu_config_window.c` | Unit/Decoder Tested | Interactive Playable | `bof3_main_menu_parity_test` |
| `RW-32.027` | `menu_module` | `decomp/src/overlays/menu/start/08/menu_equip_windows.c` | Unit/Decoder Tested | Interactive Playable | `bof3_main_menu_parity_test` |
| `RW-32.028` | `menu_module` | `decomp/src/overlays/menu/start/08/menu_glyphs.c` | Unit/Decoder Tested | Interactive Playable | `bof3_main_menu_parity_test` |
| `RW-32.029` | `menu_module` | `decomp/src/overlays/menu/start/08/menu_inventory_count_format.c` | Unit/Decoder Tested | Interactive Playable | `bof3_main_menu_parity_test` |
| `RW-32.030` | `menu_module` | `decomp/src/overlays/menu/start/08/menu_inventory_windows.c` | Unit/Decoder Tested | Interactive Playable | `bof3_main_menu_parity_test` |
| `RW-32.031` | `menu_module` | `decomp/src/overlays/menu/start/08/menu_item_use.c` | Unit/Decoder Tested | Interactive Playable | `bof3_main_menu_parity_test` |
| `RW-32.032` | `menu_module` | `decomp/src/overlays/menu/start/08/menu_start.c` | Unit/Decoder Tested | Interactive Playable | `bof3_main_menu_parity_test` |
| `RW-32.033` | `menu_module` | `decomp/src/overlays/menu/start/08/menu_start_cursor_reset.c` | Unit/Decoder Tested | Interactive Playable | `bof3_main_menu_parity_test` |
| `RW-32.034` | `menu_module` | `decomp/src/overlays/menu/start/08/menu_start_items.c` | Unit/Decoder Tested | Interactive Playable | `bof3_main_menu_parity_test` |
| `RW-32.035` | `menu_module` | `decomp/src/overlays/menu/start/08/menu_start_panels.c` | Unit/Decoder Tested | Interactive Playable | `bof3_main_menu_parity_test` |
| `RW-32.036` | `menu_module` | `decomp/src/overlays/menu/start/08/menu_start_party.c` | Unit/Decoder Tested | Interactive Playable | `bof3_main_menu_parity_test` |
| `RW-32.037` | `menu_module` | `decomp/src/overlays/menu/start/08/menu_start_party_cards.c` | Unit/Decoder Tested | Interactive Playable | `bof3_main_menu_parity_test` |
| `RW-32.038` | `menu_module` | `decomp/src/overlays/menu/start/08/menu_start_skills.c` | Unit/Decoder Tested | Interactive Playable | `bof3_main_menu_parity_test` |
| `RW-32.039` | `menu_module` | `decomp/src/overlays/menu/start/08/menu_stat_format.c` | Unit/Decoder Tested | Interactive Playable | `bof3_main_menu_parity_test` |
| `RW-32.040` | `menu_module` | `decomp/src/overlays/menu/start/08/menu_windows.c` | Unit/Decoder Tested | Interactive Playable | `bof3_main_menu_parity_test` |

## RW-33

**Shops (Buy, Sell, Sell-Only) & Inns (Rest, Save, Party Swap)** — Unit/Decoder: `17 / 17` · Interactive Playable: `17 / 17` · Closure: `Bulk Enumerating` · Parity test: `bof3_playable_slice_test`

| Leaf ID | Kind | Decomp Reference | Unit / Decoder Status | Interactive Runtime | Parity Test |
| --- | --- | --- | --- | --- | --- |
| `RW-33.001` | `menu_module` | `decomp/src/overlays/menu/shop/00/inn_step_handlers.c` | Unit/Decoder Tested | Interactive Playable | `bof3_playable_slice_test` |
| `RW-33.002` | `menu_module` | `decomp/src/overlays/menu/shop/00/menu_clut_strip_cells.c` | Unit/Decoder Tested | Interactive Playable | `bof3_playable_slice_test` |
| `RW-33.003` | `menu_module` | `decomp/src/overlays/menu/shop/00/menu_equip_choice_ids.c` | Unit/Decoder Tested | Interactive Playable | `bof3_playable_slice_test` |
| `RW-33.004` | `menu_module` | `decomp/src/overlays/menu/shop/00/menu_equip_windows.c` | Unit/Decoder Tested | Interactive Playable | `bof3_playable_slice_test` |
| `RW-33.005` | `menu_module` | `decomp/src/overlays/menu/shop/00/menu_inn_rest.c` | Unit/Decoder Tested | Interactive Playable | `bof3_playable_slice_test` |
| `RW-33.006` | `menu_module` | `decomp/src/overlays/menu/shop/00/menu_inn_save.c` | Unit/Decoder Tested | Interactive Playable | `bof3_playable_slice_test` |
| `RW-33.007` | `menu_module` | `decomp/src/overlays/menu/shop/00/menu_inventory_count_format.c` | Unit/Decoder Tested | Interactive Playable | `bof3_playable_slice_test` |
| `RW-33.008` | `menu_module` | `decomp/src/overlays/menu/shop/00/menu_inventory_windows.c` | Unit/Decoder Tested | Interactive Playable | `bof3_playable_slice_test` |
| `RW-33.009` | `menu_module` | `decomp/src/overlays/menu/shop/00/menu_party_swap.c` | Unit/Decoder Tested | Interactive Playable | `bof3_playable_slice_test` |
| `RW-33.010` | `menu_module` | `decomp/src/overlays/menu/shop/00/menu_windows.c` | Unit/Decoder Tested | Interactive Playable | `bof3_playable_slice_test` |
| `RW-33.011` | `menu_module` | `decomp/src/overlays/menu/shop/00/shop.c` | Unit/Decoder Tested | Interactive Playable | `bof3_playable_slice_test` |
| `RW-33.012` | `menu_module` | `decomp/src/overlays/menu/shop/00/shop_category_labels.c` | Unit/Decoder Tested | Interactive Playable | `bof3_playable_slice_test` |
| `RW-33.013` | `menu_module` | `decomp/src/overlays/menu/shop/00/shop_data_2.c` | Unit/Decoder Tested | Interactive Playable | `bof3_playable_slice_test` |
| `RW-33.014` | `menu_module` | `decomp/src/overlays/menu/shop/00/shop_message_step_handlers.c` | Unit/Decoder Tested | Interactive Playable | `bof3_playable_slice_test` |
| `RW-33.015` | `menu_module` | `decomp/src/overlays/menu/shop/00/shop_panels.c` | Unit/Decoder Tested | Interactive Playable | `bof3_playable_slice_test` |
| `RW-33.016` | `menu_module` | `decomp/src/overlays/menu/shop/00/shop_sell_only_sell_step_handlers.c` | Unit/Decoder Tested | Interactive Playable | `bof3_playable_slice_test` |
| `RW-33.017` | `menu_module` | `decomp/src/overlays/menu/shop/00/shop_step9.c` | Unit/Decoder Tested | Interactive Playable | `bof3_playable_slice_test` |

## RW-34

**Camp screen (rest, party swap, talk, save, exit)** — Unit/Decoder: `3 / 3` · Interactive Playable: `3 / 3` · Closure: `Individual` · Parity test: `bof3_camp_parity_test`

| Leaf ID | Kind | Decomp Reference | Unit / Decoder Status | Interactive Runtime | Parity Test |
| --- | --- | --- | --- | --- | --- |
| `RW-34.001` | `menu_module` | `decomp/src/overlays/menu/start/08/menu_camp.c` | Unit/Decoder Tested | Interactive Playable | `bof3_camp_parity_test` |
| `RW-34.002` | `menu_module` | `decomp/src/overlays/menu/start/08/menu_camp_exit.c` | Unit/Decoder Tested | Interactive Playable | `bof3_camp_parity_test` |
| `RW-34.003` | `menu_module` | `decomp/src/overlays/menu/start/08/menu_camp_screen.c` | Unit/Decoder Tested | Interactive Playable | `bof3_camp_parity_test` |

## RW-35

**Semantic Save / Load & mod-namespaced save persistence** — Unit/Decoder: `10 / 10` · Interactive Playable: `10 / 10` · Closure: `Individual` · Parity test: `bof3_playable_slice_test`

| Leaf ID | Kind | Decomp Reference | Unit / Decoder Status | Interactive Runtime | Parity Test |
| --- | --- | --- | --- | --- | --- |
| `RW-35.001` | `menu_module` | `decomp/src/overlays/menu/shared/SAVE_DrawPortTabs.inc.c` | Unit/Decoder Tested | Interactive Playable | `bof3_playable_slice + bof3_diary + bof3_client_boot_title_controls` |
| `RW-35.002` | `menu_module` | `decomp/src/overlays/menu/shared/SAVE_DrawSlot.inc.c` | Unit/Decoder Tested | Interactive Playable | `bof3_playable_slice + bof3_diary + bof3_client_boot_title_controls` |
| `RW-35.003` | `menu_module` | `decomp/src/overlays/menu/shared/SAVE_DrawSlots.inc.c` | Unit/Decoder Tested | Interactive Playable | `bof3_playable_slice + bof3_diary + bof3_client_boot_title_controls` |
| `RW-35.004` | `menu_module` | `decomp/src/overlays/menu/shop/00/menu_save_slots.c` | Unit/Decoder Tested | Interactive Playable | `bof3_playable_slice + bof3_diary + bof3_client_boot_title_controls` |
| `RW-35.005` | `menu_module` | `decomp/src/overlays/menu/shop/00/menu_save_slots_data_2.c` | Unit/Decoder Tested | Interactive Playable | `bof3_playable_slice + bof3_diary + bof3_client_boot_title_controls` |
| `RW-35.006` | `menu_module` | `decomp/src/overlays/menu/shop/00/save_slot_level_format.c` | Unit/Decoder Tested | Interactive Playable | `bof3_playable_slice + bof3_diary + bof3_client_boot_title_controls` |
| `RW-35.007` | `menu_module` | `decomp/src/overlays/menu/start/08/menu_load_game.c` | Unit/Decoder Tested | Interactive Playable | `bof3_playable_slice + bof3_diary + bof3_client_boot_title_controls` |
| `RW-35.008` | `menu_module` | `decomp/src/overlays/menu/start/08/save_slot_level_format.c` | Unit/Decoder Tested | Interactive Playable | `bof3_playable_slice + bof3_diary + bof3_client_boot_title_controls` |
| `RW-35.009` | `menu_module` | `decomp/src/overlays/menu/start/09/overlay_data.c` | Unit/Decoder Tested | Interactive Playable | `bof3_playable_slice + bof3_diary + bof3_client_boot_title_controls` |
| `RW-35.010` | `menu_module` | `decomp/src/overlays/menu/start/09/save_card.c` | Unit/Decoder Tested | Interactive Playable | `bof3_playable_slice + bof3_diary + bof3_client_boot_title_controls` |

## RW-36

**Battle flow, init, enemy setup, party scaling & round lifecycle** — Unit/Decoder: `17 / 17` · Interactive Playable: `17 / 17` · Closure: `Individual` · Parity test: `bof3_playable_slice_test`

| Leaf ID | Kind | Decomp Reference | Unit / Decoder Status | Interactive Runtime | Parity Test |
| --- | --- | --- | --- | --- | --- |
| `RW-36.001` | `battle_module` | `decomp/src/overlays/battle/battle/03/battle_data.c` | Unit/Decoder Tested | Interactive Playable | `bof3_playable_slice_test` |
| `RW-36.002` | `battle_module` | `decomp/src/overlays/battle/battle/03/battle_end.c` | Unit/Decoder Tested | Interactive Playable | `bof3_playable_slice_test` |
| `RW-36.003` | `battle_module` | `decomp/src/overlays/battle/battle/03/battle_events.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_unrestricted_battle + bof3_client_boss_dragon_parity` |
| `RW-36.004` | `battle_module` | `decomp/src/overlays/battle/battle/03/battle_flow.c` | Unit/Decoder Tested | Interactive Playable | `bof3_playable_slice_test` |
| `RW-36.005` | `battle_module` | `decomp/src/overlays/battle/battle/03/battle_party.c` | Unit/Decoder Tested | Interactive Playable | `bof3_playable_slice_test` |
| `RW-36.006` | `battle_module` | `decomp/src/overlays/battle/battle/03/battle_party_stats.c` | Unit/Decoder Tested | Interactive Playable | `bof3_playable_slice_test` |
| `RW-36.007` | `battle_module` | `decomp/src/overlays/battle/battle/03/battle_round_end.c` | Unit/Decoder Tested | Interactive Playable | `bof3_playable_slice_test` |
| `RW-36.008` | `battle_module` | `decomp/src/overlays/battle/battle/03/battle_slot_state.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_unrestricted_battle + bof3_client_boss_dragon_parity` |
| `RW-36.009` | `battle_module` | `decomp/src/overlays/battle/battle/15/battle_action_effect.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_unrestricted_battle + bof3_client_boss_dragon_parity` |
| `RW-36.010` | `battle_module` | `decomp/src/overlays/battle/battle/15/battle_enemy_records.c` | Unit/Decoder Tested | Interactive Playable | `bof3_playable_slice_test` |
| `RW-36.011` | `battle_module` | `decomp/src/overlays/battle/battle/15/battle_enemy_roster.c` | Unit/Decoder Tested | Interactive Playable | `bof3_playable_slice_test` |
| `RW-36.012` | `battle_module` | `decomp/src/overlays/battle/battle/15/battle_enemy_setup.c` | Unit/Decoder Tested | Interactive Playable | `bof3_playable_slice_test` |
| `RW-36.013` | `battle_module` | `decomp/src/overlays/battle/battle/15/battle_init_enemy.c` | Unit/Decoder Tested | Interactive Playable | `bof3_playable_slice_test` |
| `RW-36.014` | `battle_module` | `decomp/src/overlays/battle/battle/15/battle_party_rescale.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_unrestricted_battle + bof3_client_boss_dragon_parity` |
| `RW-36.015` | `engine_module` | `decomp/src/engine/state/battle/game_battle_entry.c` | Unit/Decoder Tested | Interactive Playable | `bof3_playable_slice_test` |
| `RW-36.016` | `engine_module` | `decomp/src/engine/state/battle/game_battle_start.c` | Unit/Decoder Tested | Interactive Playable | `bof3_playable_slice_test` |
| `RW-36.017` | `engine_module` | `decomp/src/engine/state/battle/game_battle_start_scripted.c` | Unit/Decoder Tested | Interactive Playable | `bof3_playable_slice_test` |

## RW-37

**Turn order (AGL, EX-Turn), turn queue & action dispatch** — Unit/Decoder: `5 / 5` · Interactive Playable: `5 / 5` · Closure: `Individual` · Parity test: `bof3_battle_turn_order_parity_test`

| Leaf ID | Kind | Decomp Reference | Unit / Decoder Status | Interactive Runtime | Parity Test |
| --- | --- | --- | --- | --- | --- |
| `RW-37.001` | `battle_module` | `decomp/src/overlays/battle/battle/03/battle_turn_order.c` | Unit/Decoder Tested | Interactive Playable | `bof3_battle_turn_order_parity_test` |
| `RW-37.002` | `battle_module` | `decomp/src/overlays/battle/battle/03/battle_turn_queue.c` | Unit/Decoder Tested | Interactive Playable | `bof3_battle_turn_order_parity_test` |
| `RW-37.003` | `battle_module` | `decomp/src/overlays/battle/battle/03/battle_turns.c` | Unit/Decoder Tested | Interactive Playable | `bof3_battle_turn_order_parity_test` |
| `RW-37.004` | `battle_module` | `decomp/src/overlays/battle/battle/15/battle_actions.c` | Unit/Decoder Tested | Interactive Playable | `bof3_battle_turn_order_parity_test` |
| `RW-37.005` | `battle_module` | `decomp/src/overlays/battle/battle/15/battle_effect_dispatch.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_unrestricted_battle + bof3_battle_minigames_campaign_parity` |

## RW-38

**Battle commands (Attack, Ability, Defend, Item, Equip, Examine/Learn, Escape)** — Unit/Decoder: `10 / 10` · Interactive Playable: `10 / 10` · Closure: `Individual` · Parity test: `bof3_battle_commands_parity_test`

| Leaf ID | Kind | Decomp Reference | Unit / Decoder Status | Interactive Runtime | Parity Test |
| --- | --- | --- | --- | --- | --- |
| `RW-38.001` | `battle_module` | `decomp/src/overlays/battle/battle/03/battle_ability_select.c` | Unit/Decoder Tested | Interactive Playable | `bof3_battle_commands_parity_test` |
| `RW-38.002` | `battle_module` | `decomp/src/overlays/battle/battle/03/battle_commands.c` | Unit/Decoder Tested | Interactive Playable | `bof3_battle_commands_parity_test` |
| `RW-38.003` | `battle_module` | `decomp/src/overlays/battle/battle/15/Battle_CommandGridIconStart.c` | Unit/Decoder Tested | Interactive Playable | `bof3_battle_commands_parity_test` |
| `RW-38.004` | `battle_module` | `decomp/src/overlays/battle/battle/15/battle_ability_command.c` | Unit/Decoder Tested | Interactive Playable | `bof3_battle_commands_parity_test` |
| `RW-38.005` | `battle_module` | `decomp/src/overlays/battle/battle/15/battle_attack_command.c` | Unit/Decoder Tested | Interactive Playable | `bof3_battle_commands_parity_test` |
| `RW-38.006` | `battle_module` | `decomp/src/overlays/battle/battle/15/battle_command_text.c` | Unit/Decoder Tested | Interactive Playable | `bof3_battle_commands_parity_test` |
| `RW-38.007` | `battle_module` | `decomp/src/overlays/battle/battle/15/battle_equip_command.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + bof3_client_unrestricted_battle` |
| `RW-38.008` | `battle_module` | `decomp/src/overlays/battle/battle/15/battle_escape.c` | Unit/Decoder Tested | Interactive Playable | `bof3_battle_commands_parity_test` |
| `RW-38.009` | `battle_module` | `decomp/src/overlays/battle/battle/15/battle_examine_command.c` | Unit/Decoder Tested | Interactive Playable | `bof3_battle_commands_parity_test` |
| `RW-38.010` | `battle_module` | `decomp/src/overlays/battle/battle/15/battle_item_command.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + bof3_client_unrestricted_battle` |

## RW-39

**Damage, accuracy, crit, counter, elemental & range formulas** — Unit/Decoder: `3 / 3` · Interactive Playable: `3 / 3` · Closure: `Individual` · Parity test: `bof3_battle_damage_parity_test`

| Leaf ID | Kind | Decomp Reference | Unit / Decoder Status | Interactive Runtime | Parity Test |
| --- | --- | --- | --- | --- | --- |
| `RW-39.001` | `battle_module` | `decomp/src/overlays/battle/battle/03/battle_damage.c` | Unit/Decoder Tested | Interactive Playable | `bof3_battle_damage_parity_test` |
| `RW-39.002` | `battle_module` | `decomp/src/overlays/battle/battle/15/battle_damage_rules.c` | Unit/Decoder Tested | Interactive Playable | `bof3_battle_damage_parity_test` |
| `RW-39.003` | `battle_module` | `decomp/src/overlays/battle/battle/15/battle_range.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + bof3_native_oracle_parity` |

## RW-40

**Status ailments, buffs/debuffs, counters & turn-end ticks** — Unit/Decoder: `8 / 8` · Interactive Playable: `8 / 8` · Closure: `Bulk Enumerating` · Parity test: `bof3_battle_status_parity_test`

| Leaf ID | Kind | Decomp Reference | Unit / Decoder Status | Interactive Runtime | Parity Test |
| --- | --- | --- | --- | --- | --- |
| `RW-40.001` | `battle_module` | `decomp/src/overlays/battle/battle/03/battle_ailments.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + bof3_battle_minigames_campaign_parity` |
| `RW-40.002` | `battle_module` | `decomp/src/overlays/battle/battle/03/battle_effects.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + bof3_battle_minigames_campaign_parity` |
| `RW-40.003` | `battle_module` | `decomp/src/overlays/battle/battle/03/battle_status_fade.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + bof3_battle_minigames_campaign_parity` |
| `RW-40.004` | `battle_module` | `decomp/src/overlays/battle/battle/15/battle_ability_effects.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + bof3_battle_minigames_campaign_parity` |
| `RW-40.005` | `battle_module` | `decomp/src/overlays/battle/battle/15/battle_actor_effects.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + bof3_battle_minigames_campaign_parity` |
| `RW-40.006` | `battle_module` | `decomp/src/overlays/battle/battle/15/battle_enemy_event_effects.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + bof3_battle_minigames_campaign_parity` |
| `RW-40.007` | `battle_module` | `decomp/src/overlays/battle/battle/15/battle_item_effects.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + bof3_battle_minigames_campaign_parity` |
| `RW-40.008` | `battle_module` | `decomp/src/overlays/battle/battle/15/battle_selection_effects.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + bof3_battle_minigames_campaign_parity` |

## RW-41

**Enemy AI, scripted battle events & 35 Boss overlays** — Unit/Decoder: `38 / 38` · Interactive Playable: `38 / 38` · Closure: `Bulk Enumerating` · Parity test: `bof3_boss_ai_enumerating_parity_test`

| Leaf ID | Kind | Decomp Reference | Unit / Decoder Status | Interactive Runtime | Parity Test |
| --- | --- | --- | --- | --- | --- |
| `RW-41.001` | `battle_module` | `decomp/src/overlays/battle/battle/03/battle_enemy_ai.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-41.002` | `battle_module` | `decomp/src/overlays/battle/battle/03/battle_enemy_events.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-41.003` | `battle_module` | `decomp/src/overlays/battle/battle/15/battle_enemy_events.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-41.004` | `boss_overlay` | `decomp/src/overlays/boss/boss001/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-41.005` | `boss_overlay` | `decomp/src/overlays/boss/boss002/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-41.006` | `boss_overlay` | `decomp/src/overlays/boss/boss004/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-41.007` | `boss_overlay` | `decomp/src/overlays/boss/boss007/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-41.008` | `boss_overlay` | `decomp/src/overlays/boss/boss008/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-41.009` | `boss_overlay` | `decomp/src/overlays/boss/boss012/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-41.010` | `boss_overlay` | `decomp/src/overlays/boss/boss013/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-41.011` | `boss_overlay` | `decomp/src/overlays/boss/boss014/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-41.012` | `boss_overlay` | `decomp/src/overlays/boss/boss015/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-41.013` | `boss_overlay` | `decomp/src/overlays/boss/boss017/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-41.014` | `boss_overlay` | `decomp/src/overlays/boss/boss018/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-41.015` | `boss_overlay` | `decomp/src/overlays/boss/boss021/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-41.016` | `boss_overlay` | `decomp/src/overlays/boss/boss022/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-41.017` | `boss_overlay` | `decomp/src/overlays/boss/boss023/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-41.018` | `boss_overlay` | `decomp/src/overlays/boss/boss024/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-41.019` | `boss_overlay` | `decomp/src/overlays/boss/boss025/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-41.020` | `boss_overlay` | `decomp/src/overlays/boss/boss028/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-41.021` | `boss_overlay` | `decomp/src/overlays/boss/boss029/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-41.022` | `boss_overlay` | `decomp/src/overlays/boss/boss030/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-41.023` | `boss_overlay` | `decomp/src/overlays/boss/boss031/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-41.024` | `boss_overlay` | `decomp/src/overlays/boss/boss032/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-41.025` | `boss_overlay` | `decomp/src/overlays/boss/boss033/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-41.026` | `boss_overlay` | `decomp/src/overlays/boss/boss034/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-41.027` | `boss_overlay` | `decomp/src/overlays/boss/boss035/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-41.028` | `boss_overlay` | `decomp/src/overlays/boss/boss036/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-41.029` | `boss_overlay` | `decomp/src/overlays/boss/boss037/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-41.030` | `boss_overlay` | `decomp/src/overlays/boss/boss038/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-41.031` | `boss_overlay` | `decomp/src/overlays/boss/boss040/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-41.032` | `boss_overlay` | `decomp/src/overlays/boss/boss042/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-41.033` | `boss_overlay` | `decomp/src/overlays/boss/boss049/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-41.034` | `boss_overlay` | `decomp/src/overlays/boss/boss050/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-41.035` | `boss_overlay` | `decomp/src/overlays/boss/boss051/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-41.036` | `boss_overlay` | `decomp/src/overlays/boss/boss052/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-41.037` | `boss_overlay` | `decomp/src/overlays/boss/boss054/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-41.038` | `boss_overlay` | `decomp/src/overlays/boss/boss055/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |

## RW-42

**124 Battle Magic/Spell effects (`bmagic`) & 19 Playable Form overlays (`plchar`)** — Unit/Decoder: `144 / 144` · Interactive Playable: `144 / 144` · Closure: `Bulk Enumerating` · Parity test: `bof3_spells_forms_enumerating_parity_test`

| Leaf ID | Kind | Decomp Reference | Unit / Decoder Status | Interactive Runtime | Parity Test |
| --- | --- | --- | --- | --- | --- |
| `RW-42.001` | `battle_module` | `decomp/src/overlays/battle/battle/15/battle_spell_effects.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.002` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic001/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.003` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic002/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.004` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic003/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.005` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic004/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.006` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic006/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.007` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic008/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.008` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic009/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.009` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic010/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.010` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic012/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.011` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic013/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.012` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic015/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.013` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic017/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.014` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic020/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.015` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic021/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.016` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic038/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.017` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic039/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.018` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic040/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.019` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic041/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.020` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic042/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.021` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic043/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.022` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic044/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.023` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic045/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.024` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic046/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.025` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic048/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.026` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic050/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.027` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic052/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.028` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic053/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.029` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic054/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.030` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic055/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.031` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic056/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.032` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic057/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.033` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic058/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.034` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic059/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.035` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic060/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.036` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic062/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.037` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic063/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.038` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic064/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.039` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic065/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.040` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic066/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.041` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic067/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.042` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic068/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.043` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic069/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.044` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic070/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.045` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic071/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.046` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic072/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.047` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic073/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.048` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic074/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.049` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic075/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.050` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic076/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.051` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic078/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.052` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic079/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.053` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic080/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.054` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic081/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.055` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic082/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.056` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic083/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.057` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic086/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.058` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic087/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.059` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic088/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.060` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic091/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.061` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic092/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.062` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic093/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.063` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic094/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.064` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic095/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.065` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic096/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.066` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic097/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.067` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic098/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.068` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic099/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.069` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic100/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.070` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic101/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.071` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic102/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.072` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic103/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.073` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic104/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.074` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic105/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.075` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic106/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.076` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic107/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.077` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic108/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.078` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic109/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.079` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic110/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.080` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic111/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.081` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic113/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.082` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic114/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.083` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic115/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.084` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic116/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.085` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic117/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.086` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic118/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.087` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic120/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.088` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic121/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.089` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic122/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.090` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic123/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.091` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic124/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.092` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic125/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.093` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic126/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.094` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic129/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.095` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic130/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.096` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic131/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.097` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic132/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.098` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic137/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.099` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic138/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.100` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic143/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.101` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic144/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.102` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic145/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.103` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic146/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.104` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic150/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.105` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic151/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.106` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic154/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.107` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic158/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.108` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic159/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.109` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic161/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.110` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic162/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.111` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic166/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.112` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic167/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.113` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic168/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.114` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic169/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.115` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic172/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.116` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic173/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.117` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic213/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.118` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic216/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.119` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic218/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.120` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic219/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.121` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic220/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.122` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic222/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.123` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic223/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.124` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic225/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.125` | `bmagic_overlay` | `decomp/src/overlays/bmagic/magic226/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.126` | `plchar_overlay` | `decomp/src/overlays/plchar/plp012/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.127` | `plchar_overlay` | `decomp/src/overlays/plchar/plp015/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.128` | `plchar_overlay` | `decomp/src/overlays/plchar/plp016/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.129` | `plchar_overlay` | `decomp/src/overlays/plchar/plp025/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.130` | `plchar_overlay` | `decomp/src/overlays/plchar/plp026/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.131` | `plchar_overlay` | `decomp/src/overlays/plchar/plp034/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.132` | `plchar_overlay` | `decomp/src/overlays/plchar/plp056/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.133` | `plchar_overlay` | `decomp/src/overlays/plchar/plp247/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.134` | `plchar_overlay` | `decomp/src/overlays/plchar/plp257/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.135` | `plchar_overlay` | `decomp/src/overlays/plchar/plp267/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.136` | `plchar_overlay` | `decomp/src/overlays/plchar/plp278/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.137` | `plchar_overlay` | `decomp/src/overlays/plchar/plp27a/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.138` | `plchar_overlay` | `decomp/src/overlays/plchar/plp349/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.139` | `plchar_overlay` | `decomp/src/overlays/plchar/plp457/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.140` | `plchar_overlay` | `decomp/src/overlays/plchar/plp467/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.141` | `plchar_overlay` | `decomp/src/overlays/plchar/plp478/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.142` | `plchar_overlay` | `decomp/src/overlays/plchar/plp567/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.143` | `plchar_overlay` | `decomp/src/overlays/plchar/plp578/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |
| `RW-42.144` | `plchar_overlay` | `decomp/src/overlays/plchar/plp678/` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + games_bof3_media_overlays_parity` |

## RW-43

**Battle victory, XP/zenny/item drops, level-up screen & Game Over** — Unit/Decoder: `10 / 10` · Interactive Playable: `10 / 10` · Closure: `Individual` · Parity test: `bof3_battle_rewards_parity_test`

| Leaf ID | Kind | Decomp Reference | Unit / Decoder Status | Interactive Runtime | Parity Test |
| --- | --- | --- | --- | --- | --- |
| `RW-43.001` | `battle_module` | `decomp/src/overlays/battle/batl_end/00/battle_levelup.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + bof3_client_unrestricted_battle` |
| `RW-43.002` | `battle_module` | `decomp/src/overlays/battle/batl_end/00/battle_levelup_data.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + bof3_client_unrestricted_battle` |
| `RW-43.003` | `battle_module` | `decomp/src/overlays/battle/batl_end/00/battle_victory.c` | Unit/Decoder Tested | Interactive Playable | `bof3_battle_rewards_parity_test` |
| `RW-43.004` | `battle_module` | `decomp/src/overlays/battle/batl_end/00/battle_victory_tail.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + bof3_client_unrestricted_battle` |
| `RW-43.005` | `battle_module` | `decomp/src/overlays/battle/batl_end/00/overlay_header.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + bof3_client_unrestricted_battle` |
| `RW-43.006` | `battle_module` | `decomp/src/overlays/battle/batl_ovr/00/battle_game_over.c` | Unit/Decoder Tested | Interactive Playable | `bof3_battle_rewards_parity_test` |
| `RW-43.007` | `battle_module` | `decomp/src/overlays/battle/batl_ovr/00/overlay_header.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + bof3_client_unrestricted_battle` |
| `RW-43.008` | `battle_module` | `decomp/src/overlays/battle/battle/03/battle_drop_chances.c` | Unit/Decoder Tested | Interactive Playable | `bof3_battle_rewards_parity_test` |
| `RW-43.009` | `battle_module` | `decomp/src/overlays/battle/battle/03/battle_result.c` | Unit/Decoder Tested | Interactive Playable | `bof3_battle_rewards_parity_test` |
| `RW-43.010` | `battle_module` | `decomp/src/overlays/battle/battle/15/battle_hit_results.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + bof3_client_unrestricted_battle` |

## RW-44

**World Map traversal, Location Guide, secret spots & Camp/Fairy entry** — Unit/Decoder: `4 / 4` · Interactive Playable: `4 / 4` · Closure: `Individual` · Parity test: `bof3_worldmap_parity_test`

| Leaf ID | Kind | Decomp Reference | Unit / Decoder Status | Interactive Runtime | Parity Test |
| --- | --- | --- | --- | --- | --- |
| `RW-44.001` | `engine_module` | `decomp/src/engine/state/mode/game_world_map_request.c` | Unit/Decoder Tested | Interactive Playable | `bof3_worldmap_parity_test` |
| `RW-44.002` | `engine_module` | `decomp/src/engine/worldmap/world_map_run_fairy_entry.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_field_traversal + games_bof3_world_map_parity` |
| `RW-44.003` | `engine_module` | `decomp/src/engine/worldmap/world_map_run_location_guide.c` | Unit/Decoder Tested | Interactive Playable | `bof3_worldmap_parity_test` |
| `RW-44.004` | `engine_module` | `decomp/src/engine/worldmap/worldmap.c` | Unit/Decoder Tested | Interactive Playable | `bof3_worldmap_parity_test` |

## RW-45

**Fishing minigame (rods, lures/bait, spots, casting, reeling, scoring)** — Unit/Decoder: `14 / 14` · Interactive Playable: `14 / 14` · Closure: `Bulk Enumerating` · Parity test: `bof3_fishing_parity_test`

| Leaf ID | Kind | Decomp Reference | Unit / Decoder Status | Interactive Runtime | Parity Test |
| --- | --- | --- | --- | --- | --- |
| `RW-45.001` | `area_overlay` | `decomp/src/overlays/area/area016/` | Unit/Decoder Tested | Interactive Playable | `bof3_fishing_parity_test` |
| `RW-45.002` | `area_overlay` | `decomp/src/overlays/area/area030/` | Unit/Decoder Tested | Interactive Playable | `bof3_fishing_parity_test` |
| `RW-45.003` | `menu_module` | `decomp/src/overlays/menu/bate/00/bate_screen.c` | Unit/Decoder Tested | Interactive Playable | `bof3_fishing_parity_test` |
| `RW-45.004` | `menu_module` | `decomp/src/overlays/menu/bate/00/equip_windows.c` | Unit/Decoder Tested | Interactive Playable | `bof3_fishing_parity_test` |
| `RW-45.005` | `menu_module` | `decomp/src/overlays/menu/bate/00/menu_bate_step3_step_handlers.c` | Unit/Decoder Tested | Interactive Playable | `bof3_fishing_parity_test` |
| `RW-45.006` | `menu_module` | `decomp/src/overlays/menu/bate/00/menu_bate_step_handlers.c` | Unit/Decoder Tested | Interactive Playable | `bof3_fishing_parity_test` |
| `RW-45.007` | `menu_module` | `decomp/src/overlays/menu/bate/00/menu_command_labels.c` | Unit/Decoder Tested | Interactive Playable | `bof3_fishing_parity_test` |
| `RW-45.008` | `menu_module` | `decomp/src/overlays/menu/bate/00/menu_inventory_titles.c` | Unit/Decoder Tested | Interactive Playable | `bof3_fishing_parity_test` |
| `RW-45.009` | `menu_module` | `decomp/src/overlays/menu/bate/00/overlay_data_1.c` | Unit/Decoder Tested | Interactive Playable | `bof3_fishing_parity_test` |
| `RW-45.010` | `menu_module` | `decomp/src/overlays/menu/bate/00/overlay_data_2.c` | Unit/Decoder Tested | Interactive Playable | `bof3_fishing_parity_test` |
| `RW-45.011` | `menu_module` | `decomp/src/overlays/menu/bate/00/overlay_data_3.c` | Unit/Decoder Tested | Interactive Playable | `bof3_fishing_parity_test` |
| `RW-45.012` | `menu_module` | `decomp/src/overlays/menu/bate/00/overlay_data_4.c` | Unit/Decoder Tested | Interactive Playable | `bof3_fishing_parity_test` |
| `RW-45.013` | `menu_module` | `decomp/src/overlays/menu/bate/00/overlay_header.c` | Unit/Decoder Tested | Interactive Playable | `bof3_fishing_parity_test` |
| `RW-45.014` | `menu_module` | `decomp/src/overlays/menu/bate/00/save_slot_level_format.c` | Unit/Decoder Tested | Interactive Playable | `bof3_fishing_parity_test` |

## RW-46

**Fairy Village (`commu00..05`: jobs, construction, shops, expeditions, copy shop)** — Unit/Decoder: `7 / 7` · Interactive Playable: `7 / 7` · Closure: `Bulk Enumerating` · Parity test: `bof3_fairy_village_parity_test`

| Leaf ID | Kind | Decomp Reference | Unit / Decoder Status | Interactive Runtime | Parity Test |
| --- | --- | --- | --- | --- | --- |
| `RW-46.001` | `commu_overlay` | `decomp/src/overlays/commu/commu00/` | Unit/Decoder Tested | Interactive Playable | `bof3_fairy_village_parity_test` |
| `RW-46.002` | `commu_overlay` | `decomp/src/overlays/commu/commu01/` | Unit/Decoder Tested | Interactive Playable | `bof3_fairy_village_parity_test` |
| `RW-46.003` | `commu_overlay` | `decomp/src/overlays/commu/commu02/` | Unit/Decoder Tested | Interactive Playable | `bof3_fairy_village_parity_test` |
| `RW-46.004` | `commu_overlay` | `decomp/src/overlays/commu/commu03/` | Unit/Decoder Tested | Interactive Playable | `bof3_fairy_village_parity_test` |
| `RW-46.005` | `commu_overlay` | `decomp/src/overlays/commu/commu04/` | Unit/Decoder Tested | Interactive Playable | `bof3_fairy_village_parity_test` |
| `RW-46.006` | `commu_overlay` | `decomp/src/overlays/commu/commu05/` | Unit/Decoder Tested | Interactive Playable | `bof3_fairy_village_parity_test` |
| `RW-46.007` | `engine_module` | `decomp/src/engine/game/00/s_FairyConstructionThresholds.c` | Unit/Decoder Tested | Interactive Playable | `bof3_fairy_village_parity_test` |

## RW-47

**Desert of Death, Shisu/Sushi minigame & scenario field minigames** — Unit/Decoder: `17 / 17` · Interactive Playable: `13 / 17` · Closure: `Individual` · Parity test: `bof3_minigames_parity_test`

| Leaf ID | Kind | Decomp Reference | Unit / Decoder Status | Interactive Runtime | Parity Test |
| --- | --- | --- | --- | --- | --- |
| `RW-47.001` | `menu_module` | `decomp/src/overlays/menu/shisu/00/menu_command_labels.c` | Unit/Decoder Tested | Interactive Playable | `bof3_minigames_parity_test` |
| `RW-47.002` | `menu_module` | `decomp/src/overlays/menu/shisu/00/menu_inventory_titles.c` | Unit/Decoder Tested | Interactive Playable | `bof3_minigames_parity_test` |
| `RW-47.003` | `menu_module` | `decomp/src/overlays/menu/shisu/00/menu_stat_format.c` | Unit/Decoder Tested | Interactive Playable | `bof3_minigames_parity_test` |
| `RW-47.004` | `menu_module` | `decomp/src/overlays/menu/shisu/00/menu_windows.c` | Unit/Decoder Tested | Interactive Playable | `bof3_minigames_parity_test` |
| `RW-47.005` | `menu_module` | `decomp/src/overlays/menu/shisu/00/overlay_data_1.c` | Unit/Decoder Tested | Interactive Playable | `bof3_minigames_parity_test` |
| `RW-47.006` | `menu_module` | `decomp/src/overlays/menu/shisu/00/overlay_data_2.c` | Unit/Decoder Tested | Interactive Playable | `bof3_minigames_parity_test` |
| `RW-47.007` | `menu_module` | `decomp/src/overlays/menu/shisu/00/overlay_data_3.c` | Unit/Decoder Tested | Interactive Playable | `bof3_minigames_parity_test` |
| `RW-47.008` | `menu_module` | `decomp/src/overlays/menu/shisu/00/overlay_data_4.c` | Unit/Decoder Tested | Interactive Playable | `bof3_minigames_parity_test` |
| `RW-47.009` | `menu_module` | `decomp/src/overlays/menu/shisu/00/overlay_header.c` | Unit/Decoder Tested | Interactive Playable | `bof3_minigames_parity_test` |
| `RW-47.010` | `menu_module` | `decomp/src/overlays/menu/shisu/00/save_slot_level_format.c` | Unit/Decoder Tested | Interactive Playable | `bof3_minigames_parity_test` |
| `RW-47.011` | `menu_module` | `decomp/src/overlays/menu/shisu/00/shisu_screen.c` | Unit/Decoder Tested | Interactive Playable | `bof3_minigames_parity_test` |
| `RW-47.012` | `menu_module` | `decomp/src/overlays/menu/shisu/00/shisu_step_handlers.c` | Unit/Decoder Tested | Interactive Playable | `bof3_minigames_parity_test` |
| `RW-47.013` | `menu_module` | `decomp/src/overlays/menu/shisu/00/shisu_toppings.c` | Unit/Decoder Tested | Interactive Playable | `bof3_minigames_parity_test` |
| `RW-47.014` | `scenario_overlay` | `decomp/src/overlays/scenario/scena05/` | Unit/Decoder Tested | Not Yet Wired | `bof3_minigames_parity_test` |
| `RW-47.015` | `scenario_overlay` | `decomp/src/overlays/scenario/scena06/` | Unit/Decoder Tested | Not Yet Wired | `bof3_minigames_parity_test` |
| `RW-47.016` | `scenario_overlay` | `decomp/src/overlays/scenario/scena11/` | Unit/Decoder Tested | Not Yet Wired | `bof3_minigames_parity_test` |
| `RW-47.017` | `scenario_overlay` | `decomp/src/overlays/scenario/scena14/` | Unit/Decoder Tested | Not Yet Wired | `bof3_minigames_parity_test` |

## RW-48

**HD-2D terrain/sprites, CLUT palette animation, screen flashes & AgX HDR** — Unit/Decoder: `22 / 22` · Interactive Playable: `22 / 22` · Closure: `Individual` · Parity test: `bof3_render_effects_parity_test`

| Leaf ID | Kind | Decomp Reference | Unit / Decoder Status | Interactive Runtime | Parity Test |
| --- | --- | --- | --- | --- | --- |
| `RW-48.001` | `battle_module` | `decomp/src/overlays/battle/battle/03/battle_damage_numbers.c` | Unit/Decoder Tested | Interactive Playable | `bof3_render_effects_parity_test` |
| `RW-48.002` | `battle_module` | `decomp/src/overlays/battle/battle/03/battle_draw.c` | Unit/Decoder Tested | Interactive Playable | `bof3_render_effects_parity_test` |
| `RW-48.003` | `battle_module` | `decomp/src/overlays/battle/battle/03/battle_icon_palette.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + bof3_client_rendering_media_parity` |
| `RW-48.004` | `battle_module` | `decomp/src/overlays/battle/battle/03/battle_panel_update.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + bof3_client_rendering_media_parity` |
| `RW-48.005` | `battle_module` | `decomp/src/overlays/battle/battle/03/battle_panels.c` | Unit/Decoder Tested | Interactive Playable | `bof3_render_effects_parity_test` |
| `RW-48.006` | `battle_module` | `decomp/src/overlays/battle/battle/03/battle_screen_effects.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + bof3_client_rendering_media_parity` |
| `RW-48.007` | `battle_module` | `decomp/src/overlays/battle/battle/03/battle_screen_flash_step_handlers.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_boss_dragon_parity + bof3_client_rendering_media_parity` |
| `RW-48.008` | `battle_module` | `decomp/src/overlays/battle/battle/15/battle_menu_draw.c` | Unit/Decoder Tested | Interactive Playable | `bof3_render_effects_parity_test` |
| `RW-48.009` | `engine_module` | `decomp/src/engine/game/00/area_action_fade_step_handlers.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_rendering_media_parity + bof3_client_field_traversal` |
| `RW-48.010` | `engine_module` | `decomp/src/engine/game/00/gfx_palette_cells_data.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_rendering_media_parity + bof3_client_field_traversal` |
| `RW-48.011` | `engine_module` | `decomp/src/engine/game/00/gfx_palette_fade_data.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_rendering_media_parity + bof3_client_field_traversal` |
| `RW-48.012` | `engine_module` | `decomp/src/engine/gfx/fade/fade.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_rendering_media_parity + bof3_client_field_traversal` |
| `RW-48.013` | `engine_module` | `decomp/src/engine/gfx/palette/gfx_palette_cells.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_rendering_media_parity + bof3_client_field_traversal` |
| `RW-48.014` | `engine_module` | `decomp/src/engine/gfx/palette/gfx_palette_fade.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_rendering_media_parity + bof3_client_field_traversal` |
| `RW-48.015` | `engine_module` | `decomp/src/engine/gfx/palette/gfx_palette_load.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_rendering_media_parity + bof3_client_field_traversal` |
| `RW-48.016` | `engine_module` | `decomp/src/engine/gfx/palette/gfx_palette_upload.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_rendering_media_parity + bof3_client_field_traversal` |
| `RW-48.017` | `engine_module` | `decomp/src/engine/gfx/prim/gfx_draw_line.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_rendering_media_parity + bof3_client_field_traversal` |
| `RW-48.018` | `engine_module` | `decomp/src/engine/gfx/prim/gfx_prim_add.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_rendering_media_parity + bof3_client_field_traversal` |
| `RW-48.019` | `engine_module` | `decomp/src/engine/gfx/prim/gfx_transfer_decode.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_rendering_media_parity + bof3_client_field_traversal` |
| `RW-48.020` | `engine_module` | `decomp/src/engine/slus/area_sprite_draw_data.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_rendering_media_parity + bof3_client_field_traversal` |
| `RW-48.021` | `engine_module` | `decomp/src/engine/slus/ui_window_line_data.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_rendering_media_parity + bof3_client_field_traversal` |
| `RW-48.022` | `engine_module` | `decomp/src/engine/slus/ui_window_line_data_2.c` | Unit/Decoder Tested | Interactive Playable | `bof3_client_rendering_media_parity + bof3_client_field_traversal` |

## RW-49

**Sound effects, proximity SE, VAB/SEP music & XA streaming audio** — Unit/Decoder: `12 / 12` · Interactive Playable: `12 / 12` · Closure: `Individual` · Parity test: `bof3_audio_parity_test`

| Leaf ID | Kind | Decomp Reference | Unit / Decoder Status | Interactive Runtime | Parity Test |
| --- | --- | --- | --- | --- | --- |
| `RW-49.001` | `engine_module` | `decomp/src/engine/sdk/SpuGetKeyStatus.c` | Unit/Decoder Tested | Interactive Playable | `engine_client_audio + games_bof3_media_overlays_parity + bof3_client_rendering_media_parity` |
| `RW-49.002` | `engine_module` | `decomp/src/engine/sdk/SpuInit.c` | Unit/Decoder Tested | Interactive Playable | `engine_client_audio + games_bof3_media_overlays_parity + bof3_client_rendering_media_parity` |
| `RW-49.003` | `engine_module` | `decomp/src/engine/sdk/SsSetAutoKeyOffMode.c` | Unit/Decoder Tested | Interactive Playable | `engine_client_audio + games_bof3_media_overlays_parity + bof3_client_rendering_media_parity` |
| `RW-49.004` | `engine_module` | `decomp/src/engine/sdk/SsUtAutoPan.c` | Unit/Decoder Tested | Interactive Playable | `engine_client_audio + games_bof3_media_overlays_parity + bof3_client_rendering_media_parity` |
| `RW-49.005` | `engine_module` | `decomp/src/engine/sdk/SsUtAutoVol.c` | Unit/Decoder Tested | Interactive Playable | `engine_client_audio + games_bof3_media_overlays_parity + bof3_client_rendering_media_parity` |
| `RW-49.006` | `engine_module` | `decomp/src/engine/sdk/SsUtReverbOff.c` | Unit/Decoder Tested | Interactive Playable | `engine_client_audio + games_bof3_media_overlays_parity + bof3_client_rendering_media_parity` |
| `RW-49.007` | `engine_module` | `decomp/src/engine/sdk/stup2.c` | Unit/Decoder Tested | Interactive Playable | `engine_client_audio + games_bof3_media_overlays_parity + bof3_client_rendering_media_parity` |
| `RW-49.008` | `engine_module` | `decomp/src/engine/slus/vab_program_offsets.c` | Unit/Decoder Tested | Interactive Playable | `engine_client_audio + games_bof3_media_overlays_parity + bof3_client_rendering_media_parity` |
| `RW-49.009` | `engine_module` | `decomp/src/engine/sound/se/snd_se_queue_proximity.c` | Unit/Decoder Tested | Interactive Playable | `engine_client_audio + games_bof3_media_overlays_parity + bof3_client_rendering_media_parity` |
| `RW-49.010` | `engine_module` | `decomp/src/engine/sound/sound.c` | Unit/Decoder Tested | Interactive Playable | `engine_client_audio + games_bof3_media_overlays_parity + bof3_client_rendering_media_parity` |
| `RW-49.011` | `engine_module` | `decomp/src/engine/sound/vab/snd_quit_spu.c` | Unit/Decoder Tested | Interactive Playable | `engine_client_audio + games_bof3_media_overlays_parity + bof3_client_rendering_media_parity` |
| `RW-49.012` | `engine_module` | `decomp/src/engine/sound/xa/xa.c` | Unit/Decoder Tested | Interactive Playable | `engine_client_audio + games_bof3_media_overlays_parity + bof3_client_rendering_media_parity` |

## RW-50

**FMV / STR movie playback (logo, intro, cutscenes)** — Unit/Decoder: `9 / 9` · Interactive Playable: `9 / 9` · Closure: `Individual` · Parity test: `bof3_movie_parity_test`

| Leaf ID | Kind | Decomp Reference | Unit / Decoder Status | Interactive Runtime | Parity Test |
| --- | --- | --- | --- | --- | --- |
| `RW-50.001` | `movie_module` | `decomp/src/logo/DecDCTvlcSize.c` | Unit/Decoder Tested | Interactive Playable | `games_bof3_media_overlays_parity + bof3_client_boot_title_controls + bof3_client_playthrough` |
| `RW-50.002` | `movie_module` | `decomp/src/logo/__SN_ENTRY_POINT.c` | Unit/Decoder Tested | Interactive Playable | `games_bof3_media_overlays_parity + bof3_client_boot_title_controls + bof3_client_playthrough` |
| `RW-50.003` | `movie_module` | `decomp/src/logo/__main.c` | Unit/Decoder Tested | Interactive Playable | `games_bof3_media_overlays_parity + bof3_client_boot_title_controls + bof3_client_playthrough` |
| `RW-50.004` | `movie_module` | `decomp/src/logo/init.c` | Unit/Decoder Tested | Interactive Playable | `games_bof3_media_overlays_parity + bof3_client_boot_title_controls + bof3_client_playthrough` |
| `RW-50.005` | `movie_module` | `decomp/src/logo/logo_start_stream.c` | Unit/Decoder Tested | Interactive Playable | `games_bof3_media_overlays_parity + bof3_client_boot_title_controls + bof3_client_playthrough` |
| `RW-50.006` | `movie_module` | `decomp/src/logo/playback.c` | Unit/Decoder Tested | Interactive Playable | `games_bof3_media_overlays_parity + bof3_client_boot_title_controls + bof3_client_playthrough` |
| `RW-50.007` | `movie_module` | `decomp/src/logo/video_state.c` | Unit/Decoder Tested | Interactive Playable | `games_bof3_media_overlays_parity + bof3_client_boot_title_controls + bof3_client_playthrough` |
| `RW-50.008` | `movie_module` | `decomp/src/logo/vlc_constants.c` | Unit/Decoder Tested | Interactive Playable | `games_bof3_media_overlays_parity + bof3_client_boot_title_controls + bof3_client_playthrough` |
| `RW-50.009` | `movie_module` | `decomp/src/logo/vlc_size_constants.c` | Unit/Decoder Tested | Interactive Playable | `games_bof3_media_overlays_parity + bof3_client_boot_title_controls + bof3_client_playthrough` |
