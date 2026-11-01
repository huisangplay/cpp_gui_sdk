@echo off
REM Build and run the regression probes.
REM
REM Each probe is a self-contained program that exercises one behaviour of the
REM SDK and prints PASS / FAIL for every check. A non-zero exit code means at
REM least one check failed.
setlocal enabledelayedexpansion

set GXX=g++
set CXXFLAGS=-std=c++20 -O1 -g -D_GLIBCXX_ASSERTIONS -Wall -Wextra -Wshadow -Wsign-compare -I.
REM -loleacc / -loleaut32 are needed by probe_model_containers2, which reads a
REM native toolbar button's text through the ACCESSIBILITY object (the toolbar
REM messages cannot read it back — see the note in that probe). Without them
REM the link fails with "undefined reference to AccessibleObjectFromWindow".
set LIBS=-lcomctl32 -luser32 -lgdi32 -ladvapi32 -lshell32 -lshlwapi -luxtheme -lgdiplus -lole32 -loleaut32 -loleacc -luuid

REM Probes with no extra inputs. Each is a single .cpp compiled on its own.
REM
REM The probe binaries are built plain here and get the ComCtl32 v6 manifest
REM injected afterwards via embed_manifest.bat (see below) — the same post-link
REM path build_samples.bat uses. Linking the .rc directly makes ld warn
REM "multiple non-default manifests" because MinGW's CRT already links one.
set PROBES=probe_observable probe_observable_copy probe_observable_unbind probe_watch_uaf probe_signal probe_clickevent probe_grid_bounds probe_grid_arrange probe_grid_overlap probe_listview_sort probe_treeview_remove probe_treeview_add probe_menubar probe_menubar_id_range probe_tabcontrol_remove probe_insert_selection probe_selection_api probe_textgetter probe_findrow probe_statusbar_layout probe_statusbar_parts probe_statusbar_simple probe_toolbar_state probe_toolbar_rows probe_listview_findcol probe_long_caption probe_edit_getline probe_treeview_select probe_treeview_long_label probe_container_sync probe_visible_flag probe_nested_geometry probe_ip_double_sync probe_scrollview_hidden_tab probe_setredraw_visibility probe_wheel_direction probe_rebar_band probe_datetime_sync probe_monthcalendar_value probe_monthcalendar_multiselect probe_monthcalendar_range probe_multiwindow probe_drop_files probe_visual_styles probe_dpi_source probe_accept_files_switch probe_widget_state probe_multiwindow_state probe_perwindow_dpi probe_relayout_ownership probe_widget_unregister probe_scrollview_lookup probe_layout_rounding probe_control_id probe_control_id_windows probe_pager_content probe_window_record_lifetime probe_container_measure_count probe_dip_px_roundtrip probe_scrollview_gutter probe_control_registration probe_runtime_add probe_grid_layout_invariants probe_scrollbar_range probe_range_sync probe_check_state probe_image_source probe_tab_selection probe_edit_props probe_items_sync probe_items_sync_edge probe_sweep_misc probe_style_bits probe_style_orientation probe_listview_checkboxes probe_field_fixes probe_field_scanner probe_model_containers probe_model_containers2 probe_richtext_runs probe_rebar_bands probe_tab_orphans probe_body_replace probe_container_replace probe_body_layout probe_recreate_setup probe_body_font probe_recreate_state probe_sync_idempotent probe_listview_splice probe_measure_once probe_flex_grow probe_grid_measure_once probe_hstack_wrap_padding probe_container_padding probe_tab_body_measure probe_pager_content_measure probe_groupbox_body_measure probe_fixed_size_padding probe_body_cross_axis probe_add_double_layout probe_add_layout_count probe_pager_recreate probe_edit_limit probe_field_scanner2 probe_signal_ub probe_tab_order probe_tab_order_containers probe_accel_cmd_range probe_radio_tab_stop probe_tab_in_textfield probe_tab_multiline_order probe_datetime_format probe_datetime_range probe_monthcalendar_writeback probe_monthcalendar_model_fields probe_richtext_clear probe_statusbar_clear probe_binding_bugs probe_caret_bugs probe_clipboard_timer_accel probe_combo_pending_text probe_combo_selectstring probe_combo_sort_index probe_combo_sort_mutators probe_combo_sort_runtime probe_combo_sort_sync probe_combo_sort_sync2 probe_combo_type_runtime probe_combo_type_switch probe_contextmenu_checked probe_focus_viatab_leak probe_hotkey_text probe_items_stale_snapshot probe_label_wrap probe_layout_bugs probe_listbox_caret_sync probe_listbox_multiselect probe_listbox_mutate probe_listbox_pending_selection probe_listbox_pending_set probe_listbox_selection_writes probe_listbox_setmodel_mutators probe_listbox_setmodel_setindex probe_listbox_singlesel_set probe_listview_checkstate probe_listview_mutate probe_listview_mutator_snapshot probe_menu_checked_sync probe_menu_features probe_radio_group probe_radio_uncreated probe_radio_groupstart_runtime probe_radio_model_native_mismatch probe_range_clamp_model probe_tab_clear probe_tab_close_paint probe_tab_close_remove probe_tab_close_selection probe_tab_multiline_raw probe_tab_selection_model probe_tree_remove_model probe_treeview_checkboxes_runtime probe_treeview_checkstate probe_widget_bindings probe_widget_events probe_writeback_matrix probe_style_bits_split probe_style_split_benefit probe_raw_frame_cost probe_style_behaviour_bits probe_sync_repaint_idempotent probe_sync_cache probe_sync_bench
set FAILED=0

for %%P in (%PROBES%) do (
    echo === %%P ===
    %GXX% %CXXFLAGS% tools\%%P.cpp -o tools\%%P.exe %LIBS%
    if errorlevel 1 (
        echo BUILD FAILED: %%P
        set FAILED=1
    ) else (
        REM v6 matters for the ones that drive a real modern control — the
        REM Rebar probe in particular: v5.81's ReBarWindow32 refuses every
        REM RB_INSERTBAND (returns 0, band count stays 0, no error), so the
        REM rebar renders as an empty strip and the probe would test nothing.
        call embed_manifest.bat tools\%%P.exe >nul 2>&1
        tools\%%P.exe
        if errorlevel 1 set FAILED=1
    )
    echo.
)

REM probe_image_resource needs a real RT_BITMAP resource linked in — the whole
REM point is that a resource bitmap (a bare BITMAPINFOHEADER + pixels, with no
REM .bmp file header) has to be decoded. The resource is compiled by windres
REM from tools\probe_image_resource.rc, which embeds tools\probe_bmp.bin.
echo === probe_image_resource ===
windres -i tools\probe_image_resource.rc -o tools\probe_image_resource_res.o
if errorlevel 1 (
    echo BUILD FAILED: probe_image_resource ^(windres^)
    set FAILED=1
) else (
    %GXX% %CXXFLAGS% tools\probe_image_resource.cpp tools\probe_image_resource_res.o -o tools\probe_image_resource.exe %LIBS%
    if errorlevel 1 (
        echo BUILD FAILED: probe_image_resource
        set FAILED=1
    ) else (
        call embed_manifest.bat tools\probe_image_resource.exe >nul 2>&1
        tools\probe_image_resource.exe
        if errorlevel 1 set FAILED=1
    )
)
echo.

REM probe_manifest_inject guards tools\embed_manifest.exe itself. It links the
REM same RT_BITMAP resources (one under a NAMED key, one numeric) and then
REM checks, through FindResourceW, that injecting a manifest PRESERVED them.
REM A regression here silently strips every icon/bitmap/version resource from
REM each sample and probe, so it deserves its own check.
echo === probe_manifest_inject ===
windres -i tools\probe_image_resource.rc -o tools\probe_manifest_inject_res.o
if errorlevel 1 (
    echo BUILD FAILED: probe_manifest_inject ^(windres^)
    set FAILED=1
) else (
    %GXX% %CXXFLAGS% tools\probe_manifest_inject.cpp tools\probe_manifest_inject_res.o -o tools\probe_manifest_inject.exe %LIBS%
    if errorlevel 1 (
        echo BUILD FAILED: probe_manifest_inject
        set FAILED=1
    ) else (
        tools\probe_manifest_inject.exe
        if errorlevel 1 set FAILED=1
        REM Inject twice: the tool must be idempotent, or every rebuild would
        REM append another copy of the resource section to the same binary.
        call embed_manifest.bat tools\probe_manifest_inject.exe >nul 2>&1
        call embed_manifest.bat tools\probe_manifest_inject.exe >nul 2>&1
        tools\probe_manifest_inject.exe
        if errorlevel 1 set FAILED=1
        REM The exe can still RUN while being a malformed PE (the loader
        REM ignores the COFF symbol table, dump tools do not). objdump is the
        REM cheapest independent opinion on whether the headers are intact.
        objdump -f tools\probe_manifest_inject.exe >nul 2>&1
        if errorlevel 1 (
            echo FAILED: injected exe is no longer a well-formed PE
            set FAILED=1
        ) else (
            echo the injected exe is still a well-formed PE ... ok
        )
    )
)
echo.

if "%FAILED%"=="1" (
    echo SOME PROBES FAILED
    exit /b 1
)
echo All probes passed.
exit /b 0
