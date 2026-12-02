# Known failing source contract tests

Run: `python tools/run_automated_test_suite.py --profile source`

79 of the Python tests still fail. A failing test stops at its first bad check; this list was produced by evaluating every check.

## Reviewed findings

| Test | Finding |
|---|---|
| `linux_opengl_canvas_runtime` | **Possible real defect.** `PSDepthLayer` in `gpu-effects-transitions.inc` calls `clip()`; the test requires `discard`, for the OpenGL (Linux) shader path. Not verified on Linux. |
| `development_version_329_preferences_advanced_reset` | Looks intentional: the source properties now have Cue / Uncue buttons. |
| `unified_editor_data_model_coordinate_audit_revision_214` | Looks intentional: `timeline_->update()` runs only while an audio waveform is still being generated. |

## A. Forbidden text is present (3 checks, 3 tests)

Reviewed below.

<details><summary><code>development_version_329_preferences_advanced_reset_contract_test.py</code> (1)</summary>

- `obs_properties_add_button` in `source_properties[source_properties.index('source_get_properties'):source_properties.index('source_get_defaults')]`

</details>

<details><summary><code>linux_opengl_canvas_runtime_contract_test.py</code> (1)</summary>

- `clip(` in `shader`

</details>

<details><summary><code>unified_editor_data_model_coordinate_audit_revision_214_contract_test.py</code> (1)</summary>

- `timeline_->update();` in `footer`

</details>

## B. Text exists, but in another file (46 checks, 27 tests)

Mostly code that moved to `plugins/obs` or `packages/flux-common`. Retarget the test after confirming the new location still means the same thing.

<details><summary><code>audio_layer_mixing_effects_contract_test.py</code> (2)</summary>

- `audio_output_get_sample_rate` in `runtime -> plugins/obs/flux-motion/src/obs-audio-backend.cpp`
- `obs_source_output_audio` in `runtime -> apps/flux-motion/docs/CHANGELOG.md`

</details>

<details><summary><code>audio_mixer_reverse_editor_contract_test.py</code> (2)</summary>

- `obs_data_set_bool(settings, "editor_transport_controlled", true)` in `editor_audio -> plugins/obs/flux-motion/src/obs-editor-host.cpp`
- `title_source_set_editor_transport` in `editor_audio -> packages/flux-common/Shared/rendering-engine/title-source.h`

</details>

<details><summary><code>audio_playback_obs_integration_contract_test.py</code> (2)</summary>

- `obs_source_output_audio` in `runtime -> apps/flux-motion/docs/CHANGELOG.md`
- `AUDIO_FORMAT_FLOAT_PLANAR` in `runtime -> plugins/obs/flux-motion/src/obs-audio-backend.cpp`

</details>

<details><summary><code>convolution_detail_core_revision_222_contract_test.py</code> (1)</summary>

- `make_default_layer_effect(effect.type)` in `loader -> apps/flux-motion/src/effects/effects-panel.cpp`

</details>

<details><summary><code>development_version_262_scene_mask_audio_monitor_contract_test.py</code> (2)</summary>

- `obs_volmeter_create(OBS_FADER_LOG)` in `preview -> plugins/obs/flux-motion/src/obs-editor-host.cpp`
- `obs_volmeter_add_callback` in `preview -> plugins/obs/flux-motion/src/obs-editor-host.cpp`

</details>

<details><summary><code>development_version_264_audio_varispeed_cache_visibility_contract_test.py</code> (1)</summary>

- `title_source_set_editor_transport(` in `preview -> packages/flux-common/Shared/rendering-engine/title-source.h`

</details>

<details><summary><code>development_version_265_skip_frames_no_audio_contract_test.py</code> (1)</summary>

- `layer && layer->type == LayerType::Audio` in `tick -> apps/flux-motion/src/timeline/timeline-widget.cpp`

</details>

<details><summary><code>development_version_268_text_styles_scale_undo_contract_test.py</code> (1)</summary>

- `RichTextCharStroke` in `cpp -> apps/flux-motion/src/text/title-rich-text.cpp`

</details>

<details><summary><code>development_version_308_motion_layout_clipboard_contract_test.py</code> (1)</summary>

- `tabifyDockWidget(styles_dock_, effects_presets_dock_)` in `layout -> apps/flux-motion/src/editor/title-editor/commands-docks.inc`

</details>

<details><summary><code>development_version_312_reset_and_layout_contract_test.py</code> (2)</summary>

- `Reset All Flux Motion Settings` in `props -> apps/flux-motion/src/editor/title-editor/signal-handlers.inc`
- `removeRecursively` in `props -> apps/flux-motion/src/editor/title-dock/dock-ui.inc`

</details>

<details><summary><code>development_version_341_document_import_contract_test.py</code> (1)</summary>

- `OBSTitles.ImportUnified` in `menu -> apps/flux-motion/src/editor/title-editor/import-documents.inc`

</details>

<details><summary><code>development_version_345_unified_import_rich_text_contract_test.py</code> (1)</summary>

- `OBSTitles.ImportUnified` in `menu -> apps/flux-motion/src/editor/title-editor/import-documents.inc`

</details>

<details><summary><code>development_version_350_properties_audio_textbox_contract_test.py</code> (1)</summary>

- `obs_volmeter_create(OBS_FADER_LOG)` in `audio -> plugins/obs/flux-motion/src/obs-editor-host.cpp`

</details>

<details><summary><code>development_version_356_restart_loop_transport_contract_test.py</code> (1)</summary>

- `obs_source_media_get_time` in `audio_gate -> plugins/obs/flux-motion/src/obs-editor-host.cpp`

</details>

<details><summary><code>development_version_361_obs_duplicate_scene_preview_contract_test.py</code> (2)</summary>

- `obs_frontend_preview_program_mode_active()` in `cues -> plugins/obs/flux-motion/src/obs-editor-host.cpp`
- `obs_frontend_get_user_config()` in `cues -> plugins/obs/flux-motion/src/obs-editor-host.cpp`

</details>

<details><summary><code>development_version_363_obs_preview_relative_hotkeys_contract_test.py</code> (7)</summary>

- `"BasicWindow", "SceneDuplicationMode"` in `cues[user_lookup:global_lookup] -> plugins/obs/flux-motion/src/obs-editor-host.cpp`
- `OBS_FRONTEND_EVENT_PREVIEW_SCENE_CHANGED` in `lifecycle -> plugins/obs/flux-motion/src/obs-editor-host.cpp`
- `OBS_FRONTEND_EVENT_STUDIO_MODE_ENABLED` in `lifecycle -> plugins/obs/flux-motion/src/obs-editor-host.cpp`
- `OBS_FRONTEND_EVENT_STUDIO_MODE_DISABLED` in `lifecycle -> plugins/obs/flux-motion/src/obs-editor-host.cpp`
- `if (select_row_before_cue_)` in `relative -> apps/flux-motion/src/editor/title-dock/list-selection-cues.inc`
- `enterPreview(title, row);` in `relative -> apps/flux-motion/src/editor/title-dock/list-selection-cues.inc`
- `cue_live_text_row_for_title(title, row, true);` in `relative -> apps/flux-motion/src/editor/title-dock/dock-lifecycle.inc`

</details>

<details><summary><code>development_version_365_preview_in_live_text_window_contract_test.py</code> (1)</summary>

- `obs_sceneitem_set_locked(item, true);` in `cues -> plugins/obs/flux-motion/src/obs-editor-host.cpp`

</details>

<details><summary><code>development_version_367_editor_fixes_contract_test.py</code> (1)</summary>

- `obs_volmeter_create(OBS_FADER_LOG)` in `audio_meter -> plugins/obs/flux-motion/src/obs-editor-host.cpp`

</details>

<details><summary><code>development_version_401_background_aware_layer_ui_contract_test.py</code> (1)</summary>

- `color:palette(text)` in `stack -> apps/flux-motion/src/editor/title-dock/live-text-cache-playlist.inc`

</details>

<details><summary><code>development_version_405_obs_audio_meter_contract_test.py</code> (7)</summary>

- `obs_volmeter_create(OBS_FADER_LOG)` in `SOURCE -> plugins/obs/flux-motion/src/obs-editor-host.cpp`
- `obs_volmeter_add_callback` in `SOURCE -> plugins/obs/flux-motion/src/obs-editor-host.cpp`
- `obs_volmeter_detach_source(volmeter_)` in `SOURCE -> plugins/obs/flux-motion/src/obs-editor-host.cpp`
- `obs_volmeter_set_peak_meter_type` in `SOURCE -> plugins/obs/flux-motion/src/obs-editor-host.cpp`
- `obs_volmeter_remove_callback` in `SOURCE -> plugins/obs/flux-motion/src/obs-editor-host.cpp`
- `obs_volmeter_destroy` in `SOURCE -> plugins/obs/flux-motion/src/obs-editor-host.cpp`
- `#include <obs-audio-controls.h>` in `EDITOR -> plugins/obs/flux-motion/src/obs-editor-host.cpp`

</details>

<details><summary><code>editor_audio_monitor_cadence_contract_test.py</code> (1)</summary>

- `OBS_MONITORING_TYPE_MONITOR_ONLY` in `preview -> plugins/obs/flux-motion/src/obs-editor-host.cpp`

</details>

<details><summary><code>lens_distortion_finishing_effects_revision_224_contract_test.py</code> (1)</summary>

- `make_default_layer_effect(effect.type)` in `loader -> apps/flux-motion/src/effects/effects-panel.cpp`

</details>

<details><summary><code>obs_hosted_document_format_contract_test.py</code> (1)</summary>

- `title_->frame_rate = std::clamp(` in `workflow -> apps/flux-motion/src/editor/title-properties-panel.cpp`

</details>

<details><summary><code>scene_mask_video_audio_cleanup_hotfix_231_contract_test.py</code> (2)</summary>

- `layer_->type != LayerType::Video` in `props -> apps/flux-motion/src/editor/properties-panel/auto-style-and-property-actions.inc`
- `layer->type != LayerType::Video` in `source_runtime -> apps/flux-motion/src/editor/title-editor/commands-docks.inc`

</details>

<details><summary><code>stinger_switch_modes_contract_test.py</code> (1)</summary>

- `ensure_stinger_transition_input_layers(*title_)` in `editor_lifecycle -> apps/flux-motion/src/editor/title-properties-panel.cpp`

</details>

<details><summary><code>video_audio_runtime_refresh_hotfix_227_contract_test.py</code> (1)</summary>

- `editor_title_snapshot_for_source(data)` in `gpu_tick -> packages/flux-common/Shared/rendering-engine/title-source/source-runtime.inc`

</details>

<details><summary><code>video_layer_performance_ui_3d_revision_229_contract_test.py</code> (1)</summary>

- `LayerDimensionMode::ThreeD` in `src -> apps/flux-motion/src/cache/title-cache-policy.h`

</details>

## C. Text differs only in spacing (2 checks, 2 tests)

Safe to loosen once reviewed.

<details><summary><code>development_version_405_obs_audio_meter_contract_test.py</code> (1)</summary>

- `config_get_bool(user_config, "Accessibility", "OverrideColors")` in `SOURCE -> plugins/obs/flux-motion/src/obs-editor-host.cpp`

</details>

<details><summary><code>video_audio_playback_waveform_hotfix_227_contract_test.py</code> (1)</summary>

- `draw_audio_waveform_lane(streams` in `timeline -> apps/flux-motion/src/timeline/timeline-widget.cpp`

</details>

## D. Text no longer exists anywhere (119 checks, 55 tests)

Renamed, redesigned or removed behaviour. **Each needs a decision: obsolete check, or lost behaviour.** Not yet reviewed.

<details><summary><code>compatibility_regression_completion_revision_211_contract_test.py</code> (1)</summary>

- `title_source_set_editor_transport(editor_audio_preview_source_, playhead_` in `source`

</details>

<details><summary><code>depth_culling_material_semantics_contract_test.py</code> (1)</summary>

- `run.writer_count >= 1 || run.transparent_count >= 2` in `compositor`

</details>

<details><summary><code>development_version_212_contract_test.py</code> (3)</summary>

- `const bool show_camera_switches = has_custom_camera ||` in `hierarchy`
- `default_camera_animated ||` in `hierarchy`
- `if (!prop.is_animated() && !authorable_camera_assignment) continue;` in `hierarchy`

</details>

<details><summary><code>development_version_262_scene_mask_audio_monitor_contract_test.py</code> (2)</summary>

- `obs_volmeter_attach_source(volmeter_, source)` in `preview`
- `editor_audio_meter_->setSource(editor_audio_preview_source_)` in `preview`

</details>

<details><summary><code>development_version_263_audio_sync_gui_gap_contract_test.py</code> (6)</summary>

- `editor_audio_meter_->setSource(editor_audio_preview_source_)` in `preview`
- `obs_source_media_play_pause(editor_audio_preview_source_, !playing_)` in `preview`
- `obs_source_media_get_time(editor_audio_preview_source_)` in `tick`
- `obs_source_media_get_state(editor_audio_preview_source_)` in `tick`
- `last_audio_level_update_ns > 0` in `tick`
- `kAudioClockTrustWindowSeconds` in `tick`

</details>

<details><summary><code>development_version_264_audio_varispeed_cache_visibility_contract_test.py</code> (1)</summary>

- `obs_source_media_play_pause(editor_audio_preview_source_, !playing_)` in `preview`

</details>

<details><summary><code>development_version_265_skip_frames_no_audio_contract_test.py</code> (4)</summary>

- `title_has_editor_audio_clock` in `tick`
- `obs_source_media_get_time(editor_audio_preview_source_)` in `tick`
- `editor_audio_preview_source_ && title_has_editor_audio_clock(title_)` in `tick`
- `obs_source_media_get_time(editor_audio_preview_source_)` in `guarded`

</details>

<details><summary><code>development_version_266_adaptive_group_save_contract_test.py</code> (4)</summary>

- `adaptive_scale_for_cadence = adaptive_preview_scale()` in `canvas`
- `adaptive_low_framerate_editor` in `canvas`
- `kAdaptiveEditorLowFramerateCadenceMs = 100` in `canvas`
- `std::max(base_editing_cadence_ms, kAdaptiveEditorLowFramerateCadenceMs)` in `canvas`

</details>

<details><summary><code>development_version_268_text_styles_scale_undo_contract_test.py</code> (3)</summary>

- `glyph_scale_x = std::clamp(glyph.scale_x` in `renderer`
- `glyph_scale_y = std::clamp(glyph.scale_y` in `renderer`
- `FluxMotionPropertiesHistory` in `panel`

</details>

<details><summary><code>development_version_308_motion_layout_clipboard_contract_test.py</code> (3)</summary>

- `float wetAlpha = min(exposureAlpha, coverageAlpha);` in `gpu`
- `sample_cap = std::min(sample_cap, 24);` in `readback`
- `splitDockWidget(graphic_props_dock_, layer_props_dock_, Qt::Vertical)` in `layout`

</details>

<details><summary><code>development_version_311_dock_state_recovery_contract_test.py</code> (1)</summary>

- `constexpr int kEditorLayoutVersion = 7;` in `internal`

</details>

<details><summary><code>development_version_312_reset_and_layout_contract_test.py</code> (2)</summary>

- `kEditorLayoutVersion = 8` in `helpers`
- `source_reset_all_settings_clicked` in `props`

</details>

<details><summary><code>development_version_313_logging_source_diagnostics_contract_test.py</code> (1)</summary>

- `SourceMasks` in `logger`

</details>

<details><summary><code>development_version_329_preferences_advanced_reset_contract_test.py</code> (1)</summary>

- `obs_module_config_path("")` in `preferences`

</details>

<details><summary><code>development_version_341_document_import_contract_test.py</code> (1)</summary>

- `&TitleEditor::import_document` in `menu`

</details>

<details><summary><code>development_version_345_unified_import_rich_text_contract_test.py</code> (1)</summary>

- `&TitleEditor::import_document` in `menu`

</details>

<details><summary><code>development_version_361_obs_duplicate_scene_preview_contract_test.py</code> (3)</summary>

- `config_has_user_value( user_config, "BasicWindow", "SceneDuplicationMode")` in `cues`
- `config_get_bool( global_config, "BasicWindow", "SceneDuplicationMode")` in `cues`
- `? editor_title_snapshot_for_source(data)` in `source_runtime`

</details>

<details><summary><code>development_version_362_obs_sceneitem_api_compatibility_contract_test.py</code> (2)</summary>

- `obs_sceneitem_set_locked(preview_item, true);` in `cues`
- `obs_sceneitem_set_visible(preview_item, true);` in `cues`

</details>

<details><summary><code>development_version_364_select_row_optional_preview_contract_test.py</code> (1)</summary>

- `detach_live_cue_preview_from_obs();` in `route`

</details>

<details><summary><code>development_version_365_preview_in_live_text_window_contract_test.py</code> (2)</summary>

- `obs_scene_enum_items( private_preview_scene, lock_private_obs_preview_item, nullptr);` in `cues`
- `obs_sceneitem_group_enum_items( item, lock_private_obs_preview_item, nullptr);` in `cues`

</details>

<details><summary><code>development_version_367_editor_fixes_contract_test.py</code> (3)</summary>

- `(int)LayerType::Empty` in `serialization`
- `warning_level_ = meter_type == TRUE_PEAK_METER ? -13.0 : -20.0` in `audio_meter`
- `error_level_ = meter_type == TRUE_PEAK_METER ? -2.0 : -9.0` in `audio_meter`

</details>

<details><summary><code>development_version_381_pcss_contact_hardening_contract_test.py</code> (1)</summary>

- `const uint32_t map_size = session->editor_draft` in `lifecycle`

</details>

<details><summary><code>development_version_390_shadowmap_motion_blur_open_contract_test.py</code> (1)</summary>

- `!create_motion_precision_target(session->motion_coverage_target)` in `gpu_cache`

</details>

<details><summary><code>development_version_405_obs_audio_meter_contract_test.py</code> (4)</summary>

- `obs_volmeter_attach_source(volmeter_, source)` in `SOURCE`
- `TRUE_PEAK_METER ? -13.0 : -20.0` in `SOURCE`
- `TRUE_PEAK_METER ? -2.0 : -9.0` in `SOURCE`
- `editor_audio_meter_->setSource(nullptr);` in `SOURCE`

</details>

<details><summary><code>development_version_414_flux_encoder_export_contract_test.py</code> (2)</summary>

- `../../packages/flux-common/Shared/flux-encoder-client.cpp` in `cmake`
- `../../packages/flux-common/Shared/flux-encoder-client.h` in `cmake`

</details>

<details><summary><code>development_version_417_multi_title_project_contract_test.py</code> (1)</summary>

- `OUTPUT_NAME "Flux Motion"` in `cmake`

</details>

<details><summary><code>editor_usability_frame_pacing_revision_212_3_contract_test.py</code> (1)</summary>

- `auto *editor_3d_bar = new QWidget(canvas_zoom_bar);` in `commands`

</details>

<details><summary><code>editor_video_playback_decode_revision_248_contract_test.py</code> (1)</summary>

- `first_editor_text_raster` in `source_playback`

</details>

<details><summary><code>effect_pipeline_audit_revision_238_contract_test.py</code> (2)</summary>

- `gpu-effects-v21-organic-damage-motion239` in `gpu`
- `compile(LayerEffectType::Blur)` in `blur_backend`

</details>

<details><summary><code>effects_ui_presets_animation_revision_226_contract_test.py</code> (2)</summary>

- `gpu-effects-v21-organic-damage-motion239` in `gpu`
- `Reset effect` in `panel`

</details>

<details><summary><code>gpu_text_glyph_overdraw_contract_test.py</code> (2)</summary>

- `required_padding = std::clamp` in `renderer`
- `extents.outside + 2.5f` in `renderer`

</details>

<details><summary><code>gui_parenting_3d_revision_205_contract_test.py</code> (4)</summary>

- `spin->setFixedSize(70, 20)` in `props`
- `field->setFixedSize(90, 20)` in `props`
- `transform_grid->addWidget(transform_scale_field_z_, 1, 4` in `props`
- `transform_grid->addWidget(chk_scale_lock_, 1, 5` in `props`

</details>

<details><summary><code>hardware_depth_pipeline_contract_test.py</code> (1)</summary>

- `run.writer_count >= 1 || run.transparent_count >= 2` in `compositor`

</details>

<details><summary><code>inspector_widget_unification_revision_240_contract_test.py</code> (1)</summary>

- `"development_version": 243` in `manifest`

</details>

<details><summary><code>keying_matte_spill_revision_225_contract_test.py</code> (3)</summary>

- `static_cast<std::size_t>(LayerEffectType::DigitalDistortion) + 1` in `registry`
- `raw_effect_type <= (int)LayerEffectType::DigitalDistortion` in `loader`
- `gpu-effects-v17-keying-matte` in `gpu`

</details>

<details><summary><code>layer_3d_gui_transparency_contract_test.py</code> (8)</summary>

- `hl->addWidget(dimension_toggle);` in `stack`
- `transform_grid->addWidget(transform_position_field_z_, 0, 4` in `props_ui`
- `transform_grid->addWidget(transform_scale_field_z_, 1, 4` in `props_ui`
- `transform_grid->addWidget(transform_anchor_field_z_, 2, 4` in `props_ui`
- `transform_grid->addWidget(transform_rotation_field_z_, 3, 4` in `props_ui`
- `orientation_layout->addWidget(field_orientation_z)` in `props_ui`
- `show_3d ? 4 : 2` in `props_refresh`
- `run.transparent_count >= 2` in `compositor`

</details>

<details><summary><code>live_properties_layout_defaults_revision_254_contract_test.py</code> (2)</summary>

- `layer_->use_as_scene_mask = v && layer_->type != LayerType::Video && layer_->type != LayerType::Image;` in `transform`
- `appearance_grid->setHorizontalSpacing(12);` in `appearance`

</details>

<details><summary><code>modular_visual_effects_sdk_revision_233_contract_test.py</code> (4)</summary>

- `OBS_FXM_DEVELOPMENT_VERSION "243"` in `text`
- `FXM_DEVELOPMENT_VERSION "243"` in `text`
- `kCurrentDevelopmentVersion = 243` in `text`
- `Development Version 243 fixes parented/direct-image Color Overlay raster invalidation` in `text`

</details>

<details><summary><code>motion_blur_organic_damage_revision_239_contract_test.py</code> (3)</summary>

- `imageLike ? 1.5 : 0.8` in `sampling`
- `imageLike ? 96 : 48` in `sampling`
- `? (image_or_video_motion ? 96 : 48)` in `gpu_motion`

</details>

<details><summary><code>motion_blur_shared_engine_v0818_contract_test.py</code> (1)</summary>

- `imageLike ? 1.5 : 0.8` in `policy`

</details>

<details><summary><code>range_video_decode_playback_revision_234_contract_test.py</code> (1)</summary>

- `"development_version": 243` in `manifest`

</details>

<details><summary><code>scene_mask_video_audio_cleanup_hotfix_231_contract_test.py</code> (2)</summary>

- `l->type != LayerType::Video` in `data`
- `title->layers[i]->type != LayerType::Video` in `source_registration`

</details>

<details><summary><code>standalone_canvas_transform_contract_test.py</code> (1)</summary>

- `painter.setWorldTransform(local_to_canvas)` in `SOURCE`

</details>

<details><summary><code>stinger_graphic_type_contract_test.py</code> (3)</summary>

- `stinger_transition_point = 1.0` in `actions`
- `../../plugins/obs/flux-motion/src/stinger-transition.cpp` in `cmake`
- `../../plugins/obs/flux-motion/src/stinger-transition.h` in `cmake`

</details>

<details><summary><code>three_d_pipeline_completion_revision_216_contract_test.py</code> (1)</summary>

- `gpu-effects-v17-keying-matte` in `gpu_key`

</details>

<details><summary><code>unified_editor_data_model_coordinate_audit_revision_214_contract_test.py</code> (1)</summary>

- `diagnostics_timer->setTimerType(Qt::PreciseTimer);` in `commands`

</details>

<details><summary><code>video_audio_playback_waveform_hotfix_227_contract_test.py</code> (1)</summary>

- `Keep presenting the last decoded frame` in `video_cpp`

</details>

<details><summary><code>video_audio_range_scene_mask_fx_timeline_revision_232_contract_test.py</code> (2)</summary>

- `"development_version": 243` in `manifest`
- `video_box_ = new QGroupBox(QStringLiteral("Video Layer")` in `popup`

</details>

<details><summary><code>video_audio_runtime_refresh_hotfix_227_contract_test.py</code> (1)</summary>

- `title_source_set_editor_title_snapshot(editor_audio_preview_source_, title_)` in `editor_audio`

</details>

<details><summary><code>video_decode_damage_engine_revision_237_contract_test.py</code> (3)</summary>

- `"development_version": 243` in `manifest`
- `media-requested:` in `video`
- `gpu-effects-v21-organic-damage-motion239` in `gpu`

</details>

<details><summary><code>video_decode_efficiency_scene_mask_transform_revision_231_contract_test.py</code> (3)</summary>

- `"development_version": 243` in `manifest`
- `return render_gpu_image_layer_base_raster_direct(title, layer, title_time, raster_scale);` in `gpu_masks`
- `label = "MASK"` in `compat`

</details>

<details><summary><code>video_frame_accurate_playback_audit_revision_230_contract_test.py</code> (4)</summary>

- `"development_version": 243` in `read('tests/test-suite-manifest.json')`
- `timeline frame N selects floor(N * media_fps / project_fps)` in `runtime`
- `media_offset_frames = static_cast<qint64>(std::floor` in `runtime`
- `video-frame-map=timeline:` in `read('Core/title-video-runtime.cpp')`

</details>

<details><summary><code>video_layer_performance_ui_3d_revision_229_contract_test.py</code> (3)</summary>

- `selected_transform_requires_full_refresh` in `src`
- `!selected_transform_requires_full_refresh` in `src`
- `"development_version": 243` in `manifest`

</details>

<details><summary><code>video_layer_visual_effects_performance_revision_228_contract_test.py</code> (2)</summary>

- `video-frame-map=timeline:` in `video_runtime_cpp`
- `media-requested:` in `video_runtime_cpp`

</details>

<details><summary><code>video_playback_range_damage_effects_revision_235_contract_test.py</code> (1)</summary>

- `"development_version": 243` in `manifest`

</details>

## E. Documentation wording (1 checks, 1 tests)

Update or drop.

<details><summary><code>live_properties_layout_defaults_revision_254_contract_test.py</code> (1)</summary>

- `const bool exposes_value = exposed[col] && exposed[col]->expose_text;` in `dock`

</details>

## F. Other condition (order, count, either-of) (54 checks, 16 tests)

Needs reading case by case.

<details><summary><code>development_version_268_text_styles_scale_undo_contract_test.py</code> (1)</summary>

- `"glyph_origin_x + (raw_x0 - glyph_origin_x) * raster_scale_x" in renderer or "glyph_transform.scale(raster_scale_x, 1.0);" in renderer or "glyph_transform.scale`

</details>

<details><summary><code>development_version_361_obs_duplicate_scene_preview_contract_test.py</code> (10)</summary>

- `token in cues or token in lifecycle [token='obs_frontend_get_current_preview_scene()']`
- `token in cues or token in lifecycle [token='obs_scene_duplicate(']`
- `token in cues or token in lifecycle [token='OBS_SCENE_DUP_PRIVATE_REFS']`
- `token in cues or token in lifecycle [token='obs_frontend_set_current_preview_scene(']`
- `token in cues or token in lifecycle [token='obs_scene_add(']`
- `token in cues or token in lifecycle [token='obs_sceneitem_set_bounds_type(preview_item, OBS_BOUNDS_STRETCH)']`
- `token in cues or token in lifecycle [token='obs_sceneitem_set_locked(preview_item, true)']`
- `token in cues or token in lifecycle [token='obs_sceneitem_set_order(preview_item, OBS_ORDER_MOVE_TOP)']`
- `token in cues or token in lifecycle [token='obs_sceneitem_remove(live_cue_obs_preview_item_)']`
- `source_registration.count("editor_title_snapshot_for_source(data)") >= 4 []`

</details>

<details><summary><code>development_version_363_obs_preview_relative_hotkeys_contract_test.py</code> (8)</summary>

- `token in cues or token in dock_header [token='obs_scene_duplicate(']`
- `token in cues or token in dock_header [token='OBS_SCENE_DUP_PRIVATE_REFS']`
- `token in cues or token in dock_header [token='live_cue_obs_private_preview_scene_']`
- `token in cues or token in dock_header [token='live_cue_obs_previous_preview_scene_source_']`
- `token in cues or token in dock_header [token='obs_frontend_set_current_preview_scene(']`
- `token in cues or token in dock_header [token='obs_scene_release(live_cue_obs_private_preview_scene_)']`
- `f"TitleProgramHotkeyCommand::{command}" in cues [command='NextCue']`
- `f"TitleProgramHotkeyCommand::{command}" in cues [command='PreviousCue']`

</details>

<details><summary><code>development_version_390_shadowmap_motion_blur_open_contract_test.py</code> (1)</summary>

- `presentation.count('fxm_create_motion_blur_accumulation_target()') >= 4 []`

</details>

<details><summary><code>development_version_395_performance_audit_contract_test.py</code> (1)</summary>

- `package_example and package_example.group(1) == public_version [public_version='0.8.21-alpha']`

</details>

<details><summary><code>gpu_effects_transitions_msvc_scope_hotfix_227_contract_test.py</code> (1)</summary>

- `gpu_tick.count("editor_title_snapshot_for_source(data)") == 1 []`

</details>

<details><summary><code>keyframed_group_reparent_revision_214_3_contract_test.py</code> (1)</summary>

- `"keyframe count" in readme or "keyframe-safe" in readme []`

</details>

<details><summary><code>keying_matte_spill_revision_225_contract_test.py</code> (5)</summary>

- `f"LayerEffectType::{name}" in gpu [name='ChromaKey']`
- `f"LayerEffectType::{name}" in gpu [name='LumaKey']`
- `f"LayerEffectType::{name}" in gpu [name='ColorRange']`
- `f"LayerEffectType::{name}" in gpu [name='SpillSuppression']`
- `f"LayerEffectType::{name}" in gpu [name='MatteChoker']`

</details>

<details><summary><code>lens_distortion_finishing_effects_revision_224_contract_test.py</code> (19)</summary>

- `f'technique = "{technique}"' in gpu [technique='Sharpen']`
- `f'technique = "{technique}"' in gpu [technique='UnsharpMask']`
- `f'technique = "{technique}"' in gpu [technique='HighPass']`
- `f'technique = "{technique}"' in gpu [technique='Clarity']`
- `f'technique = "{technique}"' in gpu [technique='BilateralSharpen']`
- `f'technique = "{technique}"' in gpu [technique='GlareComposite']`
- `f'technique = "{technique}"' in gpu [technique='HalationComposite']`
- `f'case LayerEffectType::{effect}: technique = "{effect}"' in gpu [effect='LensDistortion']`
- `f'case LayerEffectType::{effect}: technique = "{effect}"' in gpu [effect='ChromaticAberration']`
- `f'case LayerEffectType::{effect}: technique = "{effect}"' in gpu [effect='DirectionalBlur']`
- `f'case LayerEffectType::{effect}: technique = "{effect}"' in gpu [effect='ZoomBlur']`
- `f'case LayerEffectType::{effect}: technique = "{effect}"' in gpu [effect='RadialBlur']`
- `f'case LayerEffectType::{effect}: technique = "{effect}"' in gpu [effect='Ripple']`
- `f'case LayerEffectType::{effect}: technique = "{effect}"' in gpu [effect='WaveWarp']`
- `f'case LayerEffectType::{effect}: technique = "{effect}"' in gpu [effect='Pixelate']`
- `f'case LayerEffectType::{effect}: technique = "{effect}"' in gpu [effect='EdgeDetect']`
- `f'case LayerEffectType::{effect}: technique = "{effect}"' in gpu [effect='Posterize']`
- `f'case LayerEffectType::{effect}: technique = "{effect}"' in gpu [effect='Threshold']`
- `f'case LayerEffectType::{effect}: technique = "{effect}"' in gpu [effect='Scanlines']`

</details>

<details><summary><code>live_properties_layout_defaults_revision_254_contract_test.py</code> (1)</summary>

- `'if (!edit)' in dock and 'fxm_panel_defaults_icon(palette())' in dock []`

</details>

<details><summary><code>range_video_decode_playback_revision_234_contract_test.py</code> (1)</summary>

- `'title_->playback_mode == 1' in playback and 'loop_start' in playback []`

</details>

<details><summary><code>unified_effects_runtime_revision_220_contract_test.py</code> (1)</summary>

- `compat.count("gs_texture_create") == 1 []`

</details>

<details><summary><code>video_audio_range_scene_mask_fx_timeline_revision_232_contract_test.py</code> (1)</summary>

- `'normal effect' in compat and 'stack is applied after this base raster' in compat []`

</details>

<details><summary><code>video_frame_accurate_playback_audit_revision_230_contract_test.py</code> (1)</summary>

- `'layer.video_loop' in runtime and 'span_frames' in runtime []`

</details>

<details><summary><code>video_proxy_decode_hardware_revision_242_contract_test.py</code> (1)</summary>

- `re.search(r"kCurrentDevelopmentVersion = (24[2-9]|[3-9][0-9]{2,})", schema) and "case 242:" in schema []`

</details>

<details><summary><code>video_time_remap_frame_interpolation_revision_243_contract_test.py</code> (1)</summary>

- `aborted: SyntaxError`

</details>

## G. Check cannot run (37 checks, 14 tests)

An earlier lookup in the same test fails. Re-evaluate after the lookup is fixed.

<details><summary><code>development_version_263_audio_sync_gui_gap_contract_test.py</code> (2)</summary>

- `error IndexError in: tail = prerender.split("diagnostics_ = new QLabel(cache_section_);")[1].split("for (auto *combo")[0]`
- `root->addStretch` in `tail`

</details>

<details><summary><code>development_version_265_skip_frames_no_audio_contract_test.py</code> (1)</summary>

- `error IndexError in: guarded = tick.split("title_has_editor_audio_clock(title_)) {")[1].split("if (cache_settings.cached_frames_only")[0]`

</details>

<details><summary><code>development_version_356_restart_loop_transport_contract_test.py</code> (1)</summary>

- `error ValueError in: audio_gate = transport[ transport.index("if (!stop_after_frame && !loop_discontinuity"): transport.index("if (cache_settings.cached_frames_`

</details>

<details><summary><code>development_version_363_obs_preview_relative_hotkeys_contract_test.py</code> (7)</summary>

- `error ValueError in: user_lookup = cues.index("config_t *user_config = obs_frontend_get_user_config();")`
- `error NameError in: user_value = cues.index("config_has_user_value(", user_lookup)`
- `error NameError in: global_lookup = cues.index("obs_frontend_get_global_config()", user_value)`
- `user_lookup < user_value < global_lookup [] raised NameError`
- `error ValueError in: relative_start = cues.index("if (command == TitleProgramHotkeyCommand::NextCue ||")`
- `error NameError in: relative_end = cues.index("if (command == TitleProgramHotkeyCommand::Uncue)", relative_start)`
- `error NameError in: relative = cues[relative_start:relative_end]`

</details>

<details><summary><code>development_version_395_performance_audit_contract_test.py</code> (1)</summary>

- `int(package_example.group(2)) >= 395 [] raised AttributeError`

</details>

<details><summary><code>development_version_405_obs_audio_meter_contract_test.py</code> (1)</summary>

- `SOURCE.index("editor_audio_meter_->setSource(nullptr);") < SOURCE.index( "obs_source_release(editor_audio_preview_source_);" ) [] raised ValueError`

</details>

<details><summary><code>editor_usability_frame_pacing_revision_212_3_contract_test.py</code> (3)</summary>

- `error ValueError in: separator_add = commands.index("canvas_zoom_layout->addWidget(editor_3d_separator);")`
- `error ValueError in: bar_add = commands.index("canvas_zoom_layout->addWidget(editor_3d_bar);")`
- `adaptive_add < separator_add < bar_add < row_add [adaptive_add=16190; row_add=22530] raised NameError`

</details>

<details><summary><code>full_3d_spatial_motion_paths_revision_208_contract_test.py</code> (5)</summary>

- `error AssertionError in: raise AssertionError(f"missing Development Version 208 contract: {label} ({needle})")`
- `error AssertionError in: raise AssertionError(f"missing Development Version 208 contract: {label} ({needle})")`
- `error AssertionError in: raise AssertionError(f"missing Development Version 208 contract: {label} ({needle})")`
- `error AssertionError in: raise AssertionError(f"missing Development Version 208 contract: {label} ({needle})")`
- `error AssertionError in: raise AssertionError(f"missing Development Version 208 contract: {label} ({needle})")`

</details>

<details><summary><code>gui_cleanup_video_waveform_loading_revision_249_contract_test.py</code> (3)</summary>

- `error AssertionError in: raise AssertionError("missing revision bump for 249/250/251")`
- `error AssertionError in: raise AssertionError(f"missing {label}: {needle}")`
- `error AssertionError in: raise AssertionError(f"missing {label}: {needle}")`

</details>

<details><summary><code>gui_parenting_3d_revision_205_contract_test.py</code> (2)</summary>

- `shape_props.index("shape_grid->addWidget(field_height, 0, 3)") < shape_props.index("shape_grid->addWidget(chk_size_lock_, 0, 4") [] raised ValueError`
- `image_props.index('make_image_box_size_field(fxm_tr("OBSTitles.H")') < image_props.index("image_box_size_grid->addWidget(chk_image_box_size_lock_, 0, 4") [] rai`

</details>

<details><summary><code>image_gpu_filtering_box_size_revision_251_contract_test.py</code> (3)</summary>

- `error AssertionError in: raise AssertionError(f"missing {label}: {needle}")`
- `error AssertionError in: raise AssertionError(f"missing {label}: {needle}")`
- `error AssertionError in: raise AssertionError(f"missing {label}: {needle}")`

</details>

<details><summary><code>layer_3d_gui_transparency_contract_test.py</code> (1)</summary>

- `stack.index("hl->addWidget(dimension_toggle);") > stack.index("hl->addWidget(matte_invert)") [] raised ValueError`

</details>

<details><summary><code>msvc_anchor_preset_scope_revision_206_contract_test.py</code> (2)</summary>

- `error ValueError in: constructor_end = sync.index(" ticker_status_timer_->start();\n}")`
- `constructor_end < anchor_definition < set_title_definition [anchor_definition=73779; set_title_definition=74102] raised NameError`

</details>

<details><summary><code>property_panel_motion_blur_revision_250_contract_test.py</code> (5)</summary>

- `error AssertionError in: raise AssertionError("missing build development version 250/251")`
- `error AssertionError in: raise AssertionError(f"missing {label}: {needle}")`
- `error AssertionError in: raise AssertionError(f"missing {label}: {needle}")`
- `error AssertionError in: raise AssertionError(f"missing {label}: {needle}")`
- `error AssertionError in: raise AssertionError(f"missing {label}: {needle}")`

</details>
