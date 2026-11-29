// Copyright (c) 2026 CxxIME Contributors. Apache License 2.0.

#ifndef CXXIME_SETTINGS_EDITOR_APP_INTERNAL_H_
#define CXXIME_SETTINGS_EDITOR_APP_INTERNAL_H_

#include <cstdint>
#include <initializer_list>
#include <string>
#include <vector>

#include <windows.h>
#include <commctrl.h>

#include <cxxime/update.h>


namespace cxxime {
namespace settings {

inline constexpr int kFontPt = 14;
inline constexpr int kNavFontPt = kFontPt + 1;
inline constexpr int kWordListPanel = 4;  // page index of Word lists
inline constexpr int kVoicePanel = 5;     // page index of Voice input
inline constexpr int kLearningPanel = 6;  // page index of Learning
inline constexpr int kPrivacyPanel = 7;   // page index of Privacy
inline constexpr int kUpdatePanel = 8;    // page index of Updates
inline constexpr int kAboutPanel = 9;     // page index of About
inline constexpr int kAiPanel = 10;       // page index of AI
// Makes the Word lists page again after an import or a removal (posted from its buttons).
inline constexpr UINT kRebuildWordListsMessage = WM_APP + 90;
// Makes all pages again in a new interface language. Posted from the language box: rebuilding
// inside its CBN_SELCHANGE destroys the box while it is still handling the click (a crash in
// COMCTL32).
inline constexpr UINT kRebuildUiMessage = WM_APP + 91;

extern float g_dpi;
extern HFONT g_hFont;
extern int kListW;
extern int kPadX;
extern int kPadY;
extern int kCtrlH;
extern int kRowH;
extern int kPanelPadTop;
extern int kPanelPadLeft;
extern int kLblW;
extern int kCtlX;

int S(int value);

// Settings window colors, light or dark (editor_theme.cc; EditorApp::apply_ui_theme). Pages are
// cards on the window background: controls on a page take the card color.
struct UiColors {
    bool dark;
    COLORREF window;        // behind the cards, and the page list
    COLORREF text;
    COLORREF hint;
    COLORREF control;       // edit and list boxes
    COLORREF link;
    COLORREF accent;        // primary button, progress, focus
    COLORREF card;
    COLORREF border;        // card and button outlines
    COLORREF nav_selected;  // the selected page in the list
    COLORREF nav_selected_text;
    COLORREF button_hover;
};
const UiColors& ui_colors();
void set_ui_dark(bool dark);
HBRUSH window_brush();
HBRUSH card_brush();
HBRUSH control_brush();
void init_layout();
HFONT get_font();
HFONT get_title_font();  // card titles
HFONT get_small_font();  // secondary text drawn by hand
HFONT get_icon_font(int point);  // Segoe Fluent Icons, else Segoe MDL2 Assets
void release_shared_fonts();     // the fonts above

// Cards: a page is a column of rounded cards, each with an optional title. Controls go inside
// at x >= kPanelPadLeft; card_begin() returns the y of the first row, card_end() the top of the
// next card. The page window paints the cards (paint_panel, from PanelForwardProc).
int card_begin(HWND panel, int top, const wchar_t* title);
int card_end(HWND panel, int content_bottom);
void clear_cards();
// A page taller than the window scrolls: call before its controls are made (the bar takes
// its width), then update_panel_scroll() once they are.
void make_panel_scrollable(HWND panel);
void update_panel_scroll(HWND panel);
// Takes a page's controls and cards away (scrolled to the top) so it can be made again; returns
// how far it was scrolled, for scroll_panel() afterwards.
int clear_panel(HWND panel);
void scroll_panel(HWND panel, int position);
void set_card_visible(HWND panel, int index, bool visible);  // index in card_begin order
void paint_panel(HWND panel, HDC dc);
void fill_round_rect(HDC dc, const RECT& rect, int radius, COLORREF fill, COLORREF border);

// Push buttons are drawn by hand (BS_OWNERDRAW, draw_button from WM_DRAWITEM): rounded, with a
// hover color; a primary button is filled with the accent color.
void set_button_primary(HWND button, bool primary);
void set_button_selected(HWND button, bool selected);  // a tab: tinted like the selected page
void draw_button(const DRAWITEMSTRUCT& item);
void enable_button_hover(HWND button);
// A window of its own (the phrase and my-words dialogs): the light or dark style for it and
// its controls.
void style_popup(HWND window);
HWND make_page_button(int id, const wchar_t* text, int x, int y, int width, int height,
                      HWND parent);

// Width of a right-aligned label column: the widest of these labels (lengths differ between
// languages).
int label_width(std::initializer_list<const char*> keys);
// How wide `text` is drawn in the panel's font: a control beside it can be placed right after it
// instead of at a guessed offset.
int text_width(const wchar_t* text);
int make_label(const wchar_t* text, int x, int y, HWND parent);
void make_aligned_label(const wchar_t* text, int y, HWND parent);
int make_aligned_label(const wchar_t* text, int x, int width, int y, HWND parent);
HWND make_edit(int id, int x, int y, int width, HWND parent);
HWND make_combo(int id, int x, int y, int width, HWND parent);
// The mouse wheel over a closed drop-down list scrolls the page (it would otherwise change the
// selection, and on the General page start a graphics card test). make_combo does this already.
void scroll_page_on_wheel(HWND combo);
void set_combo_drop_count(HWND combo, int count);
HWND make_check(int id, const wchar_t* text, int x, int y, int width, HWND parent);
// A web link (opened in the browser; right-click copies it). Its address comes from
// web_link_url(id).
constexpr int kPrivacyDocLinkId = 5004;  // docs/privacy*.md on GitHub (ui string privacy.doc_url)
constexpr int kReleaseLinkId = 5005;     // the latest release on GitHub (update::kReleasesPage)
constexpr int kOfflinePackagesLinkId = 5009;  // the offline packages page (update::kOfflinePackagesUrl, #52)
// The data location row on the General page (editor_data_folder.cc).
// "获取 API Key" on the AI page (docs/ai.md): Tavily's sign-in page and DeepSeek's key page.
constexpr int kTavilyLinkId = 5007;
constexpr int kDeepseekLinkId = 5008;
constexpr int kDataChangeId = 5010;
constexpr int kDataDefaultId = 5011;
// Offline translation on the Learning page (editor_translator.cc).
constexpr int kTranslatorId = 5020;
constexpr int kTranslatorActionId = 5022;
constexpr int kTranslatorRemoveId = 5023;
constexpr int kTranslatorImportId = 5024;
// The AI page (editor_ai_panel.cc, docs/ai.md). 6000+: the ranges below 6000 are taken
// (word lists use 5030 and 5100/5300/5500 upward, voice 5801), and a collision shows up as one
// page's button running another page's command.
constexpr int kAiEnabledId = 6000;
constexpr int kAiProviderId = 6001;
constexpr int kAiBaseUrlId = 6002;
constexpr int kAiModelId = 6003;
constexpr int kAiKeyId = 6004;
constexpr int kAiEnableKeyId = 6005;  // the key that opens the online switch's list
constexpr int kAiTimeoutId = 6006;
constexpr int kAiUseTranslateId = 6007;
constexpr int kAiUseSelectionId = 6008;
constexpr int kAiTestId = 6012;
constexpr int kAiModelsId = 6013;  // "Get models"
constexpr int kAiLanguageKeyId = 6014;  // the key that opens the translate language list
// Voice post-processing: the 不使用 / 纠错 / 提问 drop-down. It is itself the switch for that
// feature (there is no tick beside it), so "off" is one of its three items.
constexpr int kAiVoiceModeId = 6015;
constexpr int kAiVoiceActionKeyId = 6016;  // the key that opens the voice post-processing list
constexpr int kAiSearchKeyBoxId = 6009;    // the search key (of the selected search service)
constexpr int kAiSearchId = 6011;          // the web search's switch (ai.search_enabled)
constexpr int kAiSearchKeyId = 6017;       // the key that opens the search switch's list
constexpr int kAiSearchProviderId = 6018;  // which service searches: Tavily / DeepSeek
HWND make_web_link(int id, const wchar_t* text, int x, int y, int width, HWND parent);
HWND make_button(int id, const wchar_t* text, int x, int y, int width, HWND parent);
// A plain text box: make_edit (editor_controls.cc) is a number box (ES_NUMBER).
HWND make_text_edit(int id, int x, int y, int width, HWND parent);
HWND make_radio(int id, const wchar_t* text, int x, int y, int width, HWND parent, bool group);
// A colour swatch (the skin card): an owner-drawn STATIC; a click opens the colour dialog.
HWND make_color_swatch(int id, int x, int y, int width, int height, HWND parent);
void combo_add(HWND combo, const wchar_t* text);
void combo_sel(HWND combo, const wchar_t* text);
int combo_index(HWND combo);
void combo_set_index(HWND combo, int index);

std::wstring utf8_to_wstr(const std::string& text);
std::string wstr_to_utf8(const std::wstring& text);
std::string edit_text_utf8(HWND edit);
std::wstring path_for_display(const std::string& path);
bool copy_text_to_clipboard(HWND owner, const wchar_t* text);

// The hourglass while a call to the server runs on the window thread.
class WaitCursor {
public:
    WaitCursor() : previous_(SetCursor(LoadCursorW(nullptr, IDC_WAIT))) {}
    ~WaitCursor() { SetCursor(previous_); }

private:
    HCURSOR previous_;
};

void set_edit_int(HWND edit, int value);
int get_edit_int(HWND edit);
bool get_check(HWND control);
void set_check(HWND control, bool checked);

// Offline packages (editor_offline.cc, update.h): the file dialog, then the package opened and
// checked (signature, files, the part it is for). False, after telling the user why, when there is
// nothing to import.
bool pick_offline_package(HWND owner, update::PackageKind want, update::OfflinePackage* package);
// "x / y MB" while a package is copied in (learning.importing) instead of learning.downloading.
std::wstring offline_progress_text(bool importing, std::uint64_t done_mb, std::uint64_t total_mb);

LRESULT CALLBACK PanelForwardProc(HWND window, UINT message, WPARAM wparam, LPARAM lparam,
                                  UINT_PTR subclass_id, DWORD_PTR reference_data);

} // namespace settings
} // namespace cxxime

#endif // CXXIME_SETTINGS_EDITOR_APP_INTERNAL_H_
