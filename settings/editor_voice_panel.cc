// Copyright (c) 2026 Zhiyi IME Contributors. GPL-3.0-only.
//
// The Voice input page (docs/voice-input.md): turn it on, the voice key set on the Keys page,
// download, update and remove the recognition model (update.h: the release tagged "voice";
// voice_files.h: where it goes), the model itself, the language and numbers as digits. All
// models run on the processor. The longest recording (voice.max_seconds) is only in the file.

#include "editor_app.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>

#include <json.hpp>

#include <cxxime/data_path.h>
#include <cxxime/version.h>
#include <cxxime/voice_files.h>
#include <cxxime/voice_recognizer.h>

#include "editor_app_internal.h"
#include "i18n.h"
#include "key_capture.h"

namespace cxxime {
namespace settings {

namespace {

namespace fs = std::filesystem;

enum ControlId {
    kVoiceEnableId = 5801,
    kVoiceKeysLinkId,
    kVoiceActionId,
    kVoiceRemoveId,
    kVoiceLanguageId,
    kVoiceItnId,
    kVoiceModelId,
    kVoiceImportId,
};

// The selectable recognition models (voice.model). Sizes are the download sizes from the
// voice release's "models" list, shown before the manifest is at hand.
struct VoiceModelChoice {
    const char* id;
    const wchar_t* name;
    std::uint64_t mb;
};
constexpr VoiceModelChoice kVoiceModels[] = {
    {cxxime::voice::kVoiceSenseVoiceId, L"SenseVoice Small (INT8)", 239},
    {cxxime::voice::kVoiceFunAsrId, L"Fun-ASR-Nano", 1009},
    {cxxime::voice::kVoiceQwen3Id, L"Qwen3-ASR 0.6B", 987},
};

constexpr UINT kVoiceCheckedMessage = WM_APP + 100;    // lParam: VoiceChecked*
constexpr UINT kVoiceProgressMessage = WM_APP + 101;   // wParam: MB done, lParam: MB in all
constexpr UINT kVoiceInstalledMessage = WM_APP + 102;  // lParam: VoiceInstalled*

// voice.language in combo order.
const char* const kLanguages[] = {"auto", "zh", "en", "yue"};
const char* const kLanguageLabels[] = {"voice.lang_auto", "voice.lang_zh", "voice.lang_en",
                                       "voice.lang_yue"};

struct VoiceChecked {
    update::VoiceCheckResult result;
};

struct VoiceInstalled {
    update::Status status = update::Status::kNetwork;
    std::wstring error;       // shown when not empty
    std::string model_id;     // the model that was installed ("" = the legacy SenseVoice install)
};

fs::path voice_root() { return fs::path(utf8_to_wstr(local_data_dir())) / voice::kVoiceDir; }

std::wstring fill(std::wstring text, std::initializer_list<std::wstring> values) {
    int i = 0;
    for (const std::wstring& value : values) {
        const std::wstring mark = L"{" + std::to_wstring(i++) + L"}";
        const size_t at = text.find(mark);
        if (at != std::wstring::npos) text.replace(at, mark.size(), value);
    }
    return text;
}

bool same_sha256(const fs::path& path, const std::string& sha256) {
    std::string hash;
    return update::sha256_file(path.wstring(), &hash) && hash == sha256;
}

// Downloads `manifest` into voice\v<N> and points voice.json at it. Files the installed version
// already has (same SHA-256) are linked, not downloaded again.
VoiceInstalled install(const update::VoiceManifest& manifest, const std::atomic<bool>* cancel,
                       HWND window, const update::OfflinePackage* package = nullptr) {
    VoiceInstalled result;
    const fs::path root = voice_root();
    const fs::path downloads = root / L"download";
    const std::wstring version = L"v" + std::to_wstring(manifest.version);
    const fs::path staging = root / (version + L".new");
    const fs::path final_dir = root / version;
    std::error_code error;
    fs::create_directories(downloads, error);
    fs::remove_all(staging, error);
    fs::create_directories(staging, error);

    const std::uint64_t total = manifest.total_size();
    std::uint64_t base = 0;
    DWORD last_post = 0;
    auto progress = [&](std::uint64_t done, std::uint64_t size) {
        if (done < size && GetTickCount() - last_post < 200) return;  // the end always shows
        last_post = GetTickCount();
        PostMessageW(window, kVoiceProgressMessage, static_cast<WPARAM>((base + done) >> 20),
                     static_cast<LPARAM>(total >> 20));
    };
    voice::InstalledModel installed;
    const bool have = voice::find_installed(&installed);
    for (const update::TranslatorFile& file : manifest.files) {
        const fs::path target = staging / fs::u8path(file.file);
        const fs::path old = have ? fs::path(installed.dir) / fs::u8path(file.file) : fs::path();
        if (have && fs::exists(old, error) && same_sha256(old, file.sha256)) {
            if (!CreateHardLinkW(target.c_str(), old.c_str(), nullptr)) fs::copy_file(old, target, error);
        }
        if (!fs::exists(target, error)) {
            // Downloads stay until the whole install is done: a failed try keeps what came.
            const fs::path download = downloads / fs::u8path(file.file);
            if (fs::exists(download, error) && same_sha256(download, file.sha256)) {
                progress(file.size, file.size);
            } else {
                result.status = package
                                    ? update::extract_offline_file(*package, file.file, file.size,
                                                                   file.sha256, download.wstring(),
                                                                   progress, cancel)
                                    : update::download_translator_file(file, download.wstring(),
                                                                       progress, cancel);
                if (result.status != update::Status::kOk) return result;
            }
            if (!CreateHardLinkW(target.c_str(), download.c_str(), nullptr)) {
                fs::copy_file(download, target, error);
                if (error) {
                    result.status = update::Status::kDisk;
                    return result;
                }
            }
        }
        base += file.size;
    }
    // Into place: the version folder, then voice.json (written beside it and swapped).
    fs::remove_all(final_dir, error);
    fs::rename(staging, final_dir, error);
    if (error) {
        result.status = update::Status::kDisk;
        return result;
    }
    const nlohmann::json state = {{"version", manifest.version}, {"dir", wstr_to_utf8(version)}};
    const fs::path json = root / voice::kVoiceInstalled;
    {
        std::ofstream out(fs::path(json.wstring() + L".tmp"), std::ios::binary | std::ios::trunc);
        out << state.dump(2) << "\n";
    }
    if (!MoveFileExW((json.wstring() + L".tmp").c_str(), json.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        result.status = update::Status::kDisk;
        return result;
    }
    // Older versions and the downloads go (a version the server still has loaded stays until
    // next time).
    fs::remove_all(downloads, error);
    for (const auto& entry : fs::directory_iterator(root, error)) {
        if (entry.is_directory() && entry.path() != final_dir) fs::remove_all(entry.path(), error);
    }
    result.status = update::Status::kOk;
    return result;
}

std::string model_id_at(int index) {
    if (index < 0 || index >= static_cast<int>(std::size(kVoiceModels))) {
        return cxxime::voice::kVoiceSenseVoiceId;
    }
    return kVoiceModels[index].id;
}

std::string model_dir_name(const std::string& id) {
    if (id == cxxime::voice::kVoiceFunAsrId) return "funasr-nano";
    if (id == cxxime::voice::kVoiceQwen3Id) return "qwen3-asr";
    return {};
}

const update::VoiceLocalModel* manifest_model(const update::VoiceManifest& manifest,
                                              const std::string& id) {
    for (const update::VoiceLocalModel& model : manifest.models) {
        if (model.id == id) return &model;
    }
    return nullptr;
}

// Installs one selectable model into voice\models\<dir>\ (the manifest's files, flat asset
// names mapped to their relative targets). The legacy install() above stays for SenseVoice.
VoiceInstalled install_model(const update::VoiceManifest& manifest,
                             const update::VoiceLocalModel& model,
                             const std::atomic<bool>* cancel, HWND window,
                             const update::OfflinePackage* package = nullptr) {
    VoiceInstalled result;
    result.model_id = model.id;
    const fs::path root = voice_root();
    const fs::path models_root = root / fs::u8path(voice::kVoiceModelsDir);
    const fs::path downloads = root / L"download";
    const fs::path final_dir = models_root / fs::u8path(model.dir);
    const fs::path staging = models_root / fs::u8path(model.dir + ".new");
    std::error_code error;
    fs::create_directories(downloads, error);
    fs::remove_all(staging, error);
    fs::create_directories(staging, error);

    const std::uint64_t total = model.total_size();
    std::uint64_t base = 0;
    DWORD last_post = 0;
    auto progress = [&](std::uint64_t done, std::uint64_t size) {
        if (done < size && GetTickCount() - last_post < 200) return;
        last_post = GetTickCount();
        PostMessageW(window, kVoiceProgressMessage, static_cast<WPARAM>((base + done) >> 20),
                     static_cast<LPARAM>(total >> 20));
    };
    for (const update::VoiceModelFile& file : model.files) {
        update::TranslatorFile transfer;
        transfer.file = file.asset;
        transfer.size = file.size;
        transfer.sha256 = file.sha256;
        transfer.url = manifest.download_prefix + update::kVoiceReleasePath + file.asset;

        const fs::path target = staging / fs::u8path(file.target);
        fs::create_directories(target.parent_path(), error);
        const fs::path old = final_dir / fs::u8path(file.target);
        if (fs::exists(old, error) && same_sha256(old, file.sha256)) {
            if (!CreateHardLinkW(target.c_str(), old.c_str(), nullptr)) fs::copy_file(old, target, error);
        }
        if (!fs::exists(target, error)) {
            const fs::path download = downloads / fs::u8path(file.asset);
            if (fs::exists(download, error) && same_sha256(download, file.sha256)) {
                progress(file.size, file.size);
            } else {
                result.status = package
                                    ? update::extract_offline_file(*package, file.asset, file.size,
                                                                   file.sha256, download.wstring(),
                                                                   progress, cancel)
                                    : update::download_translator_file(transfer, download.wstring(),
                                                                       progress, cancel);
                if (result.status != update::Status::kOk) return result;
            }
            if (!CreateHardLinkW(target.c_str(), download.c_str(), nullptr)) {
                fs::copy_file(download, target, error);
                if (error) {
                    result.status = update::Status::kDisk;
                    return result;
                }
            }
        }
        base += file.size;
    }
    fs::remove_all(final_dir, error);
    fs::create_directories(models_root, error);
    fs::rename(staging, final_dir, error);
    if (error) {
        result.status = update::Status::kDisk;
        return result;
    }
    result.status = update::Status::kOk;
    return result;
}

}  // namespace

void EditorApp::create_voice_panel(HWND panel) {
    const int x0 = kPanelPadLeft;
    RECT client = {};
    GetClientRect(panel, &client);
    const int labels = label_width({"voice.key", "voice.language", "voice.model"});

    int y = card_begin(panel, kPanelPadTop, tr("voice.card"));
    hVoiceEnable_ = make_check(kVoiceEnableId, tr("voice.enable"), x0, y, S(440), panel);
    y += kRowH;
    const int key_x = make_aligned_label(tr("voice.key"), x0, labels, y, panel);
    hVoiceKeyText_ = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE | SS_LEFT, key_x,
                                     y + S(5), S(200), S(kFontPt + 8), panel, nullptr,
                                     GetModuleHandle(nullptr), nullptr);
    SendMessageW(hVoiceKeyText_, WM_SETFONT, reinterpret_cast<WPARAM>(get_font()), TRUE);
    make_button(kVoiceKeysLinkId, tr("voice.key_set"), key_x + S(210), y, S(150), panel);
    y += kRowH;
    make_hint(tr("voice.usage"), x0, y - S(2), S(560), panel, 3);
    y += S(3 * (kFontPt + 6) + 6);
    y = card_end(panel, y);

    y = card_begin(panel, y, tr("voice.card_model"));
    // voice.model: the recognition model (the release's "models" list).
    const int model_x = make_aligned_label(tr("voice.model"), x0, labels, y, panel);
    hVoiceModel_ = make_combo(kVoiceModelId, model_x, y, S(320), panel);
    fill_voice_models();
    y += kRowH;
    // Without GitHub: the offline package, downloaded elsewhere (issue #52).
    make_web_link(kOfflinePackagesLinkId, tr("offline.link"), x0, y + S(4), S(260), panel);
    hVoiceImport_ = make_button(kVoiceImportId, tr("offline.import"), client.right - x0 - S(206), y,
                                S(206), panel);
    y += kRowH;
    hVoiceStatus_ = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE | SS_LEFT | SS_ENDELLIPSIS,
                                    x0, y + S(5), client.right - x0 - S(240), S(kFontPt + 8), panel,
                                    nullptr, GetModuleHandle(nullptr), nullptr);
    SendMessageW(hVoiceStatus_, WM_SETFONT, reinterpret_cast<WPARAM>(get_font()), TRUE);
    hVoiceAction_ = make_button(kVoiceActionId, L"", client.right - x0 - S(206), y, S(120), panel);
    hVoiceRemove_ = make_button(kVoiceRemoveId, tr("learning.remove"), client.right - x0 - S(78), y,
                                S(78), panel);
    y += kRowH;
    make_hint(tr("voice.model_hint"), x0, y - S(4), S(560), panel, 2);
    y += S(2 * (kFontPt + 6) + 8);

    const int language_x = make_aligned_label(tr("voice.language"), x0, labels, y, panel);
    hVoiceLanguage_ = make_combo(kVoiceLanguageId, language_x, y, S(300), panel);
    for (const char* key : kLanguageLabels) combo_add(hVoiceLanguage_, tr(key));
    y += kRowH;
    hVoiceItn_ = make_check(kVoiceItnId, tr("voice.itn"), x0, y, S(520), panel);
    y += kRowH;
    card_end(panel, y + S(4));
    show_voice_state();
}

// The three selectable models, with an installed mark and the size before it is downloaded.
void EditorApp::fill_voice_models() {
    if (!hVoiceModel_) return;
    SendMessageW(hVoiceModel_, CB_RESETCONTENT, 0, 0);
    int selected = 0;
    for (int i = 0; i < static_cast<int>(std::size(kVoiceModels)); ++i) {
        const std::string id = kVoiceModels[i].id;
        const bool installed = voice::find_model(id, nullptr);
        std::wstring text = kVoiceModels[i].name;
        text += installed ? L" · " + std::wstring(tr("voice.model_installed"))
                          : L" · " + fill(tr("voice.model_missing"),
                                          {std::to_wstring(kVoiceModels[i].mb)});
        combo_add(hVoiceModel_, text.c_str());
        if (id == config_.voice_model) selected = i;
    }
    combo_set_index(hVoiceModel_, selected);
}

void EditorApp::populate_voice() {
    if (!hVoiceEnable_) return;
    fill_voice_models();
    set_check(hVoiceEnable_, config_.voice_enable && voice::find_model(config_.voice_model, nullptr));
    int language = 0;
    for (int i = 0; i < static_cast<int>(std::size(kLanguages)); ++i) {
        if (config_.voice_language == kLanguages[i]) language = i;
    }
    combo_set_index(hVoiceLanguage_, language);
    set_check(hVoiceItn_, config_.voice_itn);
    show_voice_key();
    show_voice_state();
}

void EditorApp::read_voice(Config& config) {
    if (!hVoiceEnable_) return;
    const std::string model = model_id_at(hVoiceModel_ ? combo_index(hVoiceModel_) : 0);
    config.voice_model = model;
    config.voice_enable = voice::find_model(model, nullptr) && get_check(hVoiceEnable_);
    const int language = std::clamp(combo_index(hVoiceLanguage_), 0, static_cast<int>(std::size(kLanguages)) - 1);
    config.voice_language = kLanguages[language];
    config.voice_itn = get_check(hVoiceItn_);
}

// The voice key as the Keys page has it now (saved or not).
void EditorApp::show_voice_key() {
    if (!hVoiceKeyText_) return;
    const KeyChoice choice = hVoiceKey_ ? key_capture_get(hVoiceKey_) : KeyChoice::none();
    SetWindowTextW(hVoiceKeyText_, key_choice_text(choice, tr("voice.key_none")).c_str());
}

void EditorApp::show_voice_state() {
    if (!hVoiceStatus_) return;
    const int index = hVoiceModel_ ? combo_index(hVoiceModel_) : 0;
    const std::string id = model_id_at(index);
    const bool sense_voice = id == voice::kVoiceSenseVoiceId;
    voice::InstalledModel legacy;
    const bool have = sense_voice ? voice::find_installed(&legacy) : voice::find_model(id, nullptr);
    std::wstring status;
    const wchar_t* action = nullptr;
    switch (voice_busy_) {
    case VoiceBusy::kChecking:
        status = tr("learning.checking");
        break;
    case VoiceBusy::kDownloading:
        status = offline_progress_text(voice_importing_, voice_done_mb_, voice_total_mb_);
        action = tr("learning.cancel");
        break;
    case VoiceBusy::kNone:
        if (!have) {
            status = sense_voice
                         ? std::wstring(tr("voice.missing"))
                         : fill(tr("voice.model_missing"),
                                {std::to_wstring(kVoiceModels[index].mb)});
            action = tr("learning.download");
        } else if (!sense_voice) {
            status = tr("voice.model_installed");
        } else {
            status = fill(tr("voice.installed"), {std::to_wstring(legacy.version)});
            if (voice_remote_known_ && voice_remote_.version > legacy.version) {
                status += L" · " + fill(tr("learning.has_update"), {std::to_wstring(voice_remote_.version)});
                action = tr("learning.update_to");
            } else {
                if (voice_remote_known_) status += L" · " + std::wstring(tr("learning.latest"));
                action = tr("learning.check");
            }
        }
        break;
    }
    if (!voice_note_.empty() && voice_busy_ == VoiceBusy::kNone) status += L" · " + voice_note_;
    SetWindowTextW(hVoiceStatus_, status.c_str());
    std::wstring label = action ? action : L"";
    if (voice_busy_ == VoiceBusy::kNone && have && sense_voice && voice_remote_known_ &&
        voice_remote_.version > legacy.version) {
        label = fill(tr("learning.update_to"), {std::to_wstring(voice_remote_.version)});
    }
    SetWindowTextW(hVoiceAction_, label.c_str());
    ShowWindow(hVoiceAction_, action ? SW_SHOW : SW_HIDE);
    EnableWindow(hVoiceAction_, voice_busy_ != VoiceBusy::kChecking);
    ShowWindow(hVoiceRemove_, have && voice_busy_ == VoiceBusy::kNone ? SW_SHOW : SW_HIDE);
    // Voice input needs the model.
    EnableWindow(hVoiceEnable_, have && voice_busy_ == VoiceBusy::kNone);
    EnableWindow(hVoiceImport_, voice_busy_ == VoiceBusy::kNone);
    if (!have) set_check(hVoiceEnable_, false);
}

void EditorApp::start_voice_check() {
    voice_busy_ = VoiceBusy::kChecking;
    voice_note_.clear();
    show_voice_state();
    const HWND window = hwnd_;
    std::thread([window] {
        auto* checked = new VoiceChecked{update::check_voice()};
        if (!PostMessageW(window, kVoiceCheckedMessage, 0, reinterpret_cast<LPARAM>(checked))) delete checked;
    }).detach();
}

void EditorApp::start_voice_install() {
    voice_busy_ = VoiceBusy::kDownloading;
    voice_note_.clear();
    voice_done_mb_ = 0;
    voice_total_mb_ = 0;
    voice_cancel_ = std::make_shared<std::atomic<bool>>(false);
    show_voice_state();
    const HWND window = hwnd_;
    const auto cancel = voice_cancel_;
    const std::string model_id = model_id_at(hVoiceModel_ ? combo_index(hVoiceModel_) : 0);
    std::thread([window, cancel, model_id] {
        auto* done = new VoiceInstalled;
        const update::VoiceCheckResult checked = update::check_voice();
        if (checked.status != update::Status::kOk) {
            done->status = checked.status;
        } else if (!checked.manifest.min_app.empty() &&
                   update::is_newer_release(checked.manifest.min_app, CXXIME_VERSION_STRING)) {
            done->status = update::Status::kInvalid;
            done->error = fill(tr("voice.needs_app"), {utf8_to_wstr(checked.manifest.min_app)});
        } else if (model_id == voice::kVoiceSenseVoiceId) {
            *done = install(checked.manifest, cancel.get(), window);
        } else {
            const update::VoiceLocalModel* spec = manifest_model(checked.manifest, model_id);
            if (!spec) {
                done->status = update::Status::kInvalid;
                done->error = utf8_to_wstr(model_id) + L" not in voice.json";
            } else {
                *done = install_model(checked.manifest, *spec, cancel.get(), window);
            }
        }
        if (!PostMessageW(window, kVoiceInstalledMessage, 0, reinterpret_cast<LPARAM>(done))) delete done;
    }).detach();
}

void EditorApp::start_voice_import() {
    update::OfflinePackage package;
    if (!pick_offline_package(hwnd_, update::PackageKind::kVoice, &package)) return;
    const update::VoiceManifest& manifest = package.voice;
    if (!manifest.min_app.empty() && update::is_newer_release(manifest.min_app, CXXIME_VERSION_STRING)) {
        MessageBoxW(hwnd_, fill(tr("voice.needs_app"), {utf8_to_wstr(manifest.min_app)}).c_str(),
                    tr("window.title"), MB_OK | MB_ICONINFORMATION);
        return;
    }
    // What the package holds: the selected model when it is there, else SenseVoice (its "files"),
    // else the first model it carries.
    const std::string selected = model_id_at(hVoiceModel_ ? combo_index(hVoiceModel_) : 0);
    std::string id;
    const update::VoiceLocalModel* spec = manifest_model(manifest, selected);
    bool legacy = !manifest.files.empty();
    if (spec) {
        id = selected;
    } else if (legacy) {
        id = voice::kVoiceSenseVoiceId;
    } else if (!manifest.models.empty()) {
        id = manifest.models.front().id;
        spec = &manifest.models.front();
    }
    if (id.empty()) {
        MessageBoxW(hwnd_, tr("offline.invalid"), tr("window.title"), MB_OK | MB_ICONWARNING);
        return;
    }
    // The same install again: nothing to do.
    if (id == voice::kVoiceSenseVoiceId) {
        voice::InstalledModel installed;
        const bool have = voice::find_installed(&installed);
        if (have && installed.version == manifest.version) {
            MessageBoxW(hwnd_, fill(tr("offline.same"), {std::to_wstring(installed.version)}).c_str(),
                        tr("window.title"), MB_OK | MB_ICONINFORMATION);
            return;
        }
        if (have && installed.version > manifest.version &&
            MessageBoxW(hwnd_,
                        fill(tr("offline.older"), {std::to_wstring(manifest.version),
                                                   std::to_wstring(installed.version)})
                            .c_str(),
                        tr("window.title"), MB_OKCANCEL | MB_ICONQUESTION) != IDOK) {
            return;
        }
    } else if (voice::find_model(id, nullptr)) {
        MessageBoxW(hwnd_, fill(tr("offline.same"), {std::to_wstring(manifest.version)}).c_str(),
                    tr("window.title"), MB_OK | MB_ICONINFORMATION);
        return;
    }
    voice_busy_ = VoiceBusy::kDownloading;
    voice_importing_ = true;
    voice_note_.clear();
    voice_done_mb_ = 0;
    voice_total_mb_ = (id == voice::kVoiceSenseVoiceId ? manifest.total_size()
                                                       : (spec ? spec->total_size() : 0)) >> 20;
    voice_cancel_ = std::make_shared<std::atomic<bool>>(false);
    show_voice_state();
    const HWND window = hwnd_;
    const auto cancel = voice_cancel_;
    auto shared = std::make_shared<update::OfflinePackage>(std::move(package));
    const update::VoiceLocalModel model_spec = spec ? *spec : update::VoiceLocalModel{};
    std::thread([window, cancel, shared, id, model_spec] {
        auto* done = new VoiceInstalled;
        if (id == voice::kVoiceSenseVoiceId) {
            *done = install(shared->voice, cancel.get(), window, shared.get());
        } else {
            *done = install_model(shared->voice, model_spec, cancel.get(), window, shared.get());
        }
        if (!PostMessageW(window, kVoiceInstalledMessage, 0, reinterpret_cast<LPARAM>(done))) delete done;
    }).detach();
}

void EditorApp::remove_voice() {
    if (MessageBoxW(hwnd_, tr("voice.remove_confirm"), tr("window.title"), MB_OKCANCEL | MB_ICONQUESTION) !=
        IDOK) {
        return;
    }
    const std::string id = model_id_at(hVoiceModel_ ? combo_index(hVoiceModel_) : 0);
    std::error_code error;
    if (id == voice::kVoiceSenseVoiceId) {
        // The legacy single model: its version folders and voice.json, never voice\models.
        const fs::path root = voice_root();
        for (const auto& entry : fs::directory_iterator(root, error)) {
            const std::wstring name = entry.path().filename().wstring();
            if (entry.is_directory(error) && !name.empty() && name[0] == L'v') {
                fs::remove_all(entry.path(), error);
            }
        }
        fs::remove(root / voice::kVoiceInstalled, error);
    } else {
        const std::string dir = model_dir_name(id);
        if (!dir.empty()) fs::remove_all(voice::model_directory(dir), error);
    }
    set_check(hVoiceEnable_, false);
    voice_remote_known_ = false;
    voice_note_ = error ? tr("learning.translator_remove_later") : L"";
    fill_voice_models();
    show_voice_state();
}

bool EditorApp::handle_voice_command(int control_id, int notification) {
    switch (control_id) {
    case kVoiceEnableId:
        if (notification == BN_CLICKED) show_voice_state();
        return true;
    case kVoiceKeysLinkId:
        if (notification == BN_CLICKED) show_panel(2);  // the Keys page
        return true;
    case kVoiceLanguageId:
    case kVoiceItnId:
        return true;
    case kVoiceModelId:
        if (notification == CBN_SELCHANGE) show_voice_state();
        return true;
    case kVoiceActionId:
        if (notification != BN_CLICKED) return true;
        if (voice_busy_ == VoiceBusy::kDownloading) {
            if (voice_cancel_) voice_cancel_->store(true);
        } else if (voice_busy_ == VoiceBusy::kNone) {
            const std::string id = model_id_at(hVoiceModel_ ? combo_index(hVoiceModel_) : 0);
            if (id != voice::kVoiceSenseVoiceId) {
                if (!voice::find_model(id, nullptr)) start_voice_install();
            } else {
                voice::InstalledModel installed;
                const bool have = voice::find_installed(&installed);
                if (!have || (voice_remote_known_ && voice_remote_.version > installed.version)) {
                    start_voice_install();
                } else {
                    start_voice_check();
                }
            }
        }
        return true;
    case kVoiceRemoveId:
        if (notification == BN_CLICKED && voice_busy_ == VoiceBusy::kNone) remove_voice();
        return true;
    case kVoiceImportId:
        if (notification == BN_CLICKED && voice_busy_ == VoiceBusy::kNone) start_voice_import();
        return true;
    default:
        return false;
    }
}

bool EditorApp::handle_voice_message(UINT message, WPARAM wparam, LPARAM lparam) {
    switch (message) {
    case kVoiceCheckedMessage: {
        std::unique_ptr<VoiceChecked> checked(reinterpret_cast<VoiceChecked*>(lparam));
        voice_busy_ = VoiceBusy::kNone;
        if (checked->result.status == update::Status::kOk) {
            voice_remote_ = checked->result.manifest;
            voice_remote_known_ = true;
        } else {
            voice_note_ = checked->result.status == update::Status::kInvalid ? tr("learning.failed_invalid")
                                                                              : tr("learning.failed_network");
        }
        show_voice_state();
        return true;
    }
    case kVoiceProgressMessage:
        voice_done_mb_ = static_cast<std::uint64_t>(wparam);
        voice_total_mb_ = static_cast<std::uint64_t>(lparam);
        show_voice_state();
        return true;
    case kVoiceInstalledMessage: {
        std::unique_ptr<VoiceInstalled> done(reinterpret_cast<VoiceInstalled*>(lparam));
        voice_busy_ = VoiceBusy::kNone;
        const bool imported = voice_importing_;
        voice_importing_ = false;
        voice_cancel_.reset();
        voice_remote_known_ = false;
        if (done->status == update::Status::kOk) {
            voice_note_.clear();
            set_check(hVoiceEnable_, true);  // downloaded to be used: on (saved with the others)
            if (!done->model_id.empty()) {
                // A selectable model (voice.model): it becomes the one in use.
                config_.voice_model = done->model_id;
                fill_voice_models();
                show_voice_state();
                save_config();
                return true;
            }
            fill_voice_models();
            show_voice_state();
            return true;
        } else {
            voice_note_ = !done->error.empty() ? done->error
                          : done->status == update::Status::kCancelled ? tr(imported ? "offline.cancelled" : "learning.cancelled")
                          : done->status == update::Status::kDisk      ? tr("voice.failed_disk")
                          : done->status == update::Status::kInvalid   ? tr(imported ? "offline.invalid_file" : "learning.failed_invalid")
                                                                        : tr("learning.failed_network");
        }
        show_voice_state();
        return true;
    }
    default:
        return false;
    }
}

}  // namespace settings
}  // namespace cxxime
