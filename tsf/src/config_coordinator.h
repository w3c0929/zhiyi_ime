// Copyright (c) 2026 CxxIME Contributors. Apache License 2.0.

#ifndef CXXIME_TSF_CONFIG_COORDINATOR_H_
#define CXXIME_TSF_CONFIG_COORDINATOR_H_

#include <cstdint>
#include <memory>

#include <windows.h>

#include <cxxime/config.h>
#include <cxxime/control_protocol.h>

namespace cxxime_tsf {

constexpr UINT WM_CXXIME_CONFIG_CHANGED = WM_APP + 0x314;
constexpr UINT WM_CXXIME_UI_COMMAND = WM_APP + 0x315;
constexpr UINT WM_CXXIME_REFRESH_CAPS_LOCK = WM_APP + 0x316;
// A Ctrl+0..9 taken by the translation key hook: wParam the key, lParam 1 for its key-up.
constexpr UINT WM_CXXIME_TRANSLATION_KEY = WM_APP + 0x317;
constexpr UINT_PTR TIMER_CXXIME_INPUT_INDICATOR_REFRESH = 0xC317;
// A conversion mode change from outside is judged a moment later (TextService::
// _settle_conversion_change): restored by a focus change, or set by a program.
constexpr UINT_PTR TIMER_CXXIME_CONVERSION_SETTLE = 0xC318;
// Voice input: where the server's recording is (TextService::_poll_voice).
constexpr UINT_PTR TIMER_CXXIME_VOICE_POLL = 0xC319;
// Selection translation: the key hook took the translate key (TextService::_process_selection_translate).
constexpr UINT WM_CXXIME_TRANSLATE_SELECTION = WM_APP + 0x31A;
// Selection translation: where the server's translation is (TextService::_poll_translation).
constexpr UINT_PTR TIMER_CXXIME_TRANSLATE_POLL = 0xC31A;
// AI actions: the menu key was taken (TextService::_process_ai_action_selection).
constexpr UINT WM_CXXIME_AI_ACTION_SELECTION = WM_APP + 0x31B;
// AI actions: a tapped modifier key is watched while it is held (TextService::_watch_ai_action_tap):
// some programs never hand a text service the modifier's key-up, and the tap would go unnoticed.
constexpr UINT_PTR TIMER_CXXIME_AI_TAP_WATCH = 0xC31B;
// Caps Lock: a tapped Shift that would turn it off is watched the same way while it is held
// (TextService::_watch_shift_tap) — the same programs hand no modifier key-up.
constexpr UINT_PTR TIMER_CXXIME_SHIFT_TAP_WATCH = 0xC31D;
// The document focus came back to the composition after a gap (TextService::
// _resume_composition_after_focus_gap). The candidates are shown again outside the focus
// notification, where the document may be locked. (0x31A and 0x31B are taken above.)
constexpr UINT WM_CXXIME_RESUME_COMPOSITION = WM_APP + 0x31C;

struct ConfigSnapshot {
    cxxime::ConfigGeneration generation;
    std::shared_ptr<const cxxime::Config> config;
};

std::uint32_t allocate_config_subscription_id();
ConfigSnapshot subscribe_config_updates(HWND window, std::uint32_t subscription_id);
void unsubscribe_config_updates(HWND window, std::uint32_t subscription_id);
void shutdown_tsf_log_writer_if_no_config_subscribers();
ConfigSnapshot current_config_snapshot();
// A merge patch (RFC 7386) into the user's settings, the server writes the file: the same path the
// settings program and the taskbar menu take. Used by the voice post-processing list, which sets
// ai.use_for.voice and ai.voice_polish_action when a row is picked.
void patch_user_config(const std::string& merge_patch_json);

} // namespace cxxime_tsf

#endif // CXXIME_TSF_CONFIG_COORDINATOR_H_
