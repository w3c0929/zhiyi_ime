// Copyright (c) 2026 CxxIME Contributors. Apache License 2.0.

#include <cxxime/config.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <utility>

#include <json.hpp>

#include <cxxime/ai_actions.h>
#include <cxxime/input_limits.h>
#include <cxxime/logging.h>
#include <cxxime/pinyin_scheme.h>

namespace cxxime {

template <typename Json>
static void load_int(Json& obj, const char* key, int& val) {
    if (obj.contains(key) && obj[key].is_number()) val = obj[key].get<int>();
}

template <typename Json>
static void load_string(Json& obj, const char* key, std::string& val) {
    if (obj.contains(key) && obj[key].is_string()) val = obj[key].get<std::string>();
}

template <typename Json>
static void load_bool(Json& obj, const char* key, bool& val) {
    if (obj.contains(key) && obj[key].is_boolean()) val = obj[key].get<bool>();
}

template <typename Json>
static void load_double(Json& obj, const char* key, double& val) {
    if (obj.contains(key) && obj[key].is_number()) val = obj[key].template get<double>();
}

// False when the key is present but not a valid shortcut (the value is then disabled).
template <typename Json>
static bool load_keyboard_shortcut(Json& obj, const char* key, KeyboardShortcut& value,
                                   bool (*validator)(const KeyboardShortcut&)) {
    if (!obj.contains(key)) {
        return true;
    }
    KeyboardShortcut parsed;
    if (obj[key].is_string() &&
        parse_keyboard_shortcut(obj[key].template get<std::string>(), &parsed) &&
        validator(parsed)) {
        value = parsed;
        return true;
    }
    value = {};
    return false;
}

// A page key (shortcuts.page_up / page_down) is one of `allowed` or "" for none; anything else
// in the file is none.
template <typename Json>
static void load_page_key(Json& obj, const char* key, const char* allowed, char& value) {
    if (!obj.contains(key)) {
        return;
    }
    const std::string text = obj[key].is_string() ? obj[key].template get<std::string>() : "?";
    value = 0;
    if (text.size() == 1 && text[0] != '\0' && std::strchr(allowed, text[0])) {
        value = text[0];
    } else if (!text.empty()) {
        CXXIME_LOG(L"Config: shortcuts.%S is not one of %S, no page key", key, allowed);
    }
}

// Fuzzy pinyin pairs in the config file ("fuzzy_groups": ["z_zh", ...]).
bool switch_keys_valid(const Config& config) {
    const KeyboardShortcut* keys[] = {&config.ascii_toggle_shortcut,
                                      &config.english_style_shortcut,
                                      &config.punct_toggle_shortcut,
                                      &config.shape_toggle_shortcut,
                                      &config.voice_input_shortcut};
    for (size_t i = 0; i < std::size(keys); ++i) {
        if (!keys[i]->enabled()) continue;
        if (!is_valid_input_mode_shortcut(*keys[i]) || *keys[i] == config.activate_ime_shortcut) {
            return false;
        }
        for (size_t j = 0; j < i; ++j) {
            if (*keys[i] == *keys[j]) return false;
        }
    }
    return true;
}

void reset_switch_keys(Config& config) {
    const Config defaults;
    config.ascii_toggle_shortcut = {};
    config.english_style_shortcut = defaults.english_style_shortcut;
    config.punct_toggle_shortcut = defaults.punct_toggle_shortcut;
    config.shape_toggle_shortcut = defaults.shape_toggle_shortcut;
    config.voice_input_shortcut = {};
    // "code": the letters typed so far are committed, then the mode switches.
    config.ascii_switch_key["Shift_L"] = "code";
    config.ascii_switch_key["Shift_R"] = "code";
    config.ascii_switch_key["Control_L"] = "noop";
    config.ascii_switch_key["Control_R"] = "noop";
    config.ascii_switch_key["Alt_L"] = "noop";
    config.ascii_switch_key["Alt_R"] = "noop";
    for (KeyboardShortcut* key : {&config.english_style_shortcut, &config.punct_toggle_shortcut,
                                  &config.shape_toggle_shortcut}) {
        if (*key == config.activate_ime_shortcut) *key = {};
    }
}

static const std::pair<uint8_t, const char*> kFuzzyGroupNames[] = {
    {0x01, "z_zh"}, {0x02, "c_ch"}, {0x04, "s_sh"}, {0x08, "n_l"},
    {0x10, "an_ang"}, {0x20, "en_eng"}, {0x40, "in_ing"},
};

static uint8_t fuzzy_group_bit(const std::string& name) {
    for (const auto& [bit, group_name] : kFuzzyGroupNames) {
        if (name == group_name) {
            return bit;
        }
    }
    return 0;
}

static int muted_text_color(int foreground, int background) {
    constexpr int foreground_weight = 3;
    constexpr int background_weight = 2;
    constexpr int weight_sum = foreground_weight + background_weight;
    auto blend_channel = [&](int shift) {
        int foreground_channel = (foreground >> shift) & 0xff;
        int background_channel = (background >> shift) & 0xff;
        return (foreground_channel * foreground_weight + background_channel * background_weight) /
                weight_sum;
    };
    return (foreground & 0xff000000) | blend_channel(0) | (blend_channel(8) << 8) |
            (blend_channel(16) << 16);
}

static double linearized_color_channel(int channel) {
    const double value = channel / 255.0;
    if (value <= 0.04045) {
        return value / 12.92;
    }
    return std::pow((value + 0.055) / 1.055, 2.4);
}

static double relative_luminance(int color) {
    const int red = color & 0xff;
    const int green = (color >> 8) & 0xff;
    const int blue = (color >> 16) & 0xff;
    return 0.2126 * linearized_color_channel(red) + 0.7152 * linearized_color_channel(green) +
           0.0722 * linearized_color_channel(blue);
}

static double contrast_ratio(int left, int right) {
    const double left_luminance = relative_luminance(left);
    const double right_luminance = relative_luminance(right);
    const double lighter = (std::max)(left_luminance, right_luminance);
    const double darker = (std::min)(left_luminance, right_luminance);
    return (lighter + 0.05) / (darker + 0.05);
}

static int color_distance(int left, int right) {
    const int red = std::abs((left & 0xff) - (right & 0xff));
    const int green = std::abs(((left >> 8) & 0xff) - ((right >> 8) & 0xff));
    const int blue = std::abs(((left >> 16) & 0xff) - ((right >> 16) & 0xff));
    return red + green + blue;
}

static int blend_color(int source, int target, double amount) {
    auto blend_channel = [&](int shift) {
        const int source_channel = (source >> shift) & 0xff;
        const int target_channel = (target >> shift) & 0xff;
        return static_cast<int>(
            std::round(source_channel * (1.0 - amount) + target_channel * amount));
    };
    return blend_channel(0) | (blend_channel(8) << 8) | (blend_channel(16) << 16);
}

static int default_preedit_cursor_color(const Config::SchemeColors& colors) {
    constexpr double minimum_background_contrast = 4.5;
    constexpr int minimum_text_distance = 96;
    constexpr double blend_amounts[] = {0.0, 0.12, 0.24, 0.36, 0.48, 0.60, 0.72, 0.84};
    const int samples[] = {
        colors.hilited_candidate_back_color,
        colors.hilited_back_color,
        colors.border_color,
        colors.label_text_color,
        colors.candidate_text_color,
        colors.comment_text_color,
        colors.text_color,
        colors.hilited_candidate_text_color,
    };
    const int adjustment_target =
        contrast_ratio(0x000000, colors.back_color) > contrast_ratio(0xffffff, colors.back_color)
        ? 0x000000
        : 0xffffff;
    for (int sample : samples) {
        for (double amount : blend_amounts) {
            const int candidate = blend_color(sample, adjustment_target, amount);
            if (contrast_ratio(candidate, colors.back_color) >= minimum_background_contrast &&
                color_distance(candidate, colors.hilited_text_color) >= minimum_text_distance) {
                return candidate;
            }
        }
    }

    constexpr int cursor_on_light = 0x00c06700;           // RGB #0067c0
    constexpr int cursor_on_light_alternate = 0x002c26a4; // RGB #a4262c
    constexpr int cursor_on_dark = 0x003fd2ff;            // RGB #ffd23f
    constexpr int cursor_on_dark_alternate = 0x00ffc24c;  // RGB #4cc2ff

    const bool light_background = relative_luminance(colors.back_color) >= 0.5;
    const int preferred = light_background ? cursor_on_light : cursor_on_dark;
    const int alternate = light_background ? cursor_on_light_alternate : cursor_on_dark_alternate;
    if (color_distance(preferred, colors.hilited_text_color) >= minimum_text_distance) {
        return preferred;
    }
    return alternate;
}

static int default_preedit_active_back_color(const Config::SchemeColors& colors, bool dark) {
    constexpr double minimum_contrast = 4.5;
    double amount = dark ? 0.20 : 0.12;
    while (amount > 0.0) {
        const int candidate =
            blend_color(colors.back_color, colors.hilited_candidate_back_color, amount);
        if (contrast_ratio(candidate, colors.hilited_text_color) >= minimum_contrast) {
            return candidate;
        }
        amount -= 0.02;
    }
    return colors.back_color;
}

static void apply_config_json(Config& config, nlohmann::json& j) {
    if (j.contains("engine") && j["engine"].is_object()) {
        auto& e = j["engine"];
        load_int(e, "page_size", config.page_size);
        if (config.page_size < 1) config.page_size = 1;
        if (config.page_size > 100) config.page_size = 100;
        load_int(e, "input_mode", config.input_mode);
        if (config.input_mode < 0) config.input_mode = 0;
        if (config.input_mode > 1) config.input_mode = 0;
        load_string(e, "pinyin_scheme", config.pinyin_scheme);
        if (!find_pinyin_scheme(config.pinyin_scheme)) {
            CXXIME_LOG(L"Config: unknown pinyin scheme '%S', falling back to full Pinyin",
                       config.pinyin_scheme.c_str());
        }
        config.pinyin_scheme = normalize_pinyin_scheme_id(config.pinyin_scheme);
        // Shuangpin is a pinyin style on top of full pinyin: an old shuangpin pinyin_scheme
        // names the shuangpin scheme.
        if (resolve_pinyin_scheme(config.pinyin_scheme).kind == PinyinSchemeKind::kShuangpin) {
            config.shuangpin_scheme = config.pinyin_scheme;
            config.pinyin_scheme = default_pinyin_scheme().id;
        }
        load_string(e, "shuangpin_scheme", config.shuangpin_scheme);
        config.shuangpin_scheme = resolve_shuangpin_scheme(config.shuangpin_scheme).id;
        load_bool(e, "wubi_auto_commit", config.wubi_auto_commit);
        load_bool(e, "wubi_commit_first_on_fifth_key",
                  config.wubi_commit_first_on_fifth_key);
        load_bool(e, "wubi_restart_on_fifth_after_miss",
                  config.wubi_restart_on_fifth_after_miss);
        load_bool(e, "wubi_code_hint", config.wubi_code_hint);
        load_bool(e, "candidate_learning", config.candidate_learning);
        // Older configs: engine.input_mode (read above) and engine.pinyin_initials.
        bool initials = config.pinyin_style == PinyinStyle::kInitials;
        load_bool(e, "pinyin_initials", initials);
        if (e.contains("pinyin_initials")) {
            config.pinyin_style = initials ? PinyinStyle::kInitials : PinyinStyle::kFull;
        }
        std::string style;
        load_string(e, "input_style", style);
        if (style == "wubi") {
            config.input_mode = 1;
        } else if (style == "full" || style == "initials" || style == "shuangpin") {
            config.input_mode = 0;
            config.pinyin_style = style == "initials"    ? PinyinStyle::kInitials
                                  : style == "shuangpin" ? PinyinStyle::kShuangpin
                                                         : PinyinStyle::kFull;
        }
        load_bool(e, "fuzzy_pinyin", config.fuzzy_pinyin);
        if (e.contains("fuzzy_groups") && e["fuzzy_groups"].is_array()) {
            config.fuzzy_groups = 0;
            for (const auto& name : e["fuzzy_groups"]) {
                if (name.is_string()) {
                    config.fuzzy_groups |= fuzzy_group_bit(name.get<std::string>());
                }
            }
        }
    }

    if (j.contains("initial_state") && j["initial_state"].is_object()) {
        auto& initial = j["initial_state"];
        load_bool(initial, "full_shape", config.initial_full_shape);
        load_bool(initial, "chinese_punct", config.initial_chinese_punct);
        load_string(initial, "language", config.initial_language);
        // Anything else is the default (Chinese): a hand-written value is never a reason to fail.
        if (config.initial_language != "english" && config.initial_language != "auto") {
            config.initial_language = "chinese";
        }
    }

    if (j.contains("laya") && j["laya"].is_object()) {
        auto& l = j["laya"];
        load_bool(l, "enable", config.laya.enable);
        load_string(l, "model_dir", config.laya.model_dir);
        load_string(l, "onnx", config.laya.onnx);
        load_int(l, "min_candidates", config.laya.min_candidates);
        load_bool(l, "exact_pinyin_first", config.laya.exact_pinyin_first);
        load_int(l, "max_candidates", config.laya.max_candidates);
        load_double(l, "rank_prior_weight", config.laya.rank_prior_weight);
        load_double(l, "english_rank_prior_weight", config.laya.english_rank_prior_weight);
        load_double(l, "sentence_score_weight", config.laya.sentence_score_weight);
        load_int(l, "sentence_min_chars", config.laya.sentence_min_chars);
        load_int(l, "context_chars", config.laya.context_chars);
        load_int(l, "context_memory_seconds", config.laya.context_memory_seconds);
        config.laya.context_memory_seconds = (std::max)(0, config.laya.context_memory_seconds);
        load_int(l, "threads", config.laya.threads);
        load_bool(l, "cache", config.laya.cache);
        load_bool(l, "context_cache", config.laya.context_cache);
        load_bool(l, "next_words", config.laya.next_words);
        load_double(l, "next_min_probability", config.laya.next_min_probability);
        load_double(l, "next_ngram_weight", config.laya.next_ngram_weight);
        load_int(l, "next_ngram_pool", config.laya.next_ngram_pool);
        load_int(l, "next_beam", config.laya.next_beam);
        load_bool(l, "english", config.laya.english);
        load_int(l, "english_context_chars", config.laya.english_context_chars);
        load_bool(l, "continuation", config.laya.continuation);
        load_double(l, "continuation_weight", config.laya.continuation_weight);
        load_int(l, "continuation_min_syllables", config.laya.continuation_min_syllables);
        load_int(l, "continuation_paths", config.laya.continuation_paths);
        load_int(l, "continuation_delay_ms", config.laya.continuation_delay_ms);
        load_bool(l, "continuation_rerank", config.laya.continuation_rerank);
        load_int(l, "decoder_beam", config.laya.decoder_beam);
        load_double(l, "decoder_weight", config.laya.decoder_weight);
        load_bool(l, "decoder_cache", config.laya.decoder_cache);
        load_string(l, "ngram", config.laya.ngram);
        load_double(l, "ngram_weight", config.laya.ngram_weight);
        load_bool(l, "ngram_without_context", config.laya.ngram_without_context);
        load_int(l, "model_sentences", config.laya.model_sentences);
        config.laya.model_sentences = std::clamp(config.laya.model_sentences, 0, 256);
        load_double(l, "model_sentence_ngram_weight", config.laya.model_sentence_ngram_weight);
        load_double(l, "model_sentence_margin", config.laya.model_sentence_margin);
        // The same for the rank prior: 0.4 was the default until schema 1.1, which turned it off.
        // Applied once: a file saved since then (schema 1.1) keeps what it says.
        const bool before_rank_prior_off =
            !(j.contains("schema") && j["schema"].is_object() && j["schema"].value("version", "") == "1.1");
        if (before_rank_prior_off && config.laya.rank_prior_weight == 0.4)
            config.laya.rank_prior_weight = Config::LayaConfig{}.rank_prior_weight;
        if (l.contains("english_freq_weight") && l["english_freq_weight"].is_number())
            config.laya.english_freq_weight = l["english_freq_weight"].template get<double>();
        if (l.contains("english_correction_weight") && l["english_correction_weight"].is_number())
            config.laya.english_correction_weight =
                l["english_correction_weight"].template get<double>();
    }

    if (j.contains("english") && j["english"].is_object()) {
        auto& en = j["english"];
        load_bool(en, "mixed_in_chinese", config.english.mixed_in_chinese);
        load_int(en, "min_input", config.english.min_input);
        load_int(en, "position_in_pinyin", config.english.position_in_pinyin);
        load_bool(en, "completion_in_ascii", config.english.completion_in_ascii);
        load_bool(en, "word_mode", config.english.word_mode);
        load_int(en, "min_score", config.english.min_score);
        load_bool(en, "correction", config.english.correction);
        load_int(en, "correction_count", config.english.correction_count);
    }

    if (j.contains("style") && j["style"].is_object()) {
        auto& s = j["style"];
        load_string(s, "font_face", config.font_name);
        load_int(s, "font_point", config.font_size);
        if (config.font_size < 8) config.font_size = 8;
        if (config.font_size > 72) config.font_size = 72;
        load_string(s, "layout", config.layout);
        load_string(s, "render_backend", config.render_backend);
        // false: the popup shows what is typed (preedit row, focused part highlighted) and the
        // document stays empty — the Sogou-like card (docs/ai.md is not it; see settings-guide).
        load_bool(s, "inline_preedit", config.inline_preedit);
        load_string(s, "preedit_type", config.preedit_type);
        load_bool(s, "show_status", config.show_status);
        if (config.preedit_type != "composition" && config.preedit_type != "preview")
            config.preedit_type = "composition";
    }

    if (j.contains("layout") && j["layout"].is_object()) {
        auto& l = j["layout"];
        load_int(l, "min_width", config.layout_config.min_width);
        load_int(l, "max_width", config.layout_config.max_width);
        load_int(l, "max_height", config.layout_config.max_height);
        load_int(l, "margin_x", config.layout_config.margin_x);
        load_int(l, "margin_y", config.layout_config.margin_y);
        load_int(l, "spacing", config.layout_config.spacing);
        load_int(l, "candidate_spacing", config.layout_config.candidate_spacing);
        load_int(l, "row_spacing", config.layout_config.row_spacing);
        load_int(l, "hilite_spacing", config.layout_config.hilite_spacing);
        load_int(l, "hilite_padding_x", config.layout_config.hilite_padding_x);
        load_int(l, "hilite_padding_y", config.layout_config.hilite_padding_y);
        load_int(l, "round_corner", config.layout_config.round_corner);
        load_int(l, "round_corner_ex", config.layout_config.round_corner_ex);
        load_int(l, "label_font_point", config.layout_config.label_font_point);
        load_int(l, "border_width", config.layout_config.border_width);
        load_int(l, "preedit_highlight_padding_x",
                 config.layout_config.preedit_highlight_padding_x);
        load_int(l, "preedit_highlight_padding_y",
                 config.layout_config.preedit_highlight_padding_y);
        load_int(l, "preedit_confirmed_gap", config.layout_config.preedit_confirmed_gap);
        load_int(l, "preedit_boundary_gap", config.layout_config.preedit_boundary_gap);
        load_int(l, "preedit_highlight_corner", config.layout_config.preedit_highlight_corner);
        load_int(l, "nav_offset_y", config.layout_config.nav_offset_y);
        load_int(l, "preedit_highlight_border_width",
                    config.layout_config.preedit_highlight_border_width);
    }

    if (j.contains("skin") && j["skin"].is_object()) {
        auto& skin = j["skin"];
        load_bool(skin, "custom_colors", config.skin_custom_colors);
        load_string(skin, "pinyin", config.skin_pinyin_color);
        load_string(skin, "focused", config.skin_focused_color);
        load_string(skin, "focused_back", config.skin_focused_back_color);
        load_string(skin, "candidate", config.skin_candidate_color);
        load_string(skin, "background", config.skin_background_color);
        load_bool(skin, "scale_with_font", config.skin_scale_with_font);
    }
    load_string(j, "theme", config.theme);
    if (j.contains("ui") && j["ui"].is_object()) {
        load_string(j["ui"], "language", config.ui_language);
    }


    if (j.contains("ascii_composer") && j["ascii_composer"].is_object()) {
        auto& ac = j["ascii_composer"];
        if (ac.contains("switch_key") && ac["switch_key"].is_object()) {
            for (auto& [key, val] : ac["switch_key"].items()) {
                if (val.is_string()) config.ascii_switch_key[key] = val.get<std::string>();
            }
        }
    }

    if (j.contains("privacy") && j["privacy"].is_object()) {
        load_bool(j["privacy"], "experience_program", config.experience_program);
        load_bool(j["privacy"], "collect_input", config.collect_input);
    }
    if (!config.experience_program) config.collect_input = false;  // needs the first tier
    if (j.contains("update") && j["update"].is_object()) {
        load_bool(j["update"], "notify", config.update_notify);
        load_bool(j["update"], "mirror_enable", config.update_mirror_enable);
        load_string(j["update"], "mirror_url", config.update_mirror_url);
        // Only an https address can be a mirror (update.h's set_mirror drops anything else, and a
        // hand-written value must not stop the settings program from loading the rest).
        if (config.update_mirror_url.compare(0, 8, "https://") != 0) {
            config.update_mirror_url.clear();
        }
    }
    if (j.contains("startup") && j["startup"].is_object()) {
        load_bool(j["startup"], "autostart", config.autostart);
    }
    if (j.contains("pass_through") && j["pass_through"].is_object() &&
        j["pass_through"].contains("programs") && j["pass_through"]["programs"].is_array()) {
        // The exe file name only, lowercased: "C:\Program Files\REAPER\reaper.exe" and "REAPER.exe"
        // both mean the program. Anything that is not a string is skipped.
        config.pass_through_programs.clear();
        for (const auto& entry : j["pass_through"]["programs"]) {
            if (!entry.is_string()) continue;
            std::string name = entry.get<std::string>();
            const std::size_t slash = name.find_last_of("\\/");
            if (slash != std::string::npos) name.erase(0, slash + 1);
            for (char& c : name) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            if (!name.empty()) config.pass_through_programs.push_back(std::move(name));
        }
    }
    config.learning_section_loaded = j.contains("learning") && j["learning"].is_object();
    if (config.learning_section_loaded) {
        auto& learning = j["learning"];
        config.gloss_targets.clear();
        if (learning.contains("gloss_targets") && learning["gloss_targets"].is_object()) {
            for (const auto& [source, target] : learning["gloss_targets"].items()) {
                if (target.is_string()) config.gloss_targets[source] = target.get<std::string>();
            }
        }
        // Configurations written before learning.gloss_targets existed: one target for Chinese,
        // one for English. The table wins where it has the language.
        for (const auto& [source, key] :
             {std::make_pair(std::string("zh"), "chinese_target"),
              std::make_pair(std::string("en"), "english_target")}) {
            if (config.gloss_targets.count(source) != 0) continue;
            std::string legacy;
            load_string(learning, key, legacy);
            if (!legacy.empty()) config.gloss_targets[source] = legacy;
        }
        load_bool(learning, "translator", config.mt_enable);
        load_int(learning, "translator_context_chars", config.mt_context_chars);
        load_int(learning, "translator_idle_seconds", config.mt_idle_seconds);
        load_bool(learning, "digits_type_translation", config.digits_type_translation);
        config.mt_context_chars = (std::max)(0, (std::min)(config.mt_context_chars, 256));
        config.mt_idle_seconds = (std::max)(5, config.mt_idle_seconds);
        if (learning.contains("space_languages") && learning["space_languages"].is_array()) {
            config.translation_space_languages.clear();
            for (const auto& language : learning["space_languages"]) {
                if (language.is_string()) {
                    config.translation_space_languages.push_back(language.get<std::string>());
                }
            }
        }
    }

    if (j.contains("voice") && j["voice"].is_object()) {
        auto& voice = j["voice"];
        load_bool(voice, "enable", config.voice_enable);
        load_string(voice, "model", config.voice_model);
        load_bool(voice, "preview", config.voice_preview);
        load_string(voice, "language", config.voice_language);
        load_bool(voice, "itn", config.voice_itn);
        load_int(voice, "max_seconds", config.voice_max_seconds);
        config.voice_max_seconds = (std::max)(5, (std::min)(config.voice_max_seconds, 300));
        if (config.voice_language != "zh" && config.voice_language != "en" &&
            config.voice_language != "yue") {
            config.voice_language = "auto";
        }
    }

    if (j.contains("translate") && j["translate"].is_object()) {
        auto& translate = j["translate"];
        load_bool(translate, "direct_insert", config.translate_direct_insert);
        load_int(translate, "idle_seconds", config.translate_idle_seconds);
        config.translate_idle_seconds = std::clamp(config.translate_idle_seconds, 0, 3600);
        load_int(translate, "max_selection_chars", config.translate_max_selection_chars);
        config.translate_max_selection_chars =
            std::clamp(config.translate_max_selection_chars, 100, 1000000);
    }

    // Online AI (ai_config.h). Absent (and off) unless the user turned it on.
    if (j.contains("ai") && j["ai"].is_object()) {
        auto& ai = j["ai"];
        load_bool(ai, "enabled", config.ai.enabled);
        load_string(ai, "provider", config.ai.provider);
        load_string(ai, "base_url", config.ai.base_url);
        load_string(ai, "model", config.ai.model);
        load_string(ai, "reasoning_effort", config.ai.reasoning_effort);
        load_bool(ai, "thinking", config.ai.thinking);
        load_int(ai, "timeout_ms", config.ai.timeout_ms);
        config.ai.timeout_ms = std::clamp(config.ai.timeout_ms, 1000, 120000);
        if (ai.contains("keys") && ai["keys"].is_array()) {
            config.ai.keys.clear();
            for (const auto& key : ai["keys"]) {
                if (key.is_string()) config.ai.keys.push_back(key.get<std::string>());
            }
        }
        if (ai.contains("keys_by_provider") && ai["keys_by_provider"].is_object()) {
            config.ai.keys_by_provider.clear();
            for (const auto& [name, list] : ai["keys_by_provider"].items()) {
                if (!list.is_array()) continue;
                for (const auto& key : list) {
                    if (key.is_string()) {
                        config.ai.keys_by_provider[name].push_back(key.get<std::string>());
                    }
                }
            }
        }
        // An older file kept one flat list: that was the selected provider's, so it becomes its.
        if (!config.ai.keys.empty() && config.ai.keys_by_provider.empty()) {
            config.ai.keys_by_provider[config.ai.provider] = config.ai.keys;
        }
        load_string(ai, "voice_polish_action", config.ai.voice_polish_action);
        if (ai.contains("use_for") && ai["use_for"].is_object()) {
            auto& use = ai["use_for"];
            load_bool(use, "translate", config.ai.use_for.translate);
            load_bool(use, "selection", config.ai.use_for.selection);
            load_bool(use, "voice", config.ai.use_for.voice);
        }
        // AI actions on the selected text: the menu key, an action's own key, and the actions the
        // menu leaves out. The menu key lived in shortcuts.ai_action for a while (1.7.28 only):
        // read that too, so a key set then is not lost.
        std::string action_key;
        load_string(ai, "action_key", action_key);
        if (action_key.empty() && j.contains("shortcuts") && j["shortcuts"].is_object()) {
            load_string(j["shortcuts"], "ai_action", action_key);
        }
        if (!action_key.empty()) parse_ai_action_key(action_key, &config.ai.action_key);
        std::string language_key;
        load_string(ai, "language_key", language_key);
        if (!language_key.empty()) parse_ai_action_key(language_key, &config.ai.language_key);
        std::string voice_action_key;
        load_string(ai, "voice_action_key", voice_action_key);
        if (!voice_action_key.empty()) {
            parse_ai_action_key(voice_action_key, &config.ai.voice_action_key);
        }
        std::string enable_key;
        load_string(ai, "enable_key", enable_key);
        if (!enable_key.empty()) parse_ai_action_key(enable_key, &config.ai.enable_key);
        // 联网搜索（只给「提问」用，docs/ai.md）：用哪家（tavily / deepseek）、每家的密钥
        // （DPAPI 加密后的 base64，与 keys_by_provider 同路子）、开关、以及弹出搜索列表的键。
        load_string(ai, "search_provider", config.ai.search_provider);
        if (config.ai.search_provider != "deepseek") config.ai.search_provider = "tavily";
        if (ai.contains("search_keys") && ai["search_keys"].is_object()) {
            for (const auto& [name, value] : ai["search_keys"].items()) {
                if (value.is_string()) config.ai.search_keys[name] = value.get<std::string>();
            }
        }
        // 1.7.65 只支持 Tavily，密钥存在 tavily_key 里：搬进 search_keys。
        std::string tavily_key;
        load_string(ai, "tavily_key", tavily_key);
        if (!tavily_key.empty() && config.ai.search_keys["tavily"].empty()) {
            config.ai.search_keys["tavily"] = tavily_key;
        }
        load_bool(ai, "search_enabled", config.ai.search_enabled);
        std::string search_key;
        load_string(ai, "search_key", search_key);
        if (!search_key.empty()) parse_ai_action_key(search_key, &config.ai.search_key);
        config.ai.action_keys.clear();
        if (ai.contains("action_keys") && ai["action_keys"].is_object()) {
            for (const auto& [id, value] : ai["action_keys"].items()) {
                if (value.is_string()) config.ai.action_keys[id] = value.get<std::string>();
            }
        }
        config.ai.action_disabled.clear();
        if (ai.contains("action_disabled") && ai["action_disabled"].is_object()) {
            for (const auto& [id, value] : ai["action_disabled"].items()) {
                if (value.is_boolean()) config.ai.action_disabled[id] = value.get<bool>();
            }
        }
        load_string(ai, "translate_language", config.ai.translate_language);

        // A tapped modifier can only mean one thing, and when the user makes one an AI key — the
        // menu key, an action's own key, or the language key — that is the meaning it gets. The
        // switch-key table (ascii_composer.switch_key) would otherwise flip the input mode on the
        // very same tap, which is how "the right Shift switches Chinese/English instead of opening
        // the action menu" happened: both were bound to a tap of it, and the mode switch ran first
        // (docs/ai.md). The tap is watched for the AI key by the text service
        // (TextService::_watch_ai_action_tap), which is the one that must win.
        std::vector<std::string> switch_slots;
        const auto note_tap_shortcut = [&switch_slots](const KeyboardShortcut& shortcut) {
            if (!shortcut.enabled() || shortcut.modifiers != 0) return;  // a chord is not a tap
            // The key codes are spelled out: this file does not include the Windows headers (the
            // ones above are written the same way).
            switch (shortcut.virtual_key) {
            case 0xA0: switch_slots.push_back("Shift_L"); break;    // VK_LSHIFT
            case 0xA1: switch_slots.push_back("Shift_R"); break;    // VK_RSHIFT
            case 0xA2: switch_slots.push_back("Control_L"); break;  // VK_LCONTROL
            case 0xA3: switch_slots.push_back("Control_R"); break;  // VK_RCONTROL
            case 0x10:  // VK_SHIFT, either side
                switch_slots.push_back("Shift_L");
                switch_slots.push_back("Shift_R");
                break;
            case 0x11:  // VK_CONTROL, either side
                switch_slots.push_back("Control_L");
                switch_slots.push_back("Control_R");
                break;
            default: break;
            }
        };
        const auto note_tap_name = [&switch_slots](const std::string& name) {
            if (name == "RShift") switch_slots.push_back("Shift_R");
            else if (name == "LShift") switch_slots.push_back("Shift_L");
            else if (name == "Shift") { switch_slots.push_back("Shift_L"); switch_slots.push_back("Shift_R"); }
            else if (name == "RCtrl") switch_slots.push_back("Control_R");
            else if (name == "LCtrl") switch_slots.push_back("Control_L");
            else if (name == "Ctrl") { switch_slots.push_back("Control_L"); switch_slots.push_back("Control_R"); }
        };
        note_tap_shortcut(config.ai.action_key);
        note_tap_shortcut(config.ai.language_key);
        note_tap_shortcut(config.ai.voice_action_key);
        note_tap_shortcut(config.ai.enable_key);
        note_tap_shortcut(config.ai.search_key);
        for (const auto& [id, text] : config.ai.action_keys) note_tap_name(text);
        for (const std::string& slot : switch_slots) config.ascii_switch_key[slot] = "noop";
    }

    bool switch_keys_loaded = true;
    if (j.contains("shortcuts") && j["shortcuts"].is_object()) {
        auto& shortcuts = j["shortcuts"];
        load_keyboard_shortcut(shortcuts, "activate_ime", config.activate_ime_shortcut,
                               is_valid_activate_ime_shortcut);
        // Not a switch key: read on its own, it is neither deduplicated nor reset with them.
        load_keyboard_shortcut(shortcuts, "translate_selection",
                               config.translate_selection_shortcut, is_valid_translate_shortcut);
        load_page_key(shortcuts, "page_up", "-,[", config.page_up_key);
        load_page_key(shortcuts, "page_down", "=.]", config.page_down_key);
        for (const auto& [key, value] :
             {std::pair{"english_style", &config.english_style_shortcut},
              std::pair{"ascii_toggle", &config.ascii_toggle_shortcut},
              std::pair{"punct_toggle", &config.punct_toggle_shortcut},
              std::pair{"shape_toggle", &config.shape_toggle_shortcut},
              std::pair{"voice_input", &config.voice_input_shortcut}}) {
            if (!load_keyboard_shortcut(shortcuts, key, *value, is_valid_input_mode_shortcut)) {
                switch_keys_loaded = false;
            }
        }
    }
    // A broken or conflicting set of switch keys (edited by hand) falls back to the defaults.
    if (!switch_keys_loaded || !switch_keys_valid(config)) {
        CXXIME_LOG(L"Config: invalid or conflicting switch keys, using the defaults");
        reset_switch_keys(config);
    }
}

template <typename Json>
static bool apply_color_schemes(Config& config, Json& schemes) {
    if (!schemes.is_object() || schemes.empty()) return false;

    std::unordered_map<std::string, Config::SchemeColors> parsed_schemes;
    std::vector<std::string> parsed_order;

    for (auto& [name, sc] : schemes.items()) {
        if (!sc.is_object()) return false;
        Config::SchemeColors c;
        load_string(sc, "name", c.name);
        load_int(sc, "back_color", c.back_color);
        load_int(sc, "border_color", c.border_color);
        load_int(sc, "text_color", c.text_color);
        load_int(sc, "candidate_text_color", c.candidate_text_color);
        load_int(sc, "label_text_color", c.label_text_color);
        load_int(sc, "hilited_text_color", c.hilited_text_color);
        load_int(sc, "hilited_back_color", c.hilited_back_color);
        load_int(sc, "hilited_candidate_text_color", c.hilited_candidate_text_color);
        load_int(sc, "hilited_candidate_back_color", c.hilited_candidate_back_color);
        load_int(sc, "preedit_cursor_color", c.preedit_cursor_color);
        load_int(sc, "comment_text_color", c.comment_text_color);
        load_int(sc, "prevpage_color", c.prevpage_color);
        load_int(sc, "nextpage_color", c.nextpage_color);
        load_int(sc, "preedit_active_back_color", c.preedit_active_back_color);
        load_int(sc, "preedit_active_border_color", c.preedit_active_border_color);
        // Weasel-style fallback chain (resolved at load time, not render time)
        if (c.text_color == -1) c.text_color = 0xff000000; // black
        if (c.back_color == -1) c.back_color = 0xffffffff; // white
        if (c.candidate_text_color == -1) c.candidate_text_color = c.text_color;
        if (c.border_color == -1) c.border_color = c.text_color;
        if (c.hilited_text_color == -1) c.hilited_text_color = c.text_color;
        if (c.hilited_back_color == -1) c.hilited_back_color = c.back_color;
        if (c.hilited_candidate_text_color == -1)
            c.hilited_candidate_text_color = c.hilited_text_color;
        if (c.hilited_candidate_back_color == -1)
            c.hilited_candidate_back_color = c.hilited_back_color;
        if (c.label_text_color == -1) c.label_text_color = c.text_color;
        if (c.comment_text_color == -1)
            c.comment_text_color = muted_text_color(c.candidate_text_color, c.back_color);
        if (c.preedit_cursor_color == -1)
            c.preedit_cursor_color = default_preedit_cursor_color(c);
        if (c.prevpage_color == -1) c.prevpage_color = c.text_color;
        if (c.nextpage_color == -1) c.nextpage_color = c.text_color;
        const bool dark = relative_luminance(c.back_color) < 0.5;
        if (c.preedit_active_back_color == -1) {
            c.preedit_active_back_color = default_preedit_active_back_color(c, dark);
        }
        if (c.preedit_active_border_color == -1) {
            c.preedit_active_border_color = blend_color(
                c.back_color, c.hilited_candidate_back_color, dark ? 0.40 : 0.30);
        }
        parsed_schemes[name] = c;
        parsed_order.push_back(name);
    }
    config.preset_color_schemes = std::move(parsed_schemes);
    config.preset_color_scheme_order = std::move(parsed_order);
    return true;
}

bool Config::load(const std::string& path) {
    if (path.empty()) return true;

    std::ifstream file(path);
    if (!file.is_open()) return false;

    try {
        nlohmann::json j = nlohmann::json::parse(file);
        apply_config_json(*this, j);
    } catch (const nlohmann::json::exception&) {
        return false;
    }

    cxxime::load_diagnostics_config(path, &diagnostics);
    return true;
}

bool Config::load_user(const std::string& path) {
    const DiagnosticsConfig package_diagnostics = diagnostics;
    const std::string package_layout = layout;
    if (!load(path)) {
        return false;
    }
    const DiagnosticTraceMode user_trace_mode = diagnostics.trace_mode;
    diagnostics = package_diagnostics;
    diagnostics.trace_mode = user_trace_mode;
    if (!learning_section_loaded) layout = package_layout;  // written before the setting existed
    return true;
}

bool Config::load_json(const std::string& json_text) {
    if (json_text.empty()) {
        return false;
    }

    try {
        nlohmann::json j = nlohmann::json::parse(json_text);
        if (!j.is_object()) {
            return false;
        }
        apply_config_json(*this, j);
    } catch (const nlohmann::json::exception&) {
        return false;
    }

    cxxime::load_diagnostics_config_json(json_text, &diagnostics);
    return true;
}

bool Config::load_user_json(const std::string& json_text) {
    const DiagnosticsConfig package_diagnostics = diagnostics;
    const std::string package_layout = layout;
    if (!load_json(json_text)) {
        return false;
    }
    const DiagnosticTraceMode user_trace_mode = diagnostics.trace_mode;
    diagnostics = package_diagnostics;
    diagnostics.trace_mode = user_trace_mode;
    if (!learning_section_loaded) layout = package_layout;  // written before the setting existed
    return true;
}

bool Config::load_runtime_json(const std::string& json_text) {
    if (json_text.empty()) {
        return false;
    }

    try {
        nlohmann::json j = nlohmann::json::parse(json_text);
        if (!j.is_object()) {
            return false;
        }
        apply_config_json(*this, j);
        if (!j.contains("resolved_color_schemes") ||
            !apply_color_schemes(*this, j["resolved_color_schemes"]) ||
            preset_color_schemes.find(theme) == preset_color_schemes.end()) {
            return false;
        }
    } catch (const nlohmann::json::exception&) {
        return false;
    }

    cxxime::load_diagnostics_config_json(json_text, &diagnostics);
    return true;
}

bool Config::load_themes(const std::string& path) {
    std::ifstream file(path);
    if (!file.is_open()) return false;
    try {
        nlohmann::ordered_json j = nlohmann::ordered_json::parse(file);
        if (!j.contains("preset_color_schemes") ||
            !apply_color_schemes(*this, j["preset_color_schemes"])) {
            return false;
        }
        if (preset_color_schemes.find(theme) == preset_color_schemes.end()) {
            theme = preset_color_scheme_order.front();
        }
    } catch (const nlohmann::json::exception&) {
        return false;
    }
    return true;
}

static nlohmann::json build_config_json(const Config& config, bool include_diagnostics) {
    nlohmann::json j;
    j["schema"]["name"] = "知语输入法";
    j["schema"]["version"] = "1.1";  // 1.1: laya.rank_prior_weight no longer 0.4 by default
    j["schema"]["description"] = "Zhiyu IME default configuration";

    j["engine"]["page_size"] = config.page_size;
    j["engine"]["input_style"] = input_style_name(config.input_mode, config.pinyin_style);
    j["engine"]["pinyin_scheme"] = normalize_pinyin_scheme_id(config.pinyin_scheme);
    j["engine"]["wubi_auto_commit"] = config.wubi_auto_commit;
    j["engine"]["wubi_commit_first_on_fifth_key"] =
        config.wubi_commit_first_on_fifth_key;
    j["engine"]["wubi_restart_on_fifth_after_miss"] =
        config.wubi_restart_on_fifth_after_miss;
    j["engine"]["wubi_code_hint"] = config.wubi_code_hint;
    j["engine"]["candidate_learning"] = config.candidate_learning;
    j["engine"]["shuangpin_scheme"] = resolve_shuangpin_scheme(config.shuangpin_scheme).id;
    j["engine"]["fuzzy_pinyin"] = config.fuzzy_pinyin;
    nlohmann::json groups = nlohmann::json::array();
    for (const auto& [bit, name] : kFuzzyGroupNames) {
        if (config.fuzzy_groups & bit) {
            groups.push_back(name);
        }
    }
    j["engine"]["fuzzy_groups"] = groups;
    j["engine"]["max_pinyin_length"] = kMaxInputCodeLength;

    j["initial_state"]["full_shape"] = config.initial_full_shape;
    j["initial_state"]["chinese_punct"] = config.initial_chinese_punct;
    j["initial_state"]["language"] = config.initial_language;

    j["laya"]["enable"] = config.laya.enable;
    j["laya"]["model_dir"] = config.laya.model_dir;
    j["laya"]["onnx"] = config.laya.onnx;
    j["laya"]["min_candidates"] = config.laya.min_candidates;
    j["laya"]["exact_pinyin_first"] = config.laya.exact_pinyin_first;
    j["laya"]["max_candidates"] = config.laya.max_candidates;
    j["laya"]["rank_prior_weight"] = config.laya.rank_prior_weight;
    j["laya"]["english_rank_prior_weight"] = config.laya.english_rank_prior_weight;
    j["laya"]["sentence_score_weight"] = config.laya.sentence_score_weight;
    j["laya"]["sentence_min_chars"] = config.laya.sentence_min_chars;
    j["laya"]["context_chars"] = config.laya.context_chars;
    j["laya"]["context_memory_seconds"] = config.laya.context_memory_seconds;
    j["laya"]["threads"] = config.laya.threads;
    j["laya"]["cache"] = config.laya.cache;
    j["laya"]["context_cache"] = config.laya.context_cache;
    j["laya"]["next_words"] = config.laya.next_words;
    j["laya"]["next_min_probability"] = config.laya.next_min_probability;
    j["laya"]["next_ngram_weight"] = config.laya.next_ngram_weight;
    j["laya"]["next_ngram_pool"] = config.laya.next_ngram_pool;
    j["laya"]["next_beam"] = config.laya.next_beam;
    j["laya"]["english"] = config.laya.english;
    j["laya"]["english_context_chars"] = config.laya.english_context_chars;
    j["laya"]["continuation"] = config.laya.continuation;
    j["laya"]["continuation_weight"] = config.laya.continuation_weight;
    j["laya"]["continuation_min_syllables"] = config.laya.continuation_min_syllables;
    j["laya"]["continuation_paths"] = config.laya.continuation_paths;
    j["laya"]["continuation_delay_ms"] = config.laya.continuation_delay_ms;
    j["laya"]["continuation_rerank"] = config.laya.continuation_rerank;
    j["laya"]["decoder_beam"] = config.laya.decoder_beam;
    j["laya"]["decoder_weight"] = config.laya.decoder_weight;
    j["laya"]["decoder_cache"] = config.laya.decoder_cache;
    j["laya"]["ngram"] = config.laya.ngram;
    j["laya"]["ngram_weight"] = config.laya.ngram_weight;
    j["laya"]["ngram_without_context"] = config.laya.ngram_without_context;
    j["laya"]["model_sentences"] = config.laya.model_sentences;
    j["laya"]["model_sentence_ngram_weight"] = config.laya.model_sentence_ngram_weight;
    j["laya"]["model_sentence_margin"] = config.laya.model_sentence_margin;
    j["laya"]["english_freq_weight"] = config.laya.english_freq_weight;
    j["laya"]["english_correction_weight"] = config.laya.english_correction_weight;

    j["english"]["mixed_in_chinese"] = config.english.mixed_in_chinese;
    j["english"]["min_input"] = config.english.min_input;
    j["english"]["position_in_pinyin"] = config.english.position_in_pinyin;
    j["english"]["completion_in_ascii"] = config.english.completion_in_ascii;
    j["english"]["word_mode"] = config.english.word_mode;
    j["english"]["min_score"] = config.english.min_score;
    j["english"]["correction"] = config.english.correction;
    j["english"]["correction_count"] = config.english.correction_count;

    j["style"]["font_face"] = config.font_name;
    j["style"]["font_point"] = config.font_size;
    j["style"]["layout"] = config.layout;
    j["style"]["render_backend"] = config.render_backend;
    j["style"]["inline_preedit"] = config.inline_preedit;
    j["style"]["preedit_type"] = config.preedit_type;
    j["style"]["show_status"] = config.show_status;

    j["layout"]["min_width"] = config.layout_config.min_width;
    j["layout"]["max_width"] = config.layout_config.max_width;
    j["layout"]["max_height"] = config.layout_config.max_height;
    j["layout"]["margin_x"] = config.layout_config.margin_x;
    j["layout"]["margin_y"] = config.layout_config.margin_y;
    j["layout"]["spacing"] = config.layout_config.spacing;
    j["layout"]["candidate_spacing"] = config.layout_config.candidate_spacing;
    j["layout"]["row_spacing"] = config.layout_config.row_spacing;
    j["layout"]["hilite_spacing"] = config.layout_config.hilite_spacing;
    j["layout"]["hilite_padding_x"] = config.layout_config.hilite_padding_x;
    j["layout"]["hilite_padding_y"] = config.layout_config.hilite_padding_y;
    j["layout"]["round_corner"] = config.layout_config.round_corner;
    j["layout"]["round_corner_ex"] = config.layout_config.round_corner_ex;
    j["layout"]["label_font_point"] = config.layout_config.label_font_point;
    j["layout"]["border_width"] = config.layout_config.border_width;
    j["layout"]["preedit_highlight_padding_x"] =
        config.layout_config.preedit_highlight_padding_x;
    j["layout"]["preedit_highlight_padding_y"] =
        config.layout_config.preedit_highlight_padding_y;
    j["layout"]["preedit_confirmed_gap"] = config.layout_config.preedit_confirmed_gap;
    j["layout"]["preedit_boundary_gap"] = config.layout_config.preedit_boundary_gap;
    j["layout"]["preedit_highlight_corner"] = config.layout_config.preedit_highlight_corner;
    j["layout"]["nav_offset_y"] = config.layout_config.nav_offset_y;
    j["layout"]["preedit_highlight_border_width"] =
        config.layout_config.preedit_highlight_border_width;

    j["skin"]["custom_colors"] = config.skin_custom_colors;
    j["skin"]["pinyin"] = config.skin_pinyin_color;
    j["skin"]["focused"] = config.skin_focused_color;
    j["skin"]["focused_back"] = config.skin_focused_back_color;
    j["skin"]["candidate"] = config.skin_candidate_color;
    j["skin"]["background"] = config.skin_background_color;
    j["skin"]["scale_with_font"] = config.skin_scale_with_font;
    j["theme"] = config.theme;
    j["ui"]["language"] = config.ui_language;


    if (include_diagnostics) {
        j["diagnostics"]["trace_mode"] = diagnostic_trace_mode_name(config.diagnostics.trace_mode);
        j["diagnostics"]["log_max_size"] = config.diagnostics.log_max_size;
        j["diagnostics"]["log_max_files"] = config.diagnostics.log_max_files;
        j["diagnostics"]["normal_sample_rate"] = config.diagnostics.normal_sample_rate;
        j["diagnostics"]["truncated_sample_rate"] = config.diagnostics.truncated_sample_rate;
        j["diagnostics"]["slow_query_us"] = config.diagnostics.slow_query_us;
        j["diagnostics"]["cache_miss_slow_us"] = config.diagnostics.cache_miss_slow_us;
        j["diagnostics"]["slow_ipc_us"] = config.diagnostics.slow_ipc_us;
        j["diagnostics"]["slow_window_us"] = config.diagnostics.slow_window_us;
        j["diagnostics"]["slow_total_us"] = config.diagnostics.slow_total_us;
    }

    nlohmann::json ac;
    nlohmann::json sk;
    for (const auto& [k, v] : config.ascii_switch_key)
        sk[k] = v;
    ac["switch_key"] = sk;
    j["ascii_composer"] = ac;

    j["shortcuts"]["activate_ime"] = keyboard_shortcut_string(config.activate_ime_shortcut);
    j["shortcuts"]["english_style"] = keyboard_shortcut_string(config.english_style_shortcut);
    j["shortcuts"]["ascii_toggle"] = keyboard_shortcut_string(config.ascii_toggle_shortcut);
    j["shortcuts"]["punct_toggle"] = keyboard_shortcut_string(config.punct_toggle_shortcut);
    j["shortcuts"]["shape_toggle"] = keyboard_shortcut_string(config.shape_toggle_shortcut);
    j["shortcuts"]["voice_input"] = keyboard_shortcut_string(config.voice_input_shortcut);
    j["shortcuts"]["translate_selection"] =
        keyboard_shortcut_string(config.translate_selection_shortcut);
    j["shortcuts"]["page_up"] = std::string(config.page_up_key ? 1 : 0, config.page_up_key);
    j["shortcuts"]["page_down"] = std::string(config.page_down_key ? 1 : 0, config.page_down_key);
    j["privacy"]["experience_program"] = config.experience_program;
    j["privacy"]["collect_input"] = config.collect_input && config.experience_program;
    j["update"]["notify"] = config.update_notify;
    j["update"]["mirror_enable"] = config.update_mirror_enable;
    j["update"]["mirror_url"] = config.update_mirror_url;
    for (const std::string& program : config.pass_through_programs) {
        j["pass_through"]["programs"].push_back(program);
    }
    j["startup"]["autostart"] = config.autostart;
    j["learning"]["gloss_targets"] = nlohmann::json::object();
    for (const auto& [source, target] : config.gloss_targets) {
        if (!target.empty()) j["learning"]["gloss_targets"][source] = target;
    }
    // Read by builds from before learning.gloss_targets existed.
    j["learning"]["chinese_target"] = config.gloss_target("zh");
    j["learning"]["english_target"] = config.gloss_target("en");
    j["learning"]["translator"] = config.mt_enable;
    j["learning"]["translator_context_chars"] = config.mt_context_chars;
    j["learning"]["translator_idle_seconds"] = config.mt_idle_seconds;
    j["learning"]["space_languages"] = config.translation_space_languages;
    j["learning"]["digits_type_translation"] = config.digits_type_translation;
    j["voice"]["enable"] = config.voice_enable;
    j["voice"]["model"] = config.voice_model;
    j["voice"]["preview"] = config.voice_preview;
    j["voice"]["language"] = config.voice_language;
    j["voice"]["itn"] = config.voice_itn;
    j["voice"]["max_seconds"] = config.voice_max_seconds;
    j["translate"]["direct_insert"] = config.translate_direct_insert;
    j["translate"]["idle_seconds"] = config.translate_idle_seconds;
    j["translate"]["max_selection_chars"] = config.translate_max_selection_chars;
    j["ai"]["enabled"] = config.ai.enabled;
    j["ai"]["provider"] = config.ai.provider;
    j["ai"]["base_url"] = config.ai.base_url;
    j["ai"]["model"] = config.ai.model;
    j["ai"]["reasoning_effort"] = config.ai.reasoning_effort;
    j["ai"]["thinking"] = config.ai.thinking;
    j["ai"]["timeout_ms"] = config.ai.timeout_ms;
    j["ai"]["keys"] = config.ai.keys;
    j["ai"]["keys_by_provider"] = config.ai.keys_by_provider;
    j["ai"]["use_for"]["translate"] = config.ai.use_for.translate;
    j["ai"]["use_for"]["selection"] = config.ai.use_for.selection;
    j["ai"]["use_for"]["voice"] = config.ai.use_for.voice;
    j["ai"]["action_key"] = ai_action_key_string(config.ai.action_key);
    j["ai"]["language_key"] = ai_action_key_string(config.ai.language_key);
    j["ai"]["voice_action_key"] = ai_action_key_string(config.ai.voice_action_key);
    j["ai"]["enable_key"] = ai_action_key_string(config.ai.enable_key);
    j["ai"]["search_provider"] = config.ai.search_provider;
    j["ai"]["search_keys"] = config.ai.search_keys;
    j["ai"]["search_enabled"] = config.ai.search_enabled;
    j["ai"]["search_key"] = ai_action_key_string(config.ai.search_key);
    j["ai"]["action_keys"] = config.ai.action_keys;
    j["ai"]["action_disabled"] = config.ai.action_disabled;
    j["ai"]["translate_language"] = config.ai.translate_language;
    j["ai"]["voice_polish_action"] = config.ai.voice_polish_action;

    return j;
}

std::string Config::to_user_json() const {
    nlohmann::json j = build_config_json(*this, false);
    j["diagnostics"]["trace_mode"] = diagnostic_trace_mode_name(diagnostics.trace_mode);
    return j.dump(4);
}

std::string Config::to_runtime_json() const {
    nlohmann::json j = build_config_json(*this, true);
    j["resolved_color_schemes"] = nlohmann::json::object();
    for (const auto& [name, colors] : preset_color_schemes) {
        auto& scheme = j["resolved_color_schemes"][name];
        scheme["text_color"] = colors.text_color;
        scheme["back_color"] = colors.back_color;
        scheme["border_color"] = colors.border_color;
        scheme["candidate_text_color"] = colors.candidate_text_color;
        scheme["label_text_color"] = colors.label_text_color;
        scheme["hilited_text_color"] = colors.hilited_text_color;
        scheme["hilited_back_color"] = colors.hilited_back_color;
        scheme["hilited_candidate_text_color"] = colors.hilited_candidate_text_color;
        scheme["hilited_candidate_back_color"] = colors.hilited_candidate_back_color;
        scheme["preedit_cursor_color"] = colors.preedit_cursor_color;
        scheme["comment_text_color"] = colors.comment_text_color;
        scheme["prevpage_color"] = colors.prevpage_color;
        scheme["nextpage_color"] = colors.nextpage_color;
        scheme["preedit_active_back_color"] = colors.preedit_active_back_color;
        scheme["preedit_active_border_color"] = colors.preedit_active_border_color;
    }
    return j.dump(4);
}

} // namespace cxxime
