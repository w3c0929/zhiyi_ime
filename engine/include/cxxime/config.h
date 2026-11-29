// Copyright (c) 2026 CxxIME Contributors. Apache License 2.0.

#ifndef CXXIME_CONFIG_H_
#define CXXIME_CONFIG_H_

#include <map>
#include <string>
#include <unordered_map>
#include <vector>

#include <cxxime/ai_config.h>
#include <cxxime/diagnostics_config.h>
#include <cxxime/ipc_protocol.h>
#include <cxxime/keyboard_shortcut.h>

namespace cxxime {

struct LayoutConfig {
    int min_width = 160;
    int max_width = 0;
    int max_height = 0;
    int margin_x = 12;
    int margin_y = 6;          // top/bottom inset: Sogou-like, tight above the preedit row
    int spacing = 8;           // preedit to candidates gap
    int candidate_spacing = 8; // between candidate cells
    int row_spacing = 4;       // between candidate rows (vertical layout)
    int hilite_spacing = 4;    // inner gap: label↔text
    int hilite_padding_x = 4;  // highlight rect horizontal padding (InflateRect)
    int hilite_padding_y = 2;  // highlight rect vertical padding (InflateRect)
    int round_corner = 4;      // highlight rect corner radius
    int round_corner_ex = 4;   // window corner radius
    int border_width = 1;      // window border
    int label_font_point = 0;  // preedit font size, 0 = derive from font_point
    int preedit_highlight_padding_x = 4;    // focused input horizontal padding
    int preedit_highlight_padding_y = 2;    // focused input vertical padding
    int preedit_confirmed_gap = 6;          // confirmed text to active input
    int preedit_boundary_gap = 1;           // focused input to following syllable mark
    int preedit_highlight_corner = 3;       // focused input corner radius
    int preedit_highlight_border_width = 1; // focused input border
    // 翻页箭头与 ☰ 的竖直微调（dip，负数往上）：它们按候选文字行框居中，中文字形视觉
    // 中心略高于行框中心时用这个挪一两个像素。
    int nav_offset_y = 0;
};

// engine.input_style: the Chinese input style, Wubi (input_mode 1) or a pinyin style.
inline const char* input_style_name(int input_mode, PinyinStyle style) {
    return input_mode == 1                    ? "wubi"
           : style == PinyinStyle::kInitials  ? "initials"
           : style == PinyinStyle::kShuangpin ? "shuangpin"
                                              : "full";
}

struct Config {
    bool load(const std::string& path);
    bool load_user(const std::string& path);
    bool load_json(const std::string& json_text);
    bool load_user_json(const std::string& json_text);
    bool load_runtime_json(const std::string& json_text);
    bool load_themes(const std::string& path);  // load themes.json separately
    std::string to_user_json() const;
    std::string to_runtime_json() const;

    // engine
    // Candidates per page (settings: 3-10). Laya compares the first 2 * page_size candidates.
    int page_size = 7;
    // engine.input_style (full | initials | wubi | shuangpin) is read into these two: Chinese
    // input 0=pinyin, 1=wubi, and the pinyin style. The style key cycles full pinyin, initials,
    // Wubi and shuangpin. Older configs: engine.input_mode and engine.pinyin_initials.
    int input_mode = 0;
    PinyinStyle pinyin_style = PinyinStyle::kFull;
    // The base spelling table: full pinyin (a shuangpin id here is read as shuangpin_scheme).
    std::string pinyin_scheme = "full_pinyin";
    // engine.shuangpin_scheme: microsoft_shuangpin | xiaohe_shuangpin | ziranma_shuangpin |
    // sogou_shuangpin | abc_shuangpin.
    std::string shuangpin_scheme = "xiaohe_shuangpin";
    bool wubi_auto_commit = true;  // Auto-commit the only candidate at four codes.
    bool wubi_commit_first_on_fifth_key = true;  // Commit the first choice before code 5.
    bool wubi_restart_on_fifth_after_miss = true;
    bool wubi_code_hint = false;  // Show the shortest remaining Wubi code in candidates.
    bool candidate_learning = true;   // self-learning: picked candidates move up
    // User experience improvement program, two opt-in tiers (experience_log.h,
    // docs/privacy.md): privacy.experience_program logs versions, settings and health;
    // privacy.collect_input (needs the first) also logs usage statistics and the input itself.
    bool experience_program = false;
    bool collect_input = false;
    // update.notify: the settings program checks GitHub for a new version when it opens and
    // offers to install it (settings/update_page; the Update page can always check by hand).
    bool update_notify = true;
    // update.mirror_enable / update.mirror_url (设置 > 常规 > 镜像下载): send the GitHub requests
    // — the update check, the installer, the language packs, the translation and voice models —
    // through a mirror, a proxy serving the same files (update.h's set_mirror). Only the address
    // decides where the bytes come from; the manifests and their signatures are the release's own,
    // so a mirror cannot pass off other files. https only; empty = no mirror.
    bool update_mirror_enable = false;
    std::string update_mirror_url;
    // pass_through.programs (设置 > 常规 > 不接管按键的程序): the programs whose keys the input
    // method leaves entirely alone — nothing is composed, no candidate window opens, no key is
    // taken (DAWs, games and the like, where a single letter is a shortcut). The exe file name,
    // lowercased ("reaper.exe"); empty = every program is served as usual.
    std::vector<std::string> pass_through_programs;
    // startup.autostart: zhiyu-server starts when the user signs in (the installer's Run entry
    // passes --autostart and the server exits at once when this is off); otherwise the input
    // method starts it the first time it is switched to.
    bool autostart = true;
    // Learning mode (docs/learning-mode.md): the language each source language is translated
    // into, keyed by its code ("zh" en ja ko fr de es ru, glossary_languages()); a language that
    // is missing or empty is off. The same table tells the selection translation (Ctrl+C+C) what
    // to translate a selection into. JSON: learning.gloss_targets — learning.chinese_target and
    // learning.english_target (the two keys of older builds) are still read, and still written,
    // so a build from before this table existed keeps working.
    std::map<std::string, std::string> gloss_targets;

    // What `source` is translated into; "" when it is off.
    std::string gloss_target(const std::string& source) const {
        const auto found = gloss_targets.find(source);
        return found == gloss_targets.end() ? std::string() : found->second;
    }
    // Whether the selection translation has anywhere to go.
    bool any_gloss_target() const {
        for (const auto& entry : gloss_targets) {
            if (!entry.second.empty()) return true;
        }
        return false;
    }
    // Whether candidate translations are on. Only Chinese and English candidates exist, so the
    // other languages (selection translation only) do not count here.
    bool candidate_gloss_enabled() const {
        return !gloss_target("zh").empty() || !gloss_target("en").empty();
    }
    // learning.space_languages: Ctrl+1..9 types a translation into these languages with a space
    // before it after a word (a letter or digit that is not Chinese or Japanese).
    std::vector<std::string> translation_space_languages = {"en", "ko", "fr", "de", "es", "ru"};
    // learning.digits_type_translation: 1..9 type the translation and Ctrl+1..9 the candidate
    // itself (Ctrl+1..9 type the translation by default).
    bool digits_type_translation = false;
    // Offline translation (docs/learning-mode.md): candidates the language pack has no
    // translation for are translated by a downloaded model (Hy-MT2), on the processor.
    bool mt_enable = false;        // learning.translator
    int mt_context_chars = 32;     // learning.translator_context_chars: text before the caret
    int mt_idle_seconds = 60;      // learning.translator_idle_seconds: unloaded after this
    // Voice input (docs/voice-input.md): the server records while the voice key is on and turns
    // the speech into text with the downloaded model (voice_recognizer.h, voice_files.h).
    bool voice_enable = false;            // voice.enable
    // voice.model: the recognition model, one of the local models the voice release offers
    // (voice_files.h, docs/voice-input.md), all on the processor: "sensevoice-local" (default,
    // ONNX Runtime), "funasr-nano-local" or "qwen3-asr-local" (sherpa-onnx).
    std::string voice_model = "sensevoice-local";
    // voice.preview: while speaking, the recording so far is recognized again now and then and
    // shown on the voice bar (the final text still comes from the whole recording).
    bool voice_preview = true;
    std::string voice_language = "auto";  // voice.language: auto, zh, en or yue
    bool voice_itn = true;                // voice.itn: numbers and dates as digits ("3点")
    int voice_max_seconds = 60;           // voice.max_seconds: recording stops by itself after this
    // A "learning" section was read. User configs written before it hold style.layout
    // "horizontal" without the user having chosen it (there was no setting), so load_user keeps
    // the default (vertical) for them.
    bool learning_section_loaded = false;
    // Fuzzy pinyin: master switch and the enabled pairs (FuzzyGroup bits, spellings_index.h).
    bool fuzzy_pinyin = false;
    uint8_t fuzzy_groups = 0x7F;

    // Initial state for each newly created input session.
    bool initial_full_shape = false;
    bool initial_chinese_punct = true;
    // Settings > Keys > 默认输入法: the language a newly opened program starts in — "chinese",
    // "english", or "auto" (the language that program was left in last time, remembered on this
    // computer: docs/settings-guide.md). A session keeps the language it is switched to for as long
    // as the program lives, so this is what a program *starts* with, never what it is forced to.
    std::string initial_language = "chinese";

    // style
    std::string font_name = "Microsoft YaHei UI";
    int font_size = 14;
    std::string layout = "vertical";  // vertical | horizontal (no translations)
    std::string render_backend = "d2d";  // gdi | d2d
    // What is typed is shown in the document, underlined (pinyin with syllable boundaries,
    // the English word being typed). Always on, not a setting: the popup-only mode left a
    // placeholder character in the document.
    bool inline_preedit = true;
    std::string preedit_type = "composition";
    // Show the current state (Chinese/full/shape/punctuation) at the top-right of the
    // candidate window's preedit row (settings > 常规 > 外观 > 状态显示). Off by default.
    bool show_status = false;

    // theme
    std::string theme = "moon_light";  // "moon_light" (light) or "moon_dark" (dark)
    // skin: the candidate window's own colours and size (settings > 常规 > 皮肤). The colours are
    // "#RRGGBB"; an empty one keeps the theme's (themes.json). custom_colors off = the theme alone.
    bool skin_custom_colors = false;
    std::string skin_pinyin_color;     // the preedit (what is being typed)
    std::string skin_focused_color;    // the focused candidate's text
    std::string skin_focused_back_color;  // the focused candidate's background (the chip)
    std::string skin_candidate_color;  // every other candidate
    std::string skin_background_color; // the card
    // Scale the paddings and spacing with the font size (style.font_point / 14), so a bigger字
    // does not crowd the card.
    bool skin_scale_with_font = false;
    // Settings UI language: "auto" (follow Windows) or a data/ui.<code>.json code.
    std::string ui_language = "auto";

    // layout (spacing and sizing)
    LayoutConfig layout_config;

    // ascii_composer
    std::unordered_map<std::string, std::string> ascii_switch_key;

    // shortcuts
    KeyboardShortcut activate_ime_shortcut;
    // Switches English mode between word completion and letter-by-letter input.
    KeyboardShortcut english_style_shortcut = {kKeyModifierControl, 0x20 /* VK_SPACE */};
    // Chinese/English switch by a key combination (shortcuts.ascii_toggle, e.g. Ctrl+Shift+E),
    // instead of or next to tapping a modifier alone (ascii_composer.switch_key).
    KeyboardShortcut ascii_toggle_shortcut;
    // Chinese/English punctuation (shortcuts.punct_toggle) and full/half width
    // (shortcuts.shape_toggle).
    KeyboardShortcut punct_toggle_shortcut = {kKeyModifierControl, 0xBE /* VK_OEM_PERIOD */};
    KeyboardShortcut shape_toggle_shortcut = {kKeyModifierShift, 0x20 /* VK_SPACE */};
    // Voice input (shortcuts.voice_input, or a tapped Shift / Ctrl bound to "toggle_voice" in
    // ascii_composer.switch_key): starts recording, and stops it. None by default.
    KeyboardShortcut voice_input_shortcut;
    // Selection translation: this key (Ctrl+C by default, pressed twice) translates the text
    // selected in the input box with the offline model. It is not a switch key: the first press
    // goes to the application (Ctrl+C copies), only the second one is ours.
    KeyboardShortcut translate_selection_shortcut = {kKeyModifierControl, 'C' /* VK_C */, 2};
    bool translate_direct_insert = false;  // true: replace the selection, no candidate window
    // translate.max_selection_chars: the longest selection read out of the input box (characters)
    // for the selection translation and the AI actions. Longer selections are cut to this with a
    // note, never silently; a selection that was cut is shown rather than typed back over the
    // text, so nothing is lost.
    int translate_max_selection_chars = 32000;
    int translate_idle_seconds = 60;     // the model is unloaded after this long without a request

    // Online AI (ai_config.h): off by default; the features it may serve are listed in
    // AiUseFor. Written to and read from the "ai" object of the configuration file.
    AiConfig ai;
    // Candidate paging besides PageUp/PageDown, pressed alone while candidates are shown:
    // shortcuts.page_up is "-", "," or "[", shortcuts.page_down "=", "." or "]". 0 ("" in the
    // file, and anything else found there) is none, the default.
    char page_up_key = 0;
    char page_down_key = 0;


    // Users control only trace_mode; rotation and thresholds remain package settings.
    DiagnosticsConfig diagnostics;

    // Laya context reranking of the first pinyin page (server side, ONNX model on the CPU; since
    // 1.6.5 the CPU only: laya.device and laya.min_gpu_memory_mb are gone, the installer ships
    // only the one graph below).
    struct LayaConfig {
        bool enable = true;
        std::string model_dir = "laya";        // relative to the server executable's directory
        std::string onnx = "laya.int8g.onnx";
        int min_candidates = 2;   // fewer comparable candidates: keep the translator's order
        // Pinyin: when a compared candidate spells the input exactly (every syllable in full, a
        // fuzzy reading only with fuzzy pinyin on), only such a candidate goes first; completions
        // (想 for "xian") and initials (了哦 for "lo") keep their places (issue #34). Off by
        // default: typists who stop inside the last syllable (jinti for 今天) lose the model's
        // pick (bench eng_test, last syllable cut short: 67.2 -> 50.4%; full pinyin 86.7 -> 87.2).
        bool exact_pinyin_first = false;
        // Leading candidates the model looks at (those covering the whole input are compared);
        // 0 = 2 * page_size. See Config::laya_candidate_count.
        int max_candidates = 0;
        // The model is trained on shuffled candidates (no position preference); the engine's
        // order is added back as a prior: score = log P(model) + weight * log P(right word at
        // this rank), the rank distribution measured on the training data.
        double rank_prior_weight = 0.0;
        double english_rank_prior_weight = 0.2;
        // Long input that no dictionary word covers (the first compared candidate is a sentence
        // the engine composed, at least sentence_min_chars characters): the model, trained to
        // guess a word, alone picks worse sentences than the composer, so its log P is mixed with
        // sentence_score_weight * the composer's ln score (Candidate::composed_score).
        double sentence_score_weight = 1.0;
        int sentence_min_chars = 4;
        int context_chars = 128;  // trailing characters before the caret fed to the model
        // Where the input box cannot be read, the text typed before is the context; it is
        // forgotten after this many seconds without typing (0 = kept).
        int context_memory_seconds = 60;
        int threads = 4;          // ONNX Runtime intra-op threads
        // Keep a copy of the model with its weights packed for this CPU in the local app data
        // cache (built on first start, ~340 MB on disk). ONNX Runtime maps that file instead of
        // packing the weights onto the heap at every start: ~200 MB less private memory.
        bool cache = true;
        // On the CPU, the model's one graph with a KV cache when it is in model_dir
        // (laya.one.fused.int8g.onnx or laya.one.int8g.onnx, engine/src/laya/reranker.h): the
        // context is computed once and each key runs only the typed input and the candidates
        // (ML-Flash-1103, a page with 100 characters of context, 4 threads: 4.7 -> 3.4 ms). Off, the
        // whole graph (onnx) reads the context again on every key - when it is there (installs
        // have only the one graph, which then runs anyway).
        bool context_cache = true;
        // Next words (联想, docs/next-words.md): after a word is committed, the words most likely to
        // follow, as a page of candidates (digits pick one, Ctrl+digit types its translation in
        // learning mode, the page goes on after each pick). The model's next-word decoder (a one
        // graph with is_step, laya/next_words.h): at most page_size words, beam next_beam; in
        // Chinese mode with the word n-gram's next_ngram_pool next words mixed in (ln P_decoder +
        // next_ngram_weight * ln P_ngram); a word the decoder gives less than next_min_probability
        // is not shown (the n-gram's own words stay), so the page may be shorter. Only a model
        // with the decoder.
        bool next_words = true;
        double next_min_probability = 0.01;
        double next_ngram_weight = 0.75;
        int next_ngram_pool = 10;
        int next_beam = 12;
        // English word mode (see EnglishConfig): completions are reranked too.
        bool english = true;
        int english_context_chars = 192;   // English needs more characters for the same context
        double english_freq_weight = 0.0;  // weight of log P_freq next to log P_laya
        // Spelling corrections: log10 P penalty per unit of typing cost (1 = a wrong letter
        // costs a factor of 10), so the model does not prefer a correction over a completion
        // of what was typed without a reason.
        double english_correction_weight = 1.0;
        // Long pinyin (the unified model's continuation head, bench unified_common.py): from
        // continuation_min_syllables syllables on, the model reads the typed syllables and
        // scores every character of every dictionary word in the composer's lattice, so the
        // composed sentences are the model's (bench eval_p2c_decode.py: 59.7% of 4-16 character
        // phrases typed in full right, the plain composer 45.9%). Off, or with a model without
        // that head, the composer scores words by frequency alone.
        bool continuation = true;
        double continuation_weight = 0.5;  // the composer's word score next to the model's ln P
        int continuation_min_syllables = 4;
        // A decoder model (unified_vocab.json names its decoder graph, bench unified_dec.py):
        // the sentence is written a character at a time, each given the characters before it,
        // in a beam of decoder_beam paths over the dictionary's words (pinyin_composer.h
        // sequential_compose); decoder_weight is the composer's word score next to the model's
        // ln P there (continuation_weight's part).
        int decoder_beam = 16;
        double decoder_weight = 0.3;
        // A decoder model with its KV cache graphs (decoder_memory / decoder_step in
        // unified_vocab.json): each character is computed from what the earlier ones kept
        // instead of reading all of them again. Off: the whole decoder every character.
        bool decoder_cache = true;
        // Typed segmentations (xian / xi'an) the model reads per key: one model call each; the
        // readings of an abbreviation ("g" as guo, gong, ge...) share a call.
        int continuation_paths = 4;
        // The model starts on a composition only after the typing has paused this long (the
        // server's background worker; CPU and graphics card alike): keys in quick succession
        // make no work that the next key throws away.
        int continuation_delay_ms = 100;
        // The model's sentences then also go through the word choice (as sentences did before):
        // off, the lattice order stands and its first sentence is recommended. On since the
        // Long-L18 choice head (bench long_ngram.py / eval_long_e2e.py, long_test typed in full
        // 61.8 -> 68.7%, partial 30.6 -> 35.4, mixed 16.5 -> 20.4).
        bool continuation_rerank = true;
        // A word trigram model next to the word choice (engine/src/laya/ngram.h): each whole-input
        // candidate's score gains ngram_weight * ln P(candidate | the text before it). Relative to
        // the server executable's directory; "" or a missing file turns it off. The shipped model
        // (bench ngram_prune.py: Youmo IME's with science text mixed in, 4M bigrams and trigrams,
        // 79 MB), weight tuned on choice2 dev; end to end with continuation_rerank (bench
        // e2e_choice2.py, new test set): Chinese words 86.2 -> 87.6%, long input 67.2 -> 74.5%.
        std::string ngram = "ngram/zh.ngram";
        double ngram_weight = 1.0;
        // With the n-gram loaded the pinyin word choice runs with nothing before the caret too
        // (the model alone has nothing to go on there; with the n-gram, bench neutral set rows
        // without context 72.2 -> 80.6).
        bool ngram_without_context = true;
        // The continuation head's own sentences (engine/src/laya/model_sentences.h): for every
        // syllable path it read, its model_sentences best rows (each slot's 3 most likely
        // characters, not split into dictionary words), and for the first path also with its last
        // syllable read as a prefix (zu as zuo...: typed so far, not finished). After the word
        // choice, the best of them by ln P + model_sentence_ngram_weight * ln P_ngram goes first
        // when it beats the first candidate, scored the same way, by more than
        // model_sentence_margin. 0 = off.
        int model_sentences = 16;
        double model_sentence_ngram_weight = 3.0;
        double model_sentence_margin = 12.0;
    };
    LayaConfig laya;
    int laya_candidate_count() const {
        return laya.max_candidates > 0 ? laya.max_candidates : 2 * page_size;
    }

    // English words (data/english.words.tsv).
    struct EnglishConfig {
        // Chinese pinyin mode: when the typed letters are exactly a word of the list, that word
        // is added to the first page (no completions).
        bool mixed_in_chinese = true;
        int min_input = 3;              // letters typed before English words are looked up
        int position_in_pinyin = 1;     // 0-based slot when the input is valid pinyin (2nd);
                                        // input that is not complete pinyin puts the word first
        // English (ASCII) mode: word completion while typing letters ("word" style) or plain
        // letter-by-letter input. word_mode is the current style (switched by
        // shortcuts.english_style and persisted).
        bool completion_in_ascii = true;
        bool word_mode = true;
        int min_score = 300;            // 100 * Zipf; hides rare words (Zipf < 3.0)
        // Spelling correction (teh -> the): candidates only, the typed text stays first.
        bool correction = true;
        int correction_count = 2;       // corrections among the shown words at most
    };
    EnglishConfig english;

    // Color scheme loaded from themes.json.
    // Fields default to -1 = "not set" (resolved to Weasel-style fallbacks in load_themes).
    struct SchemeColors {
        std::string name;
        int text_color = -1;
        int back_color = -1;
        int border_color = -1;
        int candidate_text_color = -1;
        int label_text_color = -1;
        int hilited_text_color = -1;
        int hilited_back_color = -1;
        int hilited_candidate_text_color = -1;
        int hilited_candidate_back_color = -1;
        int preedit_cursor_color = -1;
        int comment_text_color = -1;
        int prevpage_color = -1;
        int nextpage_color = -1;
        int preedit_active_back_color = -1;
        int preedit_active_border_color = -1;
    };
    std::unordered_map<std::string, SchemeColors> preset_color_schemes;
    std::vector<std::string> preset_color_scheme_order;
};

// The switch keys: Chinese/English (a combination, or Shift / Ctrl tapped alone), style,
// punctuation, full/half width and voice input. Valid when every combination is a valid switch key and none
// repeats another or the IME activation shortcut.
bool switch_keys_valid(const Config& config);
// Defaults: tap Shift, Ctrl+Space, Ctrl+., Shift+Space, no voice key (one equal to the IME
// activation shortcut is left unset).
void reset_switch_keys(Config& config);

} // namespace cxxime

#endif // CXXIME_CONFIG_H_
