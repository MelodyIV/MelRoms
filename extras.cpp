#include "melroms.h"
#include <nlohmann/json.hpp>
using json = nlohmann::json;

#ifdef _WIN32
  #ifndef WIN32_LEAN_AND_MEAN
    #define WIN32_LEAN_AND_MEAN
  #endif
  #ifndef NOMINMAX
    #define NOMINMAX
  #endif
  #include <windows.h>
  #include <shellapi.h>
#endif

#include <taglib/fileref.h>
#include <taglib/tag.h>
#include <taglib/tstring.h>
#include <taglib/tpropertymap.h>
#include <taglib/mpegfile.h>
#include <taglib/id3v2tag.h>
#include <taglib/attachedpictureframe.h>
#include <taglib/flacfile.h>
#include <taglib/flacpicture.h>
#include <taglib/mp4file.h>
#include <taglib/mp4tag.h>
#include <taglib/mp4coverart.h>
#include <taglib/vorbisfile.h>
#include <taglib/xiphcomment.h>
#include <taglib/id3v2frame.h>
#include <taglib/textidentificationframe.h>
#include <taglib/popularimeterframe.h>
#include <taglib/commentsframe.h>
#include <taglib/unsynchronizedlyricsframe.h>




#ifdef _WIN32
static std::wstring u8_to_w_(const std::string& s) {
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    if (n <= 0) return L"";
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), w.data(), n);
    return w;
}
#endif

static fs::path U8P_(const std::string& s) {
#ifdef _WIN32
    return fs::path(u8_to_w_(s));
#else
    return fs::path(s);
#endif
}




namespace {

const std::vector<std::string> LYRICS_SECTION_TAGS = {
    "Intro", "Verse", "Pre-Chorus", "Chorus", "Refrain", "Bridge",
    "Instrumental", "Solo", "Breakdown", "Build", "Drop", "Outro",
    "Spoken", "Ad-lib"
};

std::string url_encode(const std::string& s) {
    static const char* hex = "0123456789ABCDEF";
    std::string out;
    out.reserve(s.size() * 3);
    for (unsigned char c : s) {
        if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
            out += (char)c;
        } else {
            out += '%';
            out += hex[c >> 4];
            out += hex[c & 15];
        }
    }
    return out;
}

static std::string normalize_newlines(const std::string& in) {
    std::string out;
    out.reserve(in.size());
    for (size_t i = 0; i < in.size(); ++i) {
        char c = in[i];
        if (c == '\r') {
            if (i + 1 < in.size() && in[i + 1] == '\n') continue;
            out += '\n';
        } else {
            out += c;
        }
    }
    return out;
}

#ifdef _WIN32
static void clipboard_set_text(const std::string& text) {
    if (!OpenClipboard(nullptr)) return;
    EmptyClipboard();
    int n = MultiByteToWideChar(CP_UTF8, 0, text.c_str(), (int)text.size(), nullptr, 0);
    HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, (n + 1) * sizeof(wchar_t));
    if (h) {
        wchar_t* p = (wchar_t*)GlobalLock(h);
        MultiByteToWideChar(CP_UTF8, 0, text.c_str(), (int)text.size(), p, n);
        p[n] = 0;
        GlobalUnlock(h);
        SetClipboardData(CF_UNICODETEXT, h);
    }
    CloseClipboard();
}
#else
static void clipboard_set_text(const std::string&) {}
#endif

static void open_url_in_browser(const std::string& url) {
#ifdef _WIN32
    ShellExecuteA(nullptr, "open", url.c_str(), nullptr, nullptr, SW_SHOW);
#else
    (void)url;
#endif
}

static bool has_selection_(const std::string&, int cursor, int anchor) {
    return anchor >= 0 && anchor != cursor;
}
static int sel_start_(int cursor, int anchor) {
    if (anchor < 0 || anchor == cursor) return -1;
    return std::min(cursor, anchor);
}
static int sel_end_(int cursor, int anchor) {
    if (anchor < 0 || anchor == cursor) return -1;
    return std::max(cursor, anchor);
}

static int utf8_next_offset_(const std::string& text, int offset) {
    if (offset < 0 || offset >= (int)text.size()) return (int)text.size();
    unsigned char lead = (unsigned char)text[offset];
    int bytes = (lead & 0xF8) == 0xF0 ? 4
              : (lead & 0xF0) == 0xE0 ? 3
              : (lead & 0xE0) == 0xC0 ? 2 : 1;
    return std::min((int)text.size(), offset + bytes);
}

static int utf8_prev_offset_(const std::string& text, int offset) {
    int i = std::clamp(offset, 0, (int)text.size());
    if (i == 0) return 0;
    --i;
    while (i > 0 && ((unsigned char)text[i] & 0xC0) == 0x80) --i;
    return i;
}

static int utf8_byte_offset_(const std::string& text, int column) {
    int offset = 0;
    while (column-- > 0 && offset < (int)text.size() && text[offset] != '\n')
        offset = utf8_next_offset_(text, offset);
    return offset;
}

static void cursor_to_linecol_(const std::string& buf, int cursor,
                               int& line, int& col) {
    line = 0; col = 0;
    int n = std::min((int)buf.size(), std::max(0, cursor));
    for (int i = 0; i < n;) {
        if (buf[i] == '\n') { line++; col = 0; i++; }
        else { col++; i = utf8_next_offset_(buf, i); }
    }
}
static int linecol_to_cursor_(const std::string& buf, int line, int col) {
    if (line < 0) return 0;
    int cur_line = 0, idx = 0;
    int n = (int)buf.size();
    while (idx < n && cur_line < line) {
        if (buf[idx] == '\n') cur_line++;
        idx++;
    }
    if (col < 0) col = 0;
    while (col-- > 0 && idx < n && buf[idx] != '\n')
        idx = utf8_next_offset_(buf, idx);
    return idx;
}

static std::string get_line_text_(const std::string& buf, int line) {
    if (line < 0) return "";
    int s = linecol_to_cursor_(buf, line, 0);
    int e = linecol_to_cursor_(buf, line, 99999);
    if (e <= s) return "";
    return buf.substr(s, e - s);
}

static int x_to_col_(const std::string& line, int rel_x,
                     int size = 12, bool bold = false) {
    if (line.empty() || rel_x <= 0) return 0;
    int prev_w = 0, column = 0;
    for (int i = 0; i < (int)line.size(); column++) {
        i = utf8_next_offset_(line, i);
        int w = 0, h = 0;
        g_fonts.measure(line.substr(0, i), size, bold, w, h);
        if (w >= rel_x) {
            if ((rel_x - prev_w) < (w - rel_x)) return column;
            return column + 1;
        }
        prev_w = w;
    }
    return column;
}

static SDL_Rect centered_panel_(int w, int h, int max_w, int max_h, int margin = 16) {
    int panel_w = std::max(1, std::min(max_w, w - margin * 2));
    int panel_h = std::max(1, std::min(max_h, h - margin * 2));
    return {(w - panel_w) / 2, (h - panel_h) / 2, panel_w, panel_h};
}


static std::string strip_melroms_markers_(const std::string& content) {
    std::istringstream ss(content);
    std::string line, out;
    bool first = true;
    while (std::getline(ss, line)) {
        std::string t = trim(line);
        if (t.rfind("[melroms-", 0) == 0) continue;
        if (!first) out += "\n";
        out += line;
        first = false;
    }
    return out;
}


static std::string norm_path_for_hash_(const std::string& p) {
    std::string out;
    out.reserve(p.size());
    for (char c : p) {
        if (c == '\\') c = '/';
        c = (char)std::tolower((unsigned char)c);
        out += c;
    }
    return out;
}

static std::string track_hash_str_(const std::string& path) {
    uint64_t h = fnv1a_hash(norm_path_for_hash_(path));
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%016llx", (unsigned long long)h);
    return buf;
}

static std::string lyrics_track_stem_(const std::string& path) {
    if (path.find("://") != std::string::npos)
        return "online-" + track_hash_str_(path);
    std::string base = basename_no_ext(path);
    for (char& c : base) {
        if (c == '<' || c == '>' || c == ':' || c == '"' ||
            c == '/' || c == '\\' || c == '|' || c == '?' || c == '*')
            c = '_';
    }
    while (!base.empty() && (base.back() == '.' || base.back() == ' '))
        base.pop_back();
    return base.empty() ? track_hash_str_(path) : base;
}

}




void LyricsConfig::load(const std::string& path) {
    try {
        if (!fs::exists(path)) return;
        std::ifstream f(path);
        if (!f) return;
        json j; f >> j;
        auto I = [&](const char* k, int& v, int lo, int hi) {
            try { if (j.contains(k) && j[k].is_number()) v = std::clamp(j[k].get<int>(), lo, hi); } catch (...) {}
        };
        auto B = [&](const char* k, bool& v) {
            try { if (j.contains(k) && j[k].is_boolean()) v = j[k].get<bool>(); } catch (...) {}
        };
        I("x", x, -5000, 5000); I("y", y, -5000, 5000);
        I("width", width, 1, 10000); I("height", height, 1, 10000);
        alignment = j.value("alignment", alignment);
        if (alignment != "left" && alignment != "right") alignment = "center";
        font_family = j.value("font_family", font_family);
        I("anchor", anchor, 10, 90); I("panel_inset", panel_inset, 0, 200);
        I("pad_x", pad_x, 0, 200); I("pad_y", pad_y, 0, 200);
        I("line_gap", line_gap, 0, 80); I("blank_height", blank_height, 0, 300);
        I("font_size", font_size, 8, 96); I("current_scale", current_scale, 100, 300);
        I("letter_spacing", letter_spacing, -3, 20); I("text_case", text_case, 0, 2);
        B("bold_all", bold_all); B("bold_current", bold_current);
        I("text_opacity", text_opacity, 0, 100); I("past_opacity", past_opacity, 0, 100);
        I("fade_per_line", fade_per_line, 0, 100); I("min_opacity", min_opacity, 0, 100);
        I("edge_fade", edge_fade, 0, 400);
        I("background_opacity", background_opacity, 0, 255);
        B("bg_gradient", bg_gradient); I("corner_radius", corner_radius, 0, 60);
        I("border_width", border_width, 0, 10); I("media_dim", media_dim, 0, 100);
        B("show_shadow", show_shadow); I("shadow_offset", shadow_offset, 0, 12);
        I("shadow_opacity", shadow_opacity, 0, 100); I("outline_width", outline_width, 0, 6);
        I("glow_radius", glow_radius, 0, 24); I("glow_opacity", glow_opacity, 0, 100);
        B("glow_match", glow_match); I("highlight_mode", highlight_mode, 0, 3);
        B("rainbow", rainbow); I("rainbow_speed", rainbow_speed, 1, 100);
        B("dynamic_color", dynamic_color);
        I("pulse", pulse, 0, 100); I("wave", wave, 0, 20); I("focus_shift", focus_shift, 0, 80);
        I("inactive_scale", inactive_scale, 50, 100); I("active_spread", active_spread, 0, 60);
        B("current_pill", current_pill); I("pill_opacity", pill_opacity, 0, 100);
        I("pill_pad", pill_pad, 0, 40);
        B("smooth_scroll", smooth_scroll); I("scroll_speed", scroll_speed, 1, 40);
        I("anim_speed", anim_speed, 0, 40);
        B("auto_scroll", auto_scroll); B("show_hint", show_hint);
        B("dynamic_shadow", dynamic_shadow);

        auto hex2rgb = [](const std::string& s, SDL_Color def) -> SDL_Color {
            if (s.size() < 7 || s[0] != '#') return def;
            auto hx = [](char c)->int{
                if (c>='0'&&c<='9') return c-'0';
                if (c>='a'&&c<='f') return c-'a'+10;
                if (c>='A'&&c<='F') return c-'A'+10;
                return 0;
            };
            return { (Uint8)(hx(s[1])*16+hx(s[2])),
                     (Uint8)(hx(s[3])*16+hx(s[4])),
                     (Uint8)(hx(s[5])*16+hx(s[6])), 255 };
        };
        auto C = [&](const char* k, SDL_Color& c) {
            try {
                if (j.contains(k) && j[k].is_string()) c = hex2rgb(j[k].get<std::string>(), c);
            } catch (...) {}
        };
        C("current_line_color", current_line_color); C("upcoming_line_color", upcoming_line_color);
        C("past_line_color", past_line_color); C("background_color", background_color);
        C("gradient_color", gradient_color); C("shadow_color", shadow_color);
        C("outline_color", outline_color); C("glow_color", glow_color);
        C("border_color", border_color);
    } catch (...) {}
}
void LyricsConfig::save(const std::string& path) {
    try {
        auto rgb2hex = [](SDL_Color c) {
            char buf[10];
            std::snprintf(buf, sizeof(buf), "#%02x%02x%02x", c.r, c.g, c.b);
            return std::string(buf);
        };
        json j;
        j["x"] = x; j["y"] = y; j["width"] = width; j["height"] = height;
        j["alignment"] = alignment; j["font_family"] = font_family;
        auto I = [&](const char* k, int v) { j[k] = v; };
        auto B = [&](const char* k, bool v) { j[k] = v; };
        auto C = [&](const char* k, SDL_Color c) { j[k] = rgb2hex(c); };
        I("anchor", anchor); I("panel_inset", panel_inset); I("pad_x", pad_x); I("pad_y", pad_y);
        I("line_gap", line_gap); I("blank_height", blank_height);
        I("font_size", font_size); I("current_scale", current_scale);
        I("letter_spacing", letter_spacing); I("text_case", text_case);
        B("bold_all", bold_all); B("bold_current", bold_current);
        I("text_opacity", text_opacity); I("past_opacity", past_opacity);
        I("fade_per_line", fade_per_line); I("min_opacity", min_opacity); I("edge_fade", edge_fade);
        I("background_opacity", background_opacity); B("bg_gradient", bg_gradient);
        I("corner_radius", corner_radius); I("border_width", border_width); I("media_dim", media_dim);
        B("show_shadow", show_shadow); I("shadow_offset", shadow_offset);
        I("shadow_opacity", shadow_opacity); I("outline_width", outline_width);
        I("glow_radius", glow_radius); I("glow_opacity", glow_opacity); B("glow_match", glow_match);
        I("highlight_mode", highlight_mode); B("rainbow", rainbow); I("rainbow_speed", rainbow_speed);
        B("dynamic_color", dynamic_color); I("pulse", pulse); I("wave", wave);
        I("focus_shift", focus_shift);
        I("inactive_scale", inactive_scale); I("active_spread", active_spread);
        B("current_pill", current_pill); I("pill_opacity", pill_opacity); I("pill_pad", pill_pad);
        B("smooth_scroll", smooth_scroll); I("scroll_speed", scroll_speed); I("anim_speed", anim_speed);
        B("auto_scroll", auto_scroll); B("show_hint", show_hint); B("dynamic_shadow", dynamic_shadow);
        C("current_line_color", current_line_color); C("upcoming_line_color", upcoming_line_color);
        C("past_line_color", past_line_color); C("background_color", background_color);
        C("gradient_color", gradient_color); C("shadow_color", shadow_color);
        C("outline_color", outline_color); C("glow_color", glow_color);
        C("border_color", border_color);
        std::ofstream f(path);
        f << j.dump(2);
    } catch (...) {}
}




struct LyricsEditor::Impl {
    std::string text_buf_;
    int  cursor_  = 0;
    int  scroll_  = 0;
    int  selection_anchor = -1;
    bool mouse_selecting  = false;
    bool cursor_visible   = true;
    bool tag_menu_open_ = false;

    std::string editing_track_;
    bool dirty_    = false;
    double last_edit_time_ = 0;
    double last_parse_time_ = 0;
    double last_rpc_push_  = 0;

    std::string search_artist_, search_song_, search_target_track_;
    std::string search_status_;
    int search_focus = 0;
    int search_selected_ = -1;
    std::vector<SearchHit> search_results_;
    std::atomic<bool> search_busy_{false};
    std::atomic<bool> search_results_dirty_{false};
    std::thread search_thread_;
    std::mutex search_mutex_;
    uint64_t search_generation_ = 0;
    int search_scroll_ = 0;

    int  options_focus_ = 0;
    std::string options_hex_buf_;

    std::string toast_;
    double toast_until_ = 0;
};

static bool save_to_track_(const fs::path& lyrics_folder,
                           const std::string& track_path,
                           const std::string& content);

LyricsEditor::LyricsEditor(App* app) : impl_(new Impl), app_(app) {
    std::string home = get_env("USERPROFILE");
    if (home.empty()) home = get_env("HOME");
    if (home.empty()) home = ".";
    config_path_ = join_path(home, ".melroms_lyrics_config.json");
    config.load(config_path_);
}
LyricsEditor::~LyricsEditor() {
    if (impl_->dirty_ && !impl_->editing_track_.empty()) {
        save_to_track_(lyrics_folder(), impl_->editing_track_, impl_->text_buf_);
    }
    if (impl_->search_thread_.joinable()) impl_->search_thread_.join();
    config.save(config_path_);
}

fs::path LyricsEditor::lyrics_folder() {
    char buf[MAX_PATH] = {0};
#ifdef _WIN32
    GetModuleFileNameA(nullptr, buf, MAX_PATH);
#endif
    std::string p = buf;
    auto slash = p.find_last_of("/\\");
    std::string dir = (slash == std::string::npos) ? "." : p.substr(0, slash);
    fs::path folder = fs::path(dir) / "lyrics";
    try { fs::create_directories(folder); } catch (...) {}
    return folder;
}

static bool save_to_track_(const fs::path& lyrics_folder,
                           const std::string& track_path,
                           const std::string& content) {
    if (track_path.empty() || track_path.find("::") != std::string::npos) return false;
    std::string base = lyrics_track_stem_(track_path);
    if (base.empty()) return false;
    std::string body = strip_melroms_markers_(content);
    if (trim(body).empty()) return false;
    // Three separate files so word-timed, line-timed and plain lyrics never overwrite each other.
    static const std::regex word_tag(R"(\[w\d+:\d+(?:\.\d+)?\])");
    static const std::regex line_tag(R"((^|\n)\s*\[t?\d+:\d+(?:\.\d+)?\])");
    std::string suffix = ".txt";
    if (std::regex_search(body, word_tag)) suffix = ".words.lrc";
    else if (std::regex_search(body, line_tag)) suffix = ".lrc";
    try {
        fs::create_directories(lyrics_folder);
        std::ofstream f(U8P_(join_path(lyrics_folder.string(), base + suffix)),
                        std::ios::binary);
        if (!f) return false;
        f << "[melroms-track-hash:" << track_hash_str_(track_path) << "]\n";
        f << "[melroms-track-name:" << base << "]\n";
        f << body;
        return static_cast<bool>(f);
    } catch (const std::filesystem::filesystem_error&) {
        return false;
    }
}

void LyricsEditor::flush_now() {
    if (!impl_->dirty_ || impl_->editing_track_.empty()) return;
    save_to_track_(lyrics_folder(), impl_->editing_track_, impl_->text_buf_);
    impl_->dirty_ = false;
}

void LyricsEditor::parse_content(const std::string& content) {
    lyrics_.clear();
    current_line_ = -1;
    static const std::regex lrc_re(R"(^\[t?(\d+):(\d+(?:\.\d+)?)\])");
    static const std::regex word_re(R"(\[w(\d+):(\d+(?:\.\d+)?)\])");
    static const std::regex lrc_meta(R"(^\s*\[[A-Za-z0-9_\-]+:[^\]]*\]\s*$)");
    std::istringstream ss(content);
    std::string line;
    while (std::getline(ss, line)) {
        std::string t = trim(line);
        if (t.empty()) continue;

        if (t.rfind("[melroms-", 0) == 0) continue;
        std::string text = t;
        std::smatch m;
        std::vector<double> timestamps;
        while (std::regex_search(text, m, lrc_re) && m.position() == 0) {
            int mm = std::stoi(m[1].str());
            double sec = std::stod(m[2].str());
            timestamps.push_back(mm * 60.0 + sec);
            text = text.substr(m.length());
        }
        // word tags: [wmm:ss.cc] marks the start of the text that follows it
        {
            size_t nz = text.find_first_not_of(" \t");
            text = nz == std::string::npos ? std::string() : text.substr(nz);
        }
        std::vector<LyricsWord> words;
        if (text.find("[w") != std::string::npos) {
            std::string plain;
            size_t last = 0;
            double cur_t = -1.0;
            auto close_word = [&](const std::string& seg) {
                if (cur_t >= 0.0 && !seg.empty()) {
                    LyricsWord w; w.t = cur_t; w.start = (int)plain.size(); w.len = (int)seg.size();
                    words.push_back(w);
                }
                plain += seg;
            };
            for (auto it = std::sregex_iterator(text.begin(), text.end(), word_re);
                 it != std::sregex_iterator(); ++it) {
                close_word(text.substr(last, (size_t)it->position() - last));
                cur_t = std::stoi((*it)[1].str()) * 60.0 + std::stod((*it)[2].str());
                last = (size_t)it->position() + (size_t)it->length();
            }
            close_word(text.substr(last));
            if (!words.empty()) {
                text = plain;
                if (timestamps.empty()) timestamps.push_back(words.front().t);
            }
        }
        if (!timestamps.empty()) {
            if (words.empty()) text = trim(text);
            for (double timestamp : timestamps) {
                LyricsLine l;
                l.has_timestamp = true;
                l.timestamp = timestamp;
                l.text = text;
                l.words = words;
                lyrics_.push_back(std::move(l));
            }
        } else if (!std::regex_match(t, lrc_meta)) {
            LyricsLine l;
            l.has_timestamp = false;
            l.text = t;
            lyrics_.push_back(l);
        }
    }
}
void LyricsEditor::parse_lrc_file(const std::string& path) {
    lyrics_.clear();
    current_line_ = -1;
    try {
        std::ifstream f(path, std::ios::binary);
        if (!f) return;
        std::stringstream ss; ss << f.rdbuf();
        parse_content(ss.str());
    } catch (...) {}
}
void LyricsEditor::parse_txt_file(const std::string& path) {
    lyrics_.clear();
    current_line_ = -1;
    try {
        std::ifstream f(path, std::ios::binary);
        if (!f) return;
        std::stringstream ss; ss << f.rdbuf();
        parse_content(ss.str());
    } catch (...) {}
}

std::string LyricsEditor::track_hash_for_path(const std::string& path) {
    return track_hash_str_(path);
}

bool LyricsEditor::file_belongs_to_track(const std::string& lyric_path,
                                         const std::string& track_path) {
    if (track_path.empty()) return false;
    std::string want = track_hash_str_(track_path);
    std::ifstream f(lyric_path);
    if (!f) return false;
    std::string line;
    int scanned = 0;
    while (std::getline(f, line) && scanned < 6) {
        ++scanned;
        std::string t = trim(line);
        if (t.rfind("[melroms-track-hash:", 0) == 0) {
            auto end = t.find(']');
            if (end != std::string::npos) {
                std::string found = t.substr(20, end - 20);
                return found == want;
            }
        }
    }
    return false;
}

bool LyricsEditor::load_lyrics_for_track(const std::string& path) {
    if (path.empty() || path.find("::") != std::string::npos) return false;
    fs::path folder = lyrics_folder();
    std::string base = lyrics_track_stem_(path);
    if (base.empty()) return false;


    std::vector<std::string> hash_matched;
    std::vector<std::string> name_candidates;
    std::vector<std::string> fuzzy_candidates;


    {
        std::string lrc = join_path(folder.string(), base + ".lrc");
        std::string wlrc = join_path(folder.string(), base + ".words.lrc");
        std::string txt = join_path(folder.string(), base + ".txt");
        if (fs::exists(U8P_(wlrc))) name_candidates.push_back(wlrc);
        if (fs::exists(U8P_(lrc))) name_candidates.push_back(lrc);
        if (fs::exists(U8P_(txt))) name_candidates.push_back(txt);
    }


    {
        auto dash = base.find(" - ");
        if (dash != std::string::npos) {
            std::string song = base.substr(dash + 3);
            std::string lrc = join_path(folder.string(), song + ".lrc");
            std::string txt = join_path(folder.string(), song + ".txt");
            if (fs::exists(U8P_(lrc))) name_candidates.push_back(lrc);
            if (fs::exists(U8P_(txt))) name_candidates.push_back(txt);
        }
    }


    try {
        for (auto& e : fs::directory_iterator(folder)) {
            if (!e.is_regular_file()) continue;
            std::string ext = to_lower(e.path().extension().string());
            if (ext != ".lrc" && ext != ".txt") continue;
            std::string p = e.path().string();
            if (file_belongs_to_track(p, path)) {
                hash_matched.push_back(p);
                continue;
            }
            std::string name = to_lower(e.path().filename().string());
            if (name.find(to_lower(base)) != std::string::npos)
                fuzzy_candidates.push_back(p);
        }
    } catch (...) {}


    for (auto* group : {&hash_matched, &name_candidates, &fuzzy_candidates}) {
        if (group->empty()) continue;
        auto rank = [](const std::string& p) {
            std::string l = to_lower(p);
            if (l.size() >= 10 && l.compare(l.size() - 10, 10, ".words.lrc") == 0) return 0;
            if (l.size() >= 4 && l.compare(l.size() - 4, 4, ".lrc") == 0) return 1;
            return 2;
        };
        std::stable_sort(group->begin(), group->end(),
                         [&](const std::string& a, const std::string& b) { return rank(a) < rank(b); });
        const std::string& p = group->front();
        if (rank(p) < 2) parse_lrc_file(p); else parse_txt_file(p);
        return true;
    }
    return false;
}

void LyricsEditor::load_current_lyrics() {
    std::string cur = app_ ? app_->current_track : "";
    if (!impl_->editing_track_.empty() && impl_->editing_track_ != cur) {
        if (impl_->dirty_) {
            save_to_track_(lyrics_folder(), impl_->editing_track_, impl_->text_buf_);
        }
        impl_->dirty_ = false;
    }
    impl_->editing_track_ = cur;
    impl_->text_buf_.clear();
    impl_->cursor_ = 0;
    impl_->scroll_ = 0;
    impl_->selection_anchor = -1;
    impl_->mouse_selecting = false;

    if (cur.empty()) {
        lyrics_.clear();
        current_line_ = -1;
        return;
    }
    if (cur.find("::") != std::string::npos) return;

    bool loaded = load_lyrics_for_track(cur);
    if (!loaded) {
        lyrics_.clear();
        current_line_ = -1;
    }

    std::ostringstream buf;
    for (size_t i = 0; i < lyrics_.size(); ++i) {
        auto& l = lyrics_[i];
        if (l.has_timestamp) buf << "[" << format_time_mmss_cs(l.timestamp) << "] ";
        if (l.words.empty()) buf << l.text;
        else {
            size_t pos = 0;
            for (auto& w : l.words) {
                size_t st = std::min((size_t)w.start, l.text.size());
                if (st > pos) buf << l.text.substr(pos, st - pos);
                buf << "[w" << format_time_mmss_cs(w.t) << "]";
                pos = st;
            }
            if (pos < l.text.size()) buf << l.text.substr(pos);
        }
        if (i + 1 < lyrics_.size()) buf << "\n";
    }
    impl_->text_buf_ = buf.str();
    impl_->cursor_ = (int)impl_->text_buf_.size();
    impl_->last_parse_time_ = now_seconds();

    impl_->last_edit_time_ = 0;
    impl_->last_rpc_push_  = 0;
}

void LyricsEditor::sync_lyrics_from_text() {
    parse_content(impl_->text_buf_);
}

void LyricsEditor::update() {
    if (app_) {
        std::string cur = app_->current_track;
        if (cur != impl_->editing_track_) {
            if (impl_->dirty_ && !impl_->editing_track_.empty()) {
                save_to_track_(lyrics_folder(), impl_->editing_track_, impl_->text_buf_);
            }
            impl_->dirty_ = false;
            impl_->last_edit_time_ = 0;
            load_current_lyrics();
        }
    }
    if (app_ && app_->current_track == impl_->editing_track_) {
        update_current_line(app_->current_track_position);
    }
    if (impl_->search_results_dirty_.exchange(false) && app_)
        app_->needs_redraw = true;
    double now = now_seconds();
    if (impl_->dirty_ && now - impl_->last_parse_time_ >= 0.1) {
        sync_lyrics_from_text();
        impl_->last_parse_time_ = now;
        if (app_ && app_->current_track == impl_->editing_track_)
            update_current_line(app_->current_track_position);
    }
    if (!editor_open) return;

    if (impl_->dirty_ && now - impl_->last_edit_time_ > 2.0) {
        save_to_track_(lyrics_folder(), impl_->editing_track_, impl_->text_buf_);
        impl_->dirty_ = false;
    }
    if (now - impl_->last_rpc_push_ > 8.0) {
        push_rpc_editing(true);
        impl_->last_rpc_push_ = now;
    }
    double since_edit = now - impl_->last_edit_time_;
    if (since_edit > 0.5) {
        impl_->cursor_visible = (((int)(now * 2.0)) % 2) == 0;
    } else {
        impl_->cursor_visible = true;
    }
}

void LyricsEditor::update_current_line(double pos) {
    int new_line = -1;
    for (size_t i = 0; i < lyrics_.size(); ++i) {
        if (lyrics_[i].has_timestamp && lyrics_[i].timestamp <= pos) new_line = (int)i;
    }
    if (new_line != current_line_) {
        current_line_ = new_line;
        if (app_) app_->needs_redraw = true;
    }
}

bool LyricsEditor::has_timestamps() const {
    for (const auto& l : lyrics_) {
        if (l.has_timestamp) return true;
    }
    return false;
}

void LyricsEditor::save_lyrics(bool silent) {
    if (impl_->editing_track_.empty()) return;
    save_to_track_(lyrics_folder(), impl_->editing_track_, impl_->text_buf_);
    impl_->dirty_ = false;
    sync_lyrics_from_text();
    impl_->last_parse_time_ = now_seconds();
    if (!silent) {
        impl_->toast_ = "Saved lyrics for " + basename_no_ext(impl_->editing_track_);
        impl_->toast_until_ = now_seconds() + 2.0;
    }
}
void LyricsEditor::auto_save() { save_lyrics(true); }

void LyricsEditor::add_timestamp() {
    if (!app_) return;
    int pos = impl_->cursor_;
    int line_start = pos;
    while (line_start > 0 && impl_->text_buf_[line_start - 1] != '\n') line_start--;
    int line_end = pos;
    while (line_end < (int)impl_->text_buf_.size() && impl_->text_buf_[line_end] != '\n') line_end++;

    static const std::regex lrc_prefix(R"(^\[t?\d+:\d+(?:\.\d+)?\]\s*)");
    std::string line = impl_->text_buf_.substr(line_start, line_end - line_start);
    std::string cleaned = std::regex_replace(line, lrc_prefix, "");

    double t = app_->current_track_position;
    std::string ts = "[" + format_time_mmss_cs(t) + "] ";

    std::string new_line = ts + cleaned;
    impl_->text_buf_.replace(line_start, line_end - line_start, new_line);
    impl_->cursor_ = line_start + (int)new_line.size();
    impl_->dirty_ = true;
    impl_->last_edit_time_ = now_seconds();

    if (impl_->cursor_ < (int)impl_->text_buf_.size() && impl_->text_buf_[impl_->cursor_] == '\n') {
        impl_->cursor_++;
    } else {
        impl_->text_buf_.insert(impl_->cursor_, "\n");
        impl_->cursor_++;
    }
    sync_lyrics_from_text();
}
void LyricsEditor::add_word_timestamp() {
    if (!app_) return;
    auto& buf = impl_->text_buf_;
    int n = (int)buf.size();
    int pos = std::clamp(impl_->cursor_, 0, n);
    auto skip_blank = [&]() { while (pos < n && (buf[pos] == ' ' || buf[pos] == '\t')) ++pos; };
    skip_blank();
    if (pos < n && buf[pos] == '\n') { ++pos; skip_blank(); }

    static const std::regex line_tag(R"(^\[t?\d+:\d+(?:\.\d+)?\]\s*)");
    static const std::regex word_tag(R"(^\[w\d+:\d+(?:\.\d+)?\])");
    int ls = pos;
    while (ls > 0 && buf[ls - 1] != '\n') --ls;
    std::smatch m;
    if (pos == ls) {
        std::string rest = buf.substr(pos, 40);
        if (std::regex_search(rest, m, line_tag)) pos += (int)m.length();
    }
    {
        std::string rest = buf.substr(pos, 24);
        if (std::regex_search(rest, m, word_tag)) buf.erase(pos, m.length());
    }
    std::string tag = "[w" + format_time_mmss_cs(app_->current_track_position) + "]";
    buf.insert(pos, tag);
    pos += (int)tag.size();
    n = (int)buf.size();
    while (pos < n && buf[pos] != ' ' && buf[pos] != '\t' && buf[pos] != '\n' && buf[pos] != '[') ++pos;
    skip_blank();
    impl_->cursor_ = pos;
    impl_->selection_anchor = -1;
    impl_->dirty_ = true;
    impl_->last_edit_time_ = now_seconds();
    sync_lyrics_from_text();
}
void LyricsEditor::wrap_melroms() {
    std::string c = impl_->text_buf_;
    if (c.empty()) impl_->text_buf_ = "[MelRoms]\n\n[/MelRoms]";
    else impl_->text_buf_ = "[MelRoms]\n" + c + "\n[/MelRoms]";
    impl_->cursor_ = (int)impl_->text_buf_.size();
    impl_->dirty_ = true;
    impl_->last_edit_time_ = now_seconds();
}
void LyricsEditor::dedupe_lyrics() {
    if (impl_->text_buf_.empty()) return;
    static const std::regex ts_re(R"(\[(\d+):(\d+(?:\.\d+)?)\])");

    struct Entry {
        bool        has_ts = false;
        double      timestamp = 0.0;
        std::string text;
        int         original_order = 0;
    };
    std::vector<Entry> entries;
    int order_counter  = 0;
    int expanded_count = 0;

    std::istringstream ss(impl_->text_buf_);
    std::string line;
    while (std::getline(ss, line)) {
        std::string t = trim(line);
        if (t.empty()) continue;
        std::vector<double> stamps;
        std::string work = t;
        std::smatch m;
        while (std::regex_search(work, m, ts_re) && m.position() == 0) {
            int    mm  = std::stoi(m[1].str());
            double sec = std::stod(m[2].str());
            stamps.push_back(mm * 60.0 + sec);
            work = work.substr(m.length());
            while (!work.empty() && (work[0] == ' ' || work[0] == '\t'))
                work.erase(0, 1);
        }

        if (stamps.empty()) {
            Entry e;
            e.has_ts = false;
            e.text   = t;
            e.original_order = order_counter++;
            entries.push_back(std::move(e));
        } else {
            if (stamps.size() > 1) ++expanded_count;
            for (double ts : stamps) {
                Entry e;
                e.has_ts     = true;
                e.timestamp  = ts;
                e.text       = work;
                e.original_order = order_counter++;
                entries.push_back(std::move(e));
            }
        }
    }
    std::stable_sort(entries.begin(), entries.end(),
                     [](const Entry& a, const Entry& b) {
        if (a.has_ts && b.has_ts) return a.timestamp < b.timestamp;
        if (a.has_ts != b.has_ts) return a.has_ts;
        return a.original_order < b.original_order;
    });

    std::ostringstream out;
    for (size_t i = 0; i < entries.size(); ++i) {
        if (entries[i].has_ts)
            out << "[" << format_time_mmss_cs(entries[i].timestamp) << "] "
                << entries[i].text;
        else
            out << entries[i].text;
        if (i + 1 < entries.size()) out << "\n";
    }

    impl_->text_buf_ = out.str();
    impl_->cursor_   = (int)impl_->text_buf_.size();
    impl_->dirty_    = true;
    impl_->last_edit_time_ = now_seconds();
    sync_lyrics_from_text();

    if (expanded_count > 0) {
        impl_->toast_ = "Expanded " + std::to_string(expanded_count) +
                        " multi-timestamp line(s)";
    } else {
        impl_->toast_ = "No multi-timestamp lines found";
    }
    impl_->toast_until_ = now_seconds() + 2.5;
}
void LyricsEditor::push_rpc_editing(bool editing) {
    if (!app_ || !app_->discord) return;
    if (editing) {
        int line = 0, chars = 0;
        for (size_t i = 0; i < impl_->text_buf_.size() && (int)i < impl_->cursor_; ++i) {
            if (impl_->text_buf_[i] == '\n') line++;
            else chars++;
        }
        std::string song = basename_no_ext(impl_->editing_track_);
        std::string artist;
        try {
            for (auto& a : app_->library.artists)
                for (auto& t : a.tracks)
                    if (t.path == impl_->editing_track_) {
                        artist = a.name;
                        if (!t.title.empty()) song = t.title;
                        break;
                    }
        } catch (...) {}
        app_->discord->set_editing(true, song, artist, line, chars);
    } else {
        app_->discord->set_editing(false);
    }
}

void LyricsEditor::open_search(const Track* track) {
    search_open = true;
    impl_->search_focus = 0;
    impl_->search_scroll_ = 0;
    impl_->search_target_track_ = track
        ? (track->path.empty() ? track->url : track->path)
        : (app_ ? app_->current_track : "");
    impl_->search_artist_ = track
        ? (track->artist.empty() ? track->uploader : track->artist)
        : (app_ ? app_->current_track_uploader : "");
    impl_->search_song_ = track
        ? (track->title.empty()
            ? (track->name.empty() ? basename_no_ext(impl_->search_target_track_) : track->name)
            : track->title)
        : (app_ ? app_->current_track_title : "");
    if (!track && app_ && !app_->current_track.empty()) {
        try {
            for (auto& a : app_->library.artists) {
                for (auto& t : a.tracks) {
                    if (t.path == app_->current_track) {
                        impl_->search_artist_ = a.name;
                        impl_->search_song_ = t.title.empty() ? basename_no_ext(t.path) : t.title;
                        break;
                    }
                }
            }
        } catch (...) {}
        if (impl_->search_song_.empty())
            impl_->search_song_ = basename_no_ext(app_->current_track);
    }
    {
        std::lock_guard<std::mutex> lk(impl_->search_mutex_);
        ++impl_->search_generation_;
        impl_->search_selected_ = -1;
        impl_->search_status_ = "Local library will be searched first. Enter a term or click Search.";
        impl_->search_results_.clear();
    }
}
void LyricsEditor::close_search() {
    search_open = false;
}
void LyricsEditor::open_options()  { if (app_) app_->open_settings(3); }

std::vector<LyricsEditor::SearchHit>
LyricsEditor::search_local_files(const std::string& query) {
    std::vector<SearchHit> out;
    if (query.empty()) return out;
    fs::path folder = lyrics_folder();
    if (!fs::exists(folder)) return out;

    std::string q = to_lower(trim(query));
    std::vector<std::string> words;
    {
        std::istringstream ws(q);
        std::string w;
        while (ws >> w) if (w.size() >= 2) words.push_back(w);
    }
    if (words.empty()) words.push_back(q);

    static const std::regex ts_re(R"(\[\d+:\d+(?:\.\d+)?\])");
    std::string target_base = to_lower(impl_->search_song_);
    std::string target_artist_song = to_lower(
        impl_->search_artist_ + " " + impl_->search_song_);
    std::replace(target_artist_song.begin(), target_artist_song.end(), '_', ' ');
    std::replace(target_artist_song.begin(), target_artist_song.end(), '-', ' ');
    std::string normalized_query = q;
    std::replace(normalized_query.begin(), normalized_query.end(), '_', ' ');
    std::replace(normalized_query.begin(), normalized_query.end(), '-', ' ');
    bool query_targets_track = !target_artist_song.empty() &&
        (target_artist_song.find(normalized_query) != std::string::npos ||
         normalized_query.find(target_artist_song) != std::string::npos);
    std::vector<std::pair<int, SearchHit>> ranked;

    try {
        for (auto& e : fs::directory_iterator(folder)) {
            if (!e.is_regular_file()) continue;
            std::string ext = to_lower(e.path().extension().string());
            if (ext != ".lrc" && ext != ".txt") continue;

            std::string fname = e.path().filename().string();
            std::string fname_lower = to_lower(fname);
            std::string stem_lower = to_lower(e.path().stem().string());

            std::ifstream f(e.path());
            if (!f) continue;
            std::stringstream ss;
            ss << f.rdbuf();
            std::string content = ss.str();
            std::string content_lower = to_lower(content);

            int score = 0;
            if (query_targets_track && !impl_->search_target_track_.empty() &&
                file_belongs_to_track(e.path().string(), impl_->search_target_track_)) score += 1000000;
            if (query_targets_track && !target_base.empty() && stem_lower == target_base) score += 500000;
            if (query_targets_track && !target_artist_song.empty() && stem_lower == target_artist_song) score += 400000;
            if (fname_lower.find(q) != std::string::npos) score += 10000;

            int filename_matches = 0;
            int content_matches = 0;
            for (auto& word : words) {
                if (stem_lower.find(word) != std::string::npos) filename_matches++;
                if (content_lower.find(word) != std::string::npos) content_matches++;
            }
            if (!words.empty() && filename_matches == (int)words.size()) score += 6000;
            score += filename_matches * 1000;
            if (!words.empty() && content_matches == (int)words.size()) score += 250;
            else score += content_matches * 10;
            if (score == 0) continue;

            SearchHit h;
            h.source = "local";
            h.title = fname;
            h.content = content;
            h.synced = std::regex_search(content, ts_re);
            h.is_local = true;
            h.local_path = e.path().string();
            ranked.emplace_back(score, std::move(h));
        }
    } catch (...) {}
    std::stable_sort(ranked.begin(), ranked.end(), [](const auto& a, const auto& b) {
        return a.first > b.first;
    });
    for (size_t i = 0; i < ranked.size() && i < 60; ++i)
        out.push_back(std::move(ranked[i].second));
    return out;
}

namespace {

std::vector<LyricsEditor::SearchHit> lrclib_search(const std::string& artist, const std::string& song) {
    std::vector<LyricsEditor::SearchHit> out;
    auto add_results = [&](const std::string& url, size_t limit) {
        std::string body;
        if (!HttpClient::get(url, body) || body.empty()) return;
        try {
            auto arr = json::parse(body);
            if (!arr.is_array()) return;
            for (auto& j : arr) {
                std::string synced = j.value("syncedLyrics", std::string(""));
                std::string plain = j.value("plainLyrics", std::string(""));
                if (synced.empty() && plain.empty()) continue;
                LyricsEditor::SearchHit h;
                h.source = "lrclib";
                h.title = j.value("artistName", "?") + " - " +
                          j.value("trackName", "?");
                h.content = !synced.empty() ? synced : plain;
                h.synced = !synced.empty();
                auto duplicate = std::find_if(out.begin(), out.end(),
                    [&](const LyricsEditor::SearchHit& existing) {
                        return existing.title == h.title &&
                               existing.content == h.content;
                    });
                if (duplicate == out.end()) out.push_back(std::move(h));
                if (out.size() >= limit) break;
            }
        } catch (...) {}
    };
    if (!artist.empty() && !song.empty()) {
        std::string url = "https://lrclib.net/api/get?artist_name=" + url_encode(artist) +
                          "&track_name=" + url_encode(song);
        std::string body;
        if (HttpClient::get(url, body) && !body.empty()) {
            try {
                auto j = json::parse(body);
                std::string synced = j.value("syncedLyrics", std::string(""));
                std::string plain  = j.value("plainLyrics", std::string(""));
                if (!synced.empty() || !plain.empty()) {
                    LyricsEditor::SearchHit h;
                    h.source = "lrclib";
                    h.title = j.value("artistName", artist) + " - " + j.value("trackName", song);
                    h.content = !synced.empty() ? synced : plain;
                    h.synced = !synced.empty();
                    out.push_back(h);
                }
            } catch (...) {}
        }
    }
    std::string query = trim(artist + " " + song);
    if (!query.empty())
        add_results("https://lrclib.net/api/search?q=" + url_encode(query), 5);
    if (out.empty() && !song.empty())
        add_results("https://lrclib.net/api/search?q=" + url_encode(song), 5);
    return out;
}

std::vector<LyricsEditor::SearchHit> ovh_search(const std::string& artist, const std::string& song) {
    std::vector<LyricsEditor::SearchHit> out;
    std::string url = "https://api.lyrics.ovh/v1/" + url_encode(artist) + "/" + url_encode(song);
    std::string body;
    if (HttpClient::get(url, body) && !body.empty()) {
        try {
            auto j = json::parse(body);
            std::string lyr = j.value("lyrics", std::string(""));
            if (!lyr.empty()) {
                LyricsEditor::SearchHit h;
                h.source = "lyrics.ovh";
                h.title = artist + " - " + song;
                h.content = lyr;
                h.synced = false;
                out.push_back(h);
            }
        } catch (...) {}
    }
    return out;
}

std::vector<LyricsEditor::SearchHit> genius_search(const std::string& artist, const std::string& song) {
    std::vector<LyricsEditor::SearchHit> out;
    std::string url = "https://genius.com/api/search/multi?q=" + url_encode(artist + " " + song);
    std::string body;
    if (!HttpClient::get(url, body) || body.empty()) return out;
    try {
        auto j = json::parse(body);
        if (!j.contains("response") || !j["response"].contains("sections")) return out;
        for (auto& sec : j["response"]["sections"]) {
            if (!sec.contains("hits")) continue;
            for (auto& hit : sec["hits"]) {
                if (!hit.contains("result")) continue;
                auto& r = hit["result"];
                std::string title = r.value("title", "?");
                std::string primary = r.contains("primary_artist")
                                    ? r["primary_artist"].value("name", "?") : "?";
                std::string path = r.value("path", "");
                if (path.empty()) continue;
                LyricsEditor::SearchHit h;
                h.source = "genius";
                h.title = primary + " - " + title;
                h.content = "https://genius.com" + path;
                h.synced = false;
                out.push_back(h);
                if (out.size() >= 3) return out;
            }
        }
    } catch (...) {}
    return out;
}

}

void LyricsEditor::perform_search(const std::string& artist, const std::string& song) {
    if (impl_->search_busy_.load()) return;
    if (impl_->search_thread_.joinable()) impl_->search_thread_.join();

    std::string query_artist = trim(artist).empty() ? impl_->search_artist_ : artist;
    std::string query_song = trim(song).empty() ? impl_->search_song_ : song;
    if (trim(query_artist).empty() && trim(query_song).empty()) {
        std::lock_guard<std::mutex> lk(impl_->search_mutex_);
        impl_->search_results_.clear();
        impl_->search_selected_ = -1;
        impl_->search_status_ = "Enter an artist or song title to search.";
        return;
    }

    std::string primary = query_song.empty() ? query_artist : query_song;
    std::string secondary = query_artist;


    std::vector<SearchHit> local;
    if (!primary.empty()) local = search_local_files(primary);
    if (local.empty() && !secondary.empty())
        local = search_local_files(secondary);

    if (local.empty() && !primary.empty() && !secondary.empty())
        local = search_local_files(primary + " " + secondary);

    impl_->search_busy_.store(true);
    uint64_t generation;
    {
        std::lock_guard<std::mutex> lk(impl_->search_mutex_);
        generation = ++impl_->search_generation_;
        impl_->search_results_ = local;
        impl_->search_selected_ = -1;
        impl_->search_status_ = "Searching online...";
    }

    impl_->search_thread_ = std::thread([this, query_artist, query_song,
                                         local, generation]() mutable {
        std::vector<SearchHit> hits = std::move(local);

        for (auto& h : lrclib_search(query_artist, query_song)) hits.push_back(h);
        for (auto& h : ovh_search(query_artist, query_song))    hits.push_back(h);
        for (auto& h : genius_search(query_artist, query_song)) hits.push_back(h);

        size_t local_count = 0;
        for (auto& h : hits) if (h.is_local) local_count++;

        std::lock_guard<std::mutex> lk(impl_->search_mutex_);
        if (generation != impl_->search_generation_) {
            impl_->search_busy_.store(false);
            return;
        }
        impl_->search_results_ = std::move(hits);
        impl_->search_selected_ = -1;
        if (impl_->search_results_.empty()) {
            impl_->search_status_ = "No local or online matches. Try a different term.";
        } else {
            char buf[128];
            std::snprintf(buf, sizeof(buf), "Found %zu result(s) - %zu local file(s).",
                          impl_->search_results_.size(), local_count);
            impl_->search_status_ = buf;
        }
        impl_->search_busy_.store(false);
        impl_->search_results_dirty_.store(true);
    });
}

void LyricsEditor::load_search_hit(int idx) {
    SearchHit h;
    {
        std::lock_guard<std::mutex> lk(impl_->search_mutex_);
        if (idx < 0 || idx >= (int)impl_->search_results_.size()) return;
        h = impl_->search_results_[idx];
    }

    if (h.source == "genius") {
        open_url_in_browser(h.content);
        std::lock_guard<std::mutex> lk(impl_->search_mutex_);
        impl_->search_status_ = "Opened result in your browser.";
        return;
    }

    std::string content = h.content;
    if (h.is_local && !h.local_path.empty()) {
        std::ifstream f(U8P_(h.local_path), std::ios::binary);
        if (!f) {
            std::lock_guard<std::mutex> lk(impl_->search_mutex_);
            impl_->search_status_ = "Could not read the selected lyrics file.";
            return;
        }
        std::stringstream ss;
        ss << f.rdbuf();
        content = ss.str();
    }
    content = strip_melroms_markers_(content);
    if (content.empty()) {
        std::lock_guard<std::mutex> lk(impl_->search_mutex_);
        impl_->search_status_ = "The selected result has no lyrics to apply.";
        return;
    }

    if (!save_to_track_(lyrics_folder(), impl_->search_target_track_, content)) {
        std::lock_guard<std::mutex> lk(impl_->search_mutex_);
        impl_->search_status_ = "Could not save lyrics for the selected track.";
        return;
    }
    if (impl_->search_target_track_ == impl_->editing_track_) {
        impl_->text_buf_ = content;
        impl_->cursor_ = (int)impl_->text_buf_.size();
        impl_->dirty_ = false;
        impl_->last_edit_time_ = 0;
        sync_lyrics_from_text();
        impl_->last_parse_time_ = now_seconds();
    }
    impl_->toast_ = "Applied lyrics from " + h.source;
    impl_->toast_until_ = now_seconds() + 2.0;
    {
        std::lock_guard<std::mutex> lk(impl_->search_mutex_);
        impl_->search_status_ = "Lyrics applied to " +
            basename_no_ext(impl_->search_target_track_) + ".";
    }
    close_search();
}

void LyricsEditor::draw_overlay(SDL_Renderer* r, SDL_Rect rc, SDL_Texture* album_surface) {
    (void)album_surface;
    if (app_ == nullptr) return;
    if (!app_->show_lyrics_overlay) return;
    if (app_->current_track.empty()) return;
    if (app_->current_track != impl_->editing_track_) return;
    SDL_RenderSetClipRect(r, &rc);
    render_lyrics(r, rc, lyrics_, current_line_, app_->current_track_position,
                  has_timestamps(), state_, true);
    SDL_RenderSetClipRect(r, nullptr);
}

void LyricsEditor::draw_preview(SDL_Renderer* r, SDL_Rect rc) {
    static const std::vector<LyricsLine> sample = {
        {true, 0.0, "All the world's a stage,"}, {true, 3.0, "And all the men and women merely players;"},
        {true, 6.0, "They have their exits and their entrances,"}, {true, 9.0, "And one man in his time plays many parts."},
        {true, 12.0, "If music be the food of love, play on;"}, {true, 15.0, "Give me excess of it."},
        {true, 18.0, "To thine own self be true,"}, {true, 21.0, "And it must follow, as the night the day."}};
    double pos = std::fmod(now_seconds(), 24.0);
    int cur = -1;
    for (size_t i = 0; i < sample.size(); ++i) if (sample[i].timestamp <= pos) cur = (int)i;
    SDL_Rect old_clip; SDL_RenderGetClipRect(r, &old_clip);
    bool had_clip = SDL_RenderIsClipEnabled(r) == SDL_TRUE;
    SDL_Rect clip = rc;
    if (had_clip) SDL_IntersectRect(&rc, &old_clip, &clip);
    SDL_RenderSetClipRect(r, &clip);
    draw_gradient_v(r, rc, {38, 30, 64, 255}, {14, 12, 26, 255});
    render_lyrics(r, rc, sample, cur, pos, true, preview_state_, false);
    SDL_RenderSetClipRect(r, had_clip ? &old_clip : nullptr);
}

namespace {
int utf8_len_(unsigned char c) { return c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4; }

std::vector<std::string> utf8_split_(const std::string& s) {
    std::vector<std::string> out;
    for (size_t i = 0; i < s.size();) {
        size_t n = std::min((size_t)utf8_len_((unsigned char)s[i]), s.size() - i);
        out.push_back(s.substr(i, n));
        i += n;
    }
    return out;
}

int row_inset_(int i, int h, int R) {
    R = std::min(R, std::min(h / 2, 200));
    if (R <= 0) return 0;
    int d = i < R ? R - i : (i >= h - R ? i - (h - R - 1) : 0);
    if (d <= 0) return 0;
    float k = (float)R * R - (float)(d - 1) * (d - 1);
    return R - (int)std::sqrt(std::max(0.0f, k));
}

void fill_panel_(SDL_Renderer* r, SDL_Rect p, int R, SDL_Color top, SDL_Color bot, bool grad) {
    if (p.w <= 0 || p.h <= 0 || top.a == 0) return;
    if (!grad) {
        if (R > 0) draw_rounded_rect(r, p, R, top);
        else draw_fill_rect(r, p, top);
        return;
    }
    for (int i = 0; i < p.h; ++i) {
        int in = row_inset_(i, p.h, R);
        SDL_Color c = mix_colors(top, bot, p.h > 1 ? (float)i / (p.h - 1) : 0.0f);
        c.a = top.a;
        draw_fill_rect(r, {p.x + in, p.y + i, p.w - 2 * in, 1}, c);
    }
}

void border_panel_(SDL_Renderer* r, SDL_Rect p, int R, int bw, SDL_Color c) {
    if (bw <= 0 || p.w <= 2 * bw || p.h <= 2 * bw) return;
    for (int i = 0; i < p.h; ++i) {
        int o = row_inset_(i, p.h, R);
        if (i < bw || i >= p.h - bw) {
            draw_fill_rect(r, {p.x + o, p.y + i, p.w - 2 * o, 1}, c);
        } else {
            int n = bw + row_inset_(i - bw, p.h - 2 * bw, std::max(0, R - bw));
            int span = std::max(bw, n - o);
            draw_fill_rect(r, {p.x + o, p.y + i, span, 1}, c);
            draw_fill_rect(r, {p.x + p.w - o - span, p.y + i, span, 1}, c);
        }
    }
}

SDL_Color quant_(SDL_Color c, Uint8 a) {
    return {(Uint8)(c.r & 0xF8), (Uint8)(c.g & 0xF8), (Uint8)(c.b & 0xF8), a};
}
}

void LyricsEditor::render_lyrics(SDL_Renderer* r, SDL_Rect rc, const std::vector<LyricsLine>& L,
                                 int cur, double pos, bool timed, LyricsRenderState& S,
                                 bool interactive) {
    const LyricsConfig& C = config;
    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);

    double now = now_seconds();
    float dt = S.last_t > 0 ? (float)std::clamp(now - S.last_t, 0.0, 0.1) : 0.016f;
    S.last_t = now;

    SDL_Rect panel = {rc.x + C.panel_inset, rc.y + C.panel_inset,
                      rc.w - 2 * C.panel_inset, rc.h - 2 * C.panel_inset};
    if (panel.w < 40 || panel.h < 30) panel = rc;

    SDL_Color bg = C.background_color; bg.a = (Uint8)C.background_opacity;
    fill_panel_(r, panel, C.corner_radius, bg, C.gradient_color, C.bg_gradient);
    SDL_Color bc = C.border_color; bc.a = 255;
    border_panel_(r, panel, C.corner_radius, C.border_width, bc);

    SDL_Rect pclip = panel;
    SDL_Rect cur_clip; bool had_clip = SDL_RenderIsClipEnabled(r) == SDL_TRUE;
    if (had_clip) { SDL_RenderGetClipRect(r, &cur_clip); SDL_IntersectRect(&panel, &cur_clip, &pclip); }
    SDL_RenderSetClipRect(r, &pclip);
    auto restore_clip = [&]() { SDL_RenderSetClipRect(r, had_clip ? &cur_clip : nullptr); };

    const int fs = C.font_size;
    if (L.empty()) {
        std::string msg = "No lyrics loaded";
        int tw, th; g_fonts.measure(msg, fs, false, tw, th);
        g_fonts.render_alpha(r, msg, panel.x + (panel.w - tw) / 2, panel.y + (panel.h - th) / 2,
                             with_alpha(C.upcoming_line_color, 160), fs, false);
        restore_clip();
        return;
    }

    SDL_Rect tr = {panel.x + C.pad_x, panel.y + C.pad_y, panel.w - 2 * C.pad_x, panel.h - 2 * C.pad_y};
    if (tr.w < 40) { tr.x = panel.x + 4; tr.w = std::max(40, panel.w - 8); }
    if (tr.h < 20) { tr.y = panel.y + 4; tr.h = std::max(20, panel.h - 8); }
    const int max_w = tr.w;
    const int spacing = C.letter_spacing;

    auto apply_case = [&](std::string s) {
        if (C.text_case == 0) return s;
        for (auto& ch : s) if ((unsigned char)ch < 128)
            ch = (char)(C.text_case == 1 ? std::toupper((unsigned char)ch) : std::tolower((unsigned char)ch));
        return s;
    };
    auto measure_w = [&](const std::string& s, int size, bool bold) {
        int tw = 0, th = 0;
        g_fonts.measure(s, size, bold, tw, th);
        if (spacing != 0 && !s.empty()) tw += spacing * (int)(utf8_split_(s).size() - 1);
        return std::max(0, tw);
    };

    int fw, fh;
    g_fonts.measure("Ag", fs, C.bold_all, fw, fh);
    if (fh <= 0) fh = fs + 4;
    const int vgap = std::max(0, C.line_gap / 2);

    uint64_t key = 1469598103934665603ULL;
    auto mix = [&](uint64_t v) { key = (key ^ v) * 1099511628211ULL; };
    mix(fs); mix(max_w); mix(C.text_case); mix(C.bold_all); mix((uint64_t)(spacing + 100));
    mix(C.line_gap); mix(C.blank_height); mix(L.size());
    for (const auto& l : L) mix(fnv1a_hash(l.text));
    if (key != S.key) {
        S.key = key;
        S.wrapped.assign(L.size(), {});
        S.ypos.assign(L.size(), 0);
        S.heights.assign(L.size(), 0);
        int y = 0;
        for (size_t i = 0; i < L.size(); ++i) {
            std::string raw = apply_case(L[i].text);
            auto& out = S.wrapped[i];
            if (raw.empty()) {
                S.ypos[i] = y;
                S.heights[i] = (fh + C.line_gap) * C.blank_height / 100;
                y += S.heights[i];
                continue;
            }
            if (measure_w(raw, fs, C.bold_all) <= max_w) {
                out.push_back(raw);
            } else {
                std::istringstream ws(raw);
                std::string word, curl;
                auto flush = [&]() { if (!curl.empty()) { out.push_back(curl); curl.clear(); } };
                while (ws >> word) {
                    std::string test = curl.empty() ? word : curl + " " + word;
                    if (measure_w(test, fs, C.bold_all) <= max_w) { curl = test; continue; }
                    flush();
                    if (measure_w(word, fs, C.bold_all) <= max_w) { curl = word; continue; }
                    std::string piece;
                    for (const auto& cp : utf8_split_(word)) {
                        if (!piece.empty() && measure_w(piece + cp, fs, C.bold_all) > max_w) {
                            out.push_back(piece); piece.clear();
                        }
                        piece += cp;
                    }
                    curl = piece;
                }
                flush();
                if (out.empty()) out.push_back(raw);
            }
            int n = (int)out.size();
            S.ypos[i] = y;
            S.heights[i] = n * fh + (n - 1) * vgap + C.line_gap;
            y += S.heights[i];
        }
        S.total_h = y;
    }
    if (S.act.size() != L.size()) S.act.assign(L.size(), 0.0f);

    float bass_now = 0.0f;
    if (app_) bass_now = std::clamp(app_->dsp.bass_level() * 5.0f, 0.0f, 1.0f);
    S.bass += (bass_now - S.bass) * (bass_now > S.bass ? 0.5f : 0.12f);

    const float anchor_y = tr.h * C.anchor / 100.0f;
    float target = 0;
    if (timed) {
        int ci = std::clamp(cur, 0, (int)L.size() - 1);
        target = S.ypos[ci] + S.heights[ci] * 0.5f - C.line_gap * 0.5f - anchor_y;
    } else if (interactive && app_) {
        int off = std::clamp(app_->lyrics_scroll_offset, 0, (int)L.size() - 1);
        app_->lyrics_scroll_offset = off;
        target = (float)S.ypos[off];
    }
    if (!S.scroll_init || !C.smooth_scroll) { S.scroll_y = target; S.scroll_init = true; }
    else S.scroll_y += (target - S.scroll_y) * (1.0f - std::exp(-C.scroll_speed * 0.6f * dt));

    float ak = C.anim_speed <= 0 ? 1.0f : 1.0f - std::exp(-C.anim_speed * dt * 0.8f);
    for (size_t i = 0; i < L.size(); ++i) {
        float t = (timed && (int)i == cur) ? 1.0f : 0.0f;
        S.act[i] += (t - S.act[i]) * ak;
        if (std::abs(t - S.act[i]) < 0.003f) S.act[i] = t;
    }

    float progress = 1.0f;
    if (timed && cur >= 0 && cur < (int)L.size()) {
        double t0 = L[cur].timestamp, t1 = t0 + 4.0;
        for (size_t k = cur + 1; k < L.size(); ++k)
            if (L[k].has_timestamp && L[k].timestamp > t0) { t1 = L[k].timestamp; break; }
        progress = (float)std::clamp((pos - t0) / std::max(0.2, t1 - t0), 0.0, 1.0);
        const auto& W = L[cur].words;
        const std::string& lt = L[cur].text;
        if (!W.empty() && !lt.empty()) {
            int idx = -1;
            for (size_t k = 0; k < W.size(); ++k) if (pos >= W[k].t) idx = (int)k;
            if (idx < 0) progress = 0.0f;
            else if (C.highlight_mode == 3) {
                auto tokens = [](const std::string& s) {
                    int n = 0; bool in = false;
                    for (char ch : s) { bool sp = ch == ' ' || ch == '\t'; if (!sp && !in) ++n; in = !sp; }
                    return n;
                };
                int total = std::max(1, tokens(lt));
                int done = tokens(lt.substr(0, std::min(lt.size(), (size_t)(W[idx].start + W[idx].len))));
                progress = std::clamp((done - 0.5f) / total, 0.0f, 1.0f);
            } else {
                double wend = idx + 1 < (int)W.size() ? W[idx + 1].t : std::max(W[idx].t + 0.6, t1);
                float wp = (float)std::clamp((pos - W[idx].t) / std::max(0.05, wend - W[idx].t), 0.0, 1.0);
                progress = std::clamp((W[idx].start + wp * W[idx].len) / (float)lt.size(), 0.0f, 1.0f);
            }
        }
    }

    const float anchor_screen = tr.y + anchor_y;
    const float time_s = (float)now;
    const bool use_hl = C.highlight_mode != 0;

    for (size_t i = 0; i < L.size(); ++i) {
        const auto& vls = S.wrapped[i];
        if (vls.empty()) continue;
        float top = tr.y + S.ypos[i] - S.scroll_y;
        float bottom = top + S.heights[i];
        if (bottom < panel.y - 8 || top > panel.y + panel.h + 8) continue;

        float act = S.act[i];
        bool is_past = timed && cur >= 0 && (int)i < cur;
        float center = (top + bottom) * 0.5f;

        float fade = 1.0f;
        if (timed) {
            float dl = std::abs(center - anchor_screen) / (float)std::max(1, fh + C.line_gap);
            fade = std::clamp(1.0f - dl * C.fade_per_line / 100.0f, C.min_opacity / 100.0f, 1.0f);
        }
        float base_a = fade * (is_past ? C.past_opacity / 100.0f : 1.0f);
        float a = base_a + (1.0f - base_a) * act;
        if (C.edge_fade > 0) {
            float et = std::clamp((center - panel.y) / (float)C.edge_fade, 0.0f, 1.0f);
            float eb = std::clamp((panel.y + panel.h - center) / (float)C.edge_fade, 0.0f, 1.0f);
            a *= et * eb;
        }
        a *= C.text_opacity / 100.0f;
        if (a <= 0.01f) continue;

        SDL_Color cur_col = C.current_line_color;
        if (C.rainbow)
            cur_col = hsv_to_rgb(std::fmod(time_s * C.rainbow_speed / 100.0f + i * 0.035f, 1.0f), 0.6f, 1.0f);
        if (C.dynamic_color) cur_col = mix_colors(cur_col, {255, 255, 255, 255}, S.bass * 0.6f * act);
        SDL_Color rest = is_past ? C.past_line_color : C.upcoming_line_color;
        bool line_hl = use_hl && timed && (int)i == cur && act > 0.02f;
        SDL_Color filled = mix_colors(rest, cur_col, line_hl ? 1.0f : act);

        float inact = C.inactive_scale / 100.0f;
        float scale = inact + (C.current_scale / 100.0f - inact) * act;
        int line_fs = (int)std::lround(fs * scale + act * C.pulse / 100.0f * S.bass * fs * 0.18f);
        bool bold = C.bold_all || (C.bold_current && act > 0.5f);

        int nl = (int)vls.size();
        std::vector<int> widths(nl);
        int total_w = 0;
        int fit_fs = line_fs;
        for (int guard = 0; guard < 24; ++guard) {
            total_w = 0;
            int widest = 0;
            for (int j = 0; j < nl; ++j) {
                widths[j] = measure_w(vls[j], fit_fs, bold);
                widest = std::max(widest, widths[j]);
                total_w += widths[j];
            }
            if (widest <= max_w || fit_fs <= std::max(8, fs / 2)) break;
            --fit_fs;
        }
        line_fs = fit_fs;
        int th_line = 0, tmp = 0;
        g_fonts.measure("Ag", line_fs, bold, tmp, th_line);

        float shift = C.focus_shift * act;
        float fill_w = progress * (float)total_w;
        float acc_w = 0;

        for (int j = 0; j < nl; ++j) {
            const std::string& txt = vls[j];
            int tw = widths[j];
            int x;
            if (C.alignment == "left")       x = tr.x + (int)shift;
            else if (C.alignment == "right") x = tr.x + tr.w - tw - (int)shift;
            else                             x = tr.x + (tr.w - tw) / 2;
            x = std::clamp(x, tr.x - 4, std::max(tr.x - 4, tr.x + tr.w - tw + 4));
            int y = (int)(top + j * (fh + vgap) + fh * 0.5f - th_line * 0.5f);
            if (timed && cur >= 0 && (int)i != cur)
                y += (int)(((int)i > cur ? 1 : -1) * (1.0f - act) * C.active_spread);
            if (y + th_line < panel.y || y > panel.y + panel.h) { acc_w += tw; continue; }

            if (C.current_pill && act > 0.05f) {
                SDL_Rect pill = {x - C.pill_pad, y - C.pill_pad / 2, tw + C.pill_pad * 2, th_line + C.pill_pad};
                draw_rounded_rect(r, pill, std::min(12, pill.h / 2),
                                  {cur_col.r, cur_col.g, cur_col.b,
                                   (Uint8)std::clamp((int)(a * act * C.pill_opacity * 2.55f), 0, 255)});
            }

            bool per_char = spacing != 0 || (C.wave > 0 && act > 0.05f);

            auto draw_run = [&](const std::string& s, int px, int py, SDL_Color col, float alpha,
                                size_t first_cp, bool wave_on) {
                if (alpha <= 0.01f) return;
                SDL_Color qc = quant_(col, (Uint8)std::clamp((int)(alpha * 255), 0, 255));
                if (!per_char) { g_fonts.render_alpha(r, s, px, py, qc, line_fs, bold); return; }
                auto parts = utf8_split_(s);
                int cx = px;
                for (size_t k = 0; k < parts.size(); ++k) {
                    int yo = 0;
                    if (wave_on && C.wave > 0)
                        yo = (int)std::lround(std::sin(time_s * 4.0f + (first_cp + k) * 0.55f) * C.wave * act);
                    g_fonts.render_alpha(r, parts[k], cx, py + yo, qc, line_fs, bold);
                    int cw, ch; g_fonts.measure(parts[k], line_fs, bold, cw, ch);
                    cx += cw + spacing;
                }
            };

            if (C.glow_radius > 0 && act > 0.05f) {
                SDL_Color gc = C.glow_match ? filled : C.glow_color;
                float ga = a * act * C.glow_opacity / 100.0f * 0.22f;
                for (int ring = 1; ring <= 2; ++ring) {
                    int rad = std::max(1, C.glow_radius * ring / 2);
                    for (int d = 0; d < 8; ++d) {
                        float ang = d * 0.785398f;
                        draw_run(txt, x + (int)std::lround(std::cos(ang) * rad),
                                 y + (int)std::lround(std::sin(ang) * rad), gc, ga, 0, false);
                    }
                }
            }
            if (C.outline_width > 0) {
                int w = C.outline_width;
                for (int d = 0; d < 8; ++d) {
                    float ang = d * 0.785398f;
                    draw_run(txt, x + (int)std::lround(std::cos(ang) * w),
                             y + (int)std::lround(std::sin(ang) * w), C.outline_color, a, 0, false);
                }
            }
            if (C.show_shadow && C.shadow_offset > 0)
                draw_run(txt, x + C.shadow_offset, y + C.shadow_offset, C.shadow_color,
                         a * C.shadow_opacity / 100.0f, 0, false);

            if (!line_hl) {
                draw_run(txt, x, y, filled, a, 0, true);
            } else {
                float frac = std::clamp((fill_w - acc_w) / (float)std::max(1, tw), 0.0f, 1.0f);
                if (C.highlight_mode == 1) {
                    draw_run(txt, x, y, rest, a, 0, true);
                    int cw = (int)(tw * frac);
                    if (cw > 0) {
                        SDL_Rect hc = {x - 6, y - 4, cw + 6, th_line + 8};
                        SDL_Rect inter;
                        if (SDL_IntersectRect(&hc, &pclip, &inter)) {
                            SDL_RenderSetClipRect(r, &inter);
                            draw_run(txt, x, y, filled, a, 0, true);
                            SDL_RenderSetClipRect(r, &pclip);
                        }
                    }
                } else {
                    auto parts = utf8_split_(txt);
                    size_t n = parts.size(), upto = 0;
                    if (C.highlight_mode == 2) {
                        upto = (size_t)std::ceil(frac * n);
                    } else {
                        size_t words = 1;
                        for (size_t k = 0; k < n; ++k) if (parts[k] == " ") ++words;
                        size_t want = (size_t)std::ceil(frac * words), seen = 0;
                        if (want >= words) upto = n;
                        else for (size_t k = 0; k < n; ++k) {
                            if (parts[k] == " ") { if (++seen >= want) break; }
                            upto = k + 1;
                        }
                    }
                    upto = std::min(upto, n);
                    std::string head, tail;
                    for (size_t k = 0; k < n; ++k) (k < upto ? head : tail) += parts[k];
                    int hw = measure_w(head, line_fs, bold);
                    if (!head.empty()) draw_run(head, x, y, filled, a, 0, true);
                    if (!tail.empty()) draw_run(tail, x + hw + (head.empty() ? 0 : spacing), y,
                                                rest, a, upto, true);
                }
            }
            acc_w += tw;
        }
    }

    if (interactive && C.show_hint && !timed) {
        g_fonts.render_alpha(r, "[wheel to scroll]", panel.x + 8, panel.y + panel.h - 18,
                             {140, 140, 160, 200}, 10, false);
    }
    restore_clip();
}

static void draw_lyric_line_colored_(SDL_Renderer* r, const std::string& line, int x, int y, int size) {
    static const std::regex ts_re(R"(^\[t?\d+:\d+(?:\.\d+)?\]$)");
    static const std::regex wd_re(R"(^\[w\d+:\d+(?:\.\d+)?\]$)");
    size_t run_start = 0;
    auto flush = [&](size_t end, SDL_Color col) {
        if (end <= run_start) return;
        int off = 0, d = 0;
        if (run_start > 0) g_fonts.measure(line.substr(0, run_start), size, false, off, d);
        g_fonts.render(r, line.substr(run_start, end - run_start), x + off, y, col, size, false);
        run_start = end;
    };
    size_t i = 0;
    while (i < line.size()) {
        if (line[i] == '[') {
            size_t j = line.find(']', i);
            if (j != std::string::npos) {
                flush(i, THEME.col_title);
                std::string tag = line.substr(i, j - i + 1);
                SDL_Color c = std::regex_match(tag, ts_re) ? THEME.col_time
                            : std::regex_match(tag, wd_re) ? THEME.col_word_tag
                                                           : THEME.col_tag;
                flush(j + 1, c);
                i = j + 1;
                continue;
            }
        }
        ++i;
    }
    flush(line.size(), THEME.col_title);
}

void LyricsEditor::draw_editor(SDL_Renderer* r, int w, int h) {
    if (!editor_open) return;
    SDL_Rect panel = centered_panel_(w, h, 800, 640);
    draw_fill_rect(r, panel, THEME.menu_bg);
    draw_outline_rect(r, panel, THEME.accent, 1);

    SDL_Rect tb = { panel.x, panel.y, panel.w, 34 };
    draw_fill_rect(r, tb, THEME.header_bg);
    g_fonts.render(r, "Lyrics Editor - " + basename_no_ext(impl_->editing_track_),
                   panel.x + 12, panel.y + 8, THEME.nowplaying, 13, true);

    SDL_Rect tb2 = { panel.x, panel.y + 34, panel.w, 34 };
    draw_fill_rect(r, tb2, THEME.sidebar);
    const char* labs[] = {"+ TS", "[MelRoms]", "-5s", "+5s", "Search", "DeDupe", "Options", "Tags v", "+ Word"};
    SDL_Color cols[] = {THEME.col_time, THEME.col_tag, THEME.text,
                        THEME.text, THEME.text, {150,220,255,255},
                        THEME.sidebar_accent, THEME.accent_green, THEME.col_word_tag};
    int bx = panel.x + 8;
    int tag_menu_x = panel.x + 8;
    for (int i = 0; i < 9; ++i) {
        int tw, th;
        g_fonts.measure(labs[i], 12, false, tw, th);
        SDL_Rect rr = { bx, tb2.y + 6, tw + 16, 22 };
        draw_fill_rect(r, rr, THEME.header_bg);
        g_fonts.render(r, labs[i], rr.x + 8, rr.y + 5, cols[i], 12, false);
        if (i == 7) tag_menu_x = rr.x;
        bx += rr.w + 6;
    }
    {
        int tw, th; g_fonts.measure("Save", 12, true, tw, th);
        SDL_Rect rr = { panel.x + panel.w - tw - 24, tb2.y + 6, tw + 16, 22 };
        draw_fill_rect(r, rr, {42, 42, 62, 255});
        g_fonts.render(r, "Save", rr.x + 8, rr.y + 5, {0,255,136,255}, 12, true);
    }

    SDL_Rect ed = { panel.x + 8, panel.y + 76, panel.w - 16, panel.h - 76 - 40 };
    draw_fill_rect(r, ed, THEME.bg);
    draw_outline_rect(r, ed, THEME.border, 1);

    const int EDITOR_FONT_SIZE = 12;
    const int line_h = 20;

    int visible_lines = ed.h / line_h - 1;
    if (visible_lines < 1) visible_lines = 1;

    int cursor_line = 0, cursor_col = 0;
    cursor_to_linecol_(impl_->text_buf_, impl_->cursor_, cursor_line, cursor_col);

    std::vector<std::string> lines;
    {
        std::istringstream ss(impl_->text_buf_);
        std::string l;
        while (std::getline(ss, l)) lines.push_back(l);
        if (impl_->text_buf_.empty() || impl_->text_buf_.back() == '\n')
            lines.push_back("");
    }

    if (cursor_line < impl_->scroll_) impl_->scroll_ = cursor_line;
    if (cursor_line >= impl_->scroll_ + visible_lines)
        impl_->scroll_ = cursor_line - visible_lines + 1;
    if (impl_->scroll_ < 0) impl_->scroll_ = 0;
    int total_lines = (int)lines.size();
    int max_scroll = std::max(0, total_lines - visible_lines);
    if (impl_->scroll_ > max_scroll) impl_->scroll_ = max_scroll;

    int sS = sel_start_(impl_->cursor_, impl_->selection_anchor);
    int sE = sel_end_(impl_->cursor_, impl_->selection_anchor);
    SDL_RenderSetClipRect(r, &ed);

    if (sS >= 0 && sE > sS) {
        int running = 0;
        for (int li = 0; li < (int)lines.size(); ++li) {
            int line_start = running;
            int line_end   = line_start + (int)lines[li].size();
            int ov_s = std::max(line_start, sS);
            int ov_e = std::min(line_end,   sE);
            if (ov_s < ov_e &&
                li >= impl_->scroll_ &&
                li <  impl_->scroll_ + visible_lines) {
                int col_start = ov_s - line_start;
                int col_end   = ov_e - line_start;
                int vi = li - impl_->scroll_;
                int y  = ed.y + 6 + vi * line_h;
                int x1_off = 0, x2_off = 0, dummy = 0;
                g_fonts.measure(lines[li].substr(0, col_start),
                                EDITOR_FONT_SIZE, false, x1_off, dummy);
                g_fonts.measure(lines[li].substr(0, col_end),
                                EDITOR_FONT_SIZE, false, x2_off, dummy);
                int x1 = ed.x + 10 + x1_off;
                int x2 = ed.x + 10 + x2_off;
                SDL_Rect sel = { x1, y, x2 - x1, line_h - 4 };
                draw_fill_rect(r, sel, {80, 120, 220, 130});
            }
            running = line_end + 1;
        }
    }

    for (int i = 0; i < visible_lines; ++i) {
        int li = impl_->scroll_ + i;
        if (li < 0 || li >= (int)lines.size()) continue;
        int y = ed.y + 6 + i * line_h;
        if (li == cursor_line)
            draw_fill_rect(r, {ed.x + 1, y - 2, ed.w - 2, line_h}, THEME.row_select);
        else if (li % 2) draw_fill_rect(r, {ed.x + 1, y - 2, ed.w - 2, line_h}, THEME.row_alt);
        draw_lyric_line_colored_(r, lines[li], ed.x + 10, y, EDITOR_FONT_SIZE);
    }

    if (impl_->cursor_visible &&
        cursor_line >= impl_->scroll_ &&
        cursor_line <  impl_->scroll_ + visible_lines &&
        cursor_line <  (int)lines.size()) {
        int vi = cursor_line - impl_->scroll_;
        int y  = ed.y + 6 + vi * line_h;
        int cw2 = 0, ch2 = 0;
        std::string prefix;
        if (cursor_col > 0)
            prefix = lines[cursor_line].substr(0, utf8_byte_offset_(lines[cursor_line], cursor_col));
        g_fonts.measure(prefix, EDITOR_FONT_SIZE, false, cw2, ch2);
        SDL_Rect cur = { ed.x + 10 + cw2, y, 2, line_h - 4 };
        draw_fill_rect(r, cur, THEME.nowplaying);
    }
    SDL_RenderSetClipRect(r, nullptr);
    if (impl_->tag_menu_open_) {
        int menu_w = 150, row_h = 22;
        int menu_x = std::min(tag_menu_x, panel.x + panel.w - menu_w - 4);
        int menu_y = tb2.y + tb2.h;
        SDL_Rect menu = {menu_x, menu_y, menu_w,
                         (int)LYRICS_SECTION_TAGS.size() * row_h + 8};
        draw_fill_rect(r, menu, THEME.menu_bg);
        draw_outline_rect(r, menu, THEME.border, 1);
        int mouse_x = 0, mouse_y = 0;
        SDL_GetMouseState(&mouse_x, &mouse_y);
        for (size_t i = 0; i < LYRICS_SECTION_TAGS.size(); ++i) {
            SDL_Rect row = {menu.x + 4, menu.y + 4 + (int)i * row_h,
                            menu.w - 8, row_h - 1};
            bool hover = mouse_x >= row.x && mouse_x < row.x + row.w &&
                         mouse_y >= row.y && mouse_y < row.y + row.h;
            if (hover) draw_fill_rect(r, row, THEME.menu_hover);
            g_fonts.render(r, "[" + LYRICS_SECTION_TAGS[i] + "]",
                           row.x + 8, row.y + 5,
                           hover ? THEME.accent_green : THEME.text, 11, false);
        }
    }

    SDL_Rect sb = { panel.x, panel.y + panel.h - 28, panel.w, 28 };
    draw_fill_rect(r, sb, THEME.header_bg);
    std::string status = impl_->dirty_ ? "* edited" : "saved";
    g_fonts.render(r, status, sb.x + 10, sb.y + 6, THEME.text_dim, 11, false);
    if (now_seconds() < impl_->toast_until_)
        g_fonts.render(r, impl_->toast_, sb.x + 120, sb.y + 6,
                       {0,255,136,255}, 11, false);
    g_fonts.render(r, "click to place cursor - drag to select - Ctrl+C/V/X/A - ESC to close",
                   sb.x + panel.w - 500, sb.y + 6, THEME.text_dim, 11, false);
}

void LyricsEditor::draw_search(SDL_Renderer* r, int w, int h) {
    if (!search_open) return;
    SDL_Rect panel = centered_panel_(w, h, 760, 540);
    draw_fill_rect(r, panel, THEME.menu_bg);
    draw_outline_rect(r, panel, THEME.accent, 1);

    SDL_Rect tb = { panel.x, panel.y, panel.w, 34 };
    draw_fill_rect(r, tb, THEME.header_bg);
    g_fonts.render(r, "Search Lyrics", panel.x + 12, panel.y + 8,
                   THEME.nowplaying, 13, true);


    std::string track_lbl = "Track: " + impl_->search_artist_ + " - " +
                            impl_->search_song_;
    std::string hash_lbl  = "Hash: " + track_hash_for_path(impl_->search_target_track_);
    g_fonts.render(r, track_lbl, panel.x + 12, panel.y + 42,
                   THEME.text_dim, 11, false, panel.w - 24);
    g_fonts.render(r, hash_lbl, panel.x + 12, panel.y + 56,
                   THEME.text_dim, 10, false, panel.w - 24);

    int y = panel.y + 78;
    g_fonts.render(r, "Artist:", panel.x + 20, y + 6, THEME.text, 12, false);
    SDL_Rect ar = { panel.x + 100, y, panel.w - 120, 26 };
    draw_fill_rect(r, ar, THEME.list_bg);
    draw_outline_rect(r, ar,
        impl_->search_focus == 0 ? THEME.accent_green : THEME.border,
        impl_->search_focus == 0 ? 2 : 1);
    g_fonts.render(r, impl_->search_artist_.empty() ? "..." : impl_->search_artist_,
                   ar.x + 6, ar.y + 6, THEME.text, 12, false);
    if (impl_->search_focus == 0) {
        int cw, ch;
        g_fonts.measure(impl_->search_artist_, 12, false, cw, ch);
        SDL_Rect cur = { ar.x + 6 + cw, ar.y + 5, 1, 16 };
        draw_fill_rect(r, cur, THEME.nowplaying);
    }

    y += 36;
    g_fonts.render(r, "Song:", panel.x + 20, y + 6, THEME.text, 12, false);
    SDL_Rect sr = { panel.x + 100, y, panel.w - 120, 26 };
    draw_fill_rect(r, sr, THEME.list_bg);
    draw_outline_rect(r, sr,
        impl_->search_focus == 1 ? THEME.accent_green : THEME.border,
        impl_->search_focus == 1 ? 2 : 1);
    g_fonts.render(r, impl_->search_song_.empty() ? "..." : impl_->search_song_,
                   sr.x + 6, sr.y + 6, THEME.text, 12, false);
    if (impl_->search_focus == 1) {
        int cw, ch;
        g_fonts.measure(impl_->search_song_, 12, false, cw, ch);
        SDL_Rect cur = { sr.x + 6 + cw, sr.y + 5, 1, 16 };
        draw_fill_rect(r, cur, THEME.nowplaying);
    }

    y += 34;
    SDL_Rect btn = { panel.x + 100, y, 110, 26 };
    draw_fill_rect(r, btn, THEME.header_bg);
    g_fonts.render(r, "Search", btn.x + 24, btn.y + 6, THEME.nowplaying, 12, true);

    SDL_Rect ob = { panel.x + 218, y, 150, 26 };
    draw_fill_rect(r, ob, THEME.header_bg);
    g_fonts.render(r, "Web Search", ob.x + 8, ob.y + 6, {100,200,255,255}, 12, true);

    std::string status;
    {
        std::lock_guard<std::mutex> lk(impl_->search_mutex_);
        status = impl_->search_status_;
    }
    g_fonts.render(r, status, panel.x + 380, y + 6,
                   THEME.text_dim, 11, false, panel.w - 400);

    y += 34;
    int results_h = std::max(64, panel.h - 182 - 50 - 100);
    SDL_Rect lr = { panel.x + 16, y, panel.w - 32, results_h };
    SDL_Rect preview = { lr.x, lr.y + lr.h + 8, lr.w,
                         std::max(1, panel.y + panel.h - 50 -
                                     (lr.y + lr.h + 8)) };
    draw_fill_rect(r, lr, THEME.bg);
    draw_outline_rect(r, lr, THEME.border, 1);
    draw_fill_rect(r, preview, THEME.list_bg);
    draw_outline_rect(r, preview, THEME.border, 1);

    SearchHit selected_hit;
    bool has_selected = false;
    {
        std::lock_guard<std::mutex> lk(impl_->search_mutex_);
        if (impl_->search_selected_ >= 0 &&
            impl_->search_selected_ < (int)impl_->search_results_.size()) {
            selected_hit = impl_->search_results_[impl_->search_selected_];
            has_selected = true;
        }
        SDL_RenderSetClipRect(r, &lr);
        int row_y = lr.y + 6 - impl_->search_scroll_ * 22;
        for (size_t i = 0; i < impl_->search_results_.size(); ++i) {
            auto& h = impl_->search_results_[i];
            int this_y = row_y + (int)i * 22;
            if (this_y + 20 < lr.y) continue;
            if (this_y > lr.y + lr.h - 12) break;
            if ((int)i == impl_->search_selected_) {
                SDL_Rect selected = {lr.x + 2, this_y - 1, lr.w - 4, 20};
                draw_fill_rect(r, selected, THEME.search_accent);
            }

            SDL_Color c = THEME.text;
            std::string prefix;
            if (h.is_local) {
                prefix = "[local] ";
                c = SDL_Color{120, 240, 180, 255};
            } else {
                prefix = "[" + h.source + "] ";
                c = h.synced ? THEME.accent_green : THEME.text;
            }
            std::string label = prefix + h.title;
            if (h.synced) label += "  [synced]";
            g_fonts.render(r, label, lr.x + 10, this_y, c, 12, false, lr.w - 20);
        }
        SDL_RenderSetClipRect(r, nullptr);
        if (impl_->search_results_.empty() && !impl_->search_busy_.load()) {
            g_fonts.render(r, "(no results yet - type a search term or click Search)",
                           lr.x + 10, lr.y + 6, THEME.text_dim, 12, false);
        }
        if (impl_->search_busy_.load()) {
            g_fonts.render(r, "(searching online...)",
                           lr.x + 10, lr.y + lr.h - 20, THEME.text_dim, 10, false);
        }
    }

    g_fonts.render(r, has_selected
                       ? selected_hit.title +
                           (selected_hit.synced ? "  [timestamped]" : "  [plain]")
                       : "Select a result to preview it.",
                   preview.x + 8, preview.y + 6,
                   has_selected ? THEME.text : THEME.text_dim, 11, true,
                   preview.w - 16);
    if (has_selected && selected_hit.source != "genius") {
        std::istringstream lines(strip_melroms_markers_(selected_hit.content));
        std::string line;
        int shown = 0;
        while (shown < 2 && std::getline(lines, line)) {
            line = trim(line);
            if (line.empty()) continue;
            g_fonts.render(r, line, preview.x + 8, preview.y + 25 + shown * 16,
                           THEME.text_dim, 10, false, preview.w - 16);
            ++shown;
        }
    } else if (has_selected) {
        g_fonts.render(r, "This result opens in your browser.",
                       preview.x + 8, preview.y + 25, THEME.text_dim, 10, false);
    }

    SDL_Rect apply_btn = { panel.x + panel.w - 210, panel.y + panel.h - 40, 110, 26 };
    draw_fill_rect(r, apply_btn, has_selected ? THEME.header_bg : THEME.list_bg);
    g_fonts.render(r, has_selected && selected_hit.source == "genius"
                        ? "Open Selected" : "Apply Selected",
                   apply_btn.x + 8, apply_btn.y + 6,
                   has_selected ? THEME.nowplaying : THEME.text_dim, 11, true);

    SDL_Rect close_btn = { panel.x + panel.w - 90, panel.y + panel.h - 40, 74, 26 };
    draw_fill_rect(r, close_btn, THEME.header_bg);
    g_fonts.render(r, "Close", close_btn.x + 12, close_btn.y + 6, THEME.text, 12, false);

    g_fonts.render(r, "Select to preview  -  Apply Selected saves lyrics",
                   panel.x + 16, panel.y + panel.h - 34, THEME.text_dim, 10, false);
}

void LyricsEditor::draw_options(SDL_Renderer* r, int w, int h) {
    if (!options_open) return;
    SDL_Rect panel = centered_panel_(w, h, 480, 620);
    draw_fill_rect(r, panel, THEME.menu_bg);
    draw_outline_rect(r, panel, THEME.accent, 1);
    SDL_Rect title = {panel.x, panel.y, panel.w, 38};
    draw_fill_rect(r, title, THEME.header_bg);
    g_fonts.render(r, "LYRICS OVERLAY", panel.x + 14, panel.y + 12,
                   THEME.accent, 13, true);
    SDL_RenderSetClipRect(r, &panel);

    const char* labels[] = {
        "X position", "Y position", "Width", "Height", "Font size",
        "Background opacity", "Shadow offset", "Alignment", "Background color",
        "Show shadow", "Auto-scroll", "Dynamic color", "Dynamic shadow"
    };
    auto number_value = [&](int row) {
        switch (row) {
            case 0: return std::to_string(config.x);
            case 1: return std::to_string(config.y);
            case 2: return std::to_string(config.width);
            case 3: return std::to_string(config.height);
            case 4: return std::to_string(config.font_size);
            case 5: return std::to_string(config.background_opacity);
            default: return std::to_string(config.shadow_offset);
        }
    };
    int right = panel.x + panel.w;
    int start_y = panel.y + 46;
    const int row_step = 32;
    for (int i = 0; i < 13; ++i) {
        SDL_Rect row = {panel.x + 12, start_y + i * row_step, panel.w - 24, 28};
        draw_fill_rect(r, row, THEME.list_bg);
        g_fonts.render(r, labels[i], row.x + 10, row.y + 8,
                       THEME.text, 11, false, row.w - 142);
        if (i < 7) {
            SDL_Rect minus = {right - 72, row.y + 4, 26, 20};
            SDL_Rect plus  = {right - 38, row.y + 4, 26, 20};
            draw_fill_rect(r, minus, THEME.header_bg);
            draw_fill_rect(r, plus, THEME.header_bg);
            g_fonts.render(r, "-", minus.x + 9, minus.y + 4, THEME.text, 12, true);
            g_fonts.render(r, "+", plus.x + 8, plus.y + 4, THEME.text, 12, true);
            g_fonts.render(r, number_value(i), right - 128, row.y + 8,
                           THEME.text, 11, true, 48);
        } else if (i == 7) {
            SDL_Rect value = {right - 104, row.y + 4, 92, 20};
            draw_fill_rect(r, value, THEME.header_bg);
            std::string align = config.alignment;
            std::transform(align.begin(), align.end(), align.begin(),
                           [](unsigned char c) { return (char)std::toupper(c); });
            g_fonts.render(r, align, value.x + 8, value.y + 4, THEME.text, 10, true);
        } else if (i == 8) {
            SDL_Rect swatch = {right - 46, row.y + 5, 28, 18};
            draw_fill_rect(r, swatch, config.background_color);
            draw_outline_rect(r, swatch, THEME.text_dim, 1);
        } else {
            bool enabled = i == 9 ? config.show_shadow
                         : i == 10 ? config.auto_scroll
                         : i == 11 ? config.dynamic_color
                                   : config.dynamic_shadow;
            SDL_Rect toggle = {right - 58, row.y + 4, 46, 20};
            draw_fill_rect(r, toggle, enabled ? THEME.accent_green : THEME.header_bg);
            g_fonts.render(r, enabled ? "ON" : "OFF", toggle.x + 9, toggle.y + 4,
                           enabled ? THEME.bg : THEME.text_dim, 10, true);
        }
    }
    SDL_RenderSetClipRect(r, nullptr);
    SDL_Rect close = {right - 74, panel.y + panel.h - 32, 58, 22};
    draw_fill_rect(r, close, THEME.header_bg);
    g_fonts.render(r, "Close", close.x + 12, close.y + 5, THEME.text, 10, true);
}

void LyricsEditor::toggle() {
    if (editor_open) close_editor();
    else             open_editor();
}
void LyricsEditor::open_editor() {
    editor_open = true;
    load_current_lyrics();
}
void LyricsEditor::close_editor() {
    if (impl_->dirty_ && !impl_->editing_track_.empty()) {
        save_to_track_(lyrics_folder(), impl_->editing_track_, impl_->text_buf_);
        impl_->dirty_ = false;
    }
    push_rpc_editing(false);
    editor_open = false;
}
void LyricsEditor::scroll_manual(int delta) {
    app_->lyrics_scroll_offset = std::max(0, app_->lyrics_scroll_offset + delta);
}

bool LyricsEditor::handle_event(const SDL_Event& e, int w, int h) {
    if (search_open) {
        if (e.type == SDL_TEXTINPUT) { on_text_input(e.text.text); return true; }
        if (e.type == SDL_KEYDOWN) {
            SDL_Keycode k = e.key.keysym.sym;
            Uint16 mod    = e.key.keysym.mod;
            if (k == SDLK_ESCAPE) { close_search(); return true; }
            if (k == SDLK_TAB)    { impl_->search_focus = 1 - impl_->search_focus; return true; }
            if (k == SDLK_BACKSPACE) {
                std::string* t = (impl_->search_focus == 0)
                               ? &impl_->search_artist_ : &impl_->search_song_;
                if (!t->empty()) t->erase(utf8_prev_offset_(*t, (int)t->size()));
                return true;
            }
            if (k == SDLK_v && (mod & KMOD_CTRL)) {
                std::string txt = normalize_newlines(FileDialog::clipboard_text());
                if (!txt.empty()) {
                    if (impl_->search_focus == 0) impl_->search_artist_ += txt;
                    else                          impl_->search_song_   += txt;
                }
                return true;
            }
            if (k == SDLK_RETURN) {
                perform_search(impl_->search_artist_, impl_->search_song_);
                return true;
            }
            return true;
        }
        if (e.type == SDL_MOUSEBUTTONDOWN && e.button.button == 1) {
            int mx = e.button.x, my = e.button.y;
            SDL_Rect panel = centered_panel_(w, h, 760, 540);
            SDL_Rect ar = { panel.x + 100, panel.y + 78, panel.w - 120, 26 };
            if (mx >= ar.x && mx < ar.x + ar.w && my >= ar.y && my < ar.y + ar.h) {
                impl_->search_focus = 0; return true;
            }
            SDL_Rect sr = { panel.x + 100, panel.y + 114, panel.w - 120, 26 };
            if (mx >= sr.x && mx < sr.x + sr.w && my >= sr.y && my < sr.y + sr.h) {
                impl_->search_focus = 1; return true;
            }
            SDL_Rect sbtn = { panel.x + 100, panel.y + 148, 110, 26 };
            if (mx >= sbtn.x && mx < sbtn.x + sbtn.w &&
                my >= sbtn.y && my < sbtn.y + sbtn.h) {
                perform_search(impl_->search_artist_, impl_->search_song_);
                return true;
            }
            SDL_Rect ob = { panel.x + 218, panel.y + 148, 150, 26 };
            if (mx >= ob.x && mx < ob.x + ob.w &&
                my >= ob.y && my < ob.y + ob.h) {
                std::string q = trim(impl_->search_artist_ + " " +
                                     impl_->search_song_);
                if (!q.empty())
                    open_url_in_browser("https://www.google.com/search?q=" +
                                         url_encode(q + " lyrics"));
                return true;
            }
            SDL_Rect apply_btn = { panel.x + panel.w - 210,
                                   panel.y + panel.h - 40, 110, 26 };
            if (mx >= apply_btn.x && mx < apply_btn.x + apply_btn.w &&
                my >= apply_btn.y && my < apply_btn.y + apply_btn.h) {
                int selected = -1;
                {
                    std::lock_guard<std::mutex> lk(impl_->search_mutex_);
                    selected = impl_->search_selected_;
                }
                if (selected >= 0) load_search_hit(selected);
                return true;
            }
            SDL_Rect close_btn = { panel.x + panel.w - 90, panel.y + panel.h - 40, 74, 26 };
            if (mx >= close_btn.x && mx < close_btn.x + close_btn.w &&
                my >= close_btn.y && my < close_btn.y + close_btn.h) {
                close_search(); return true;
            }
            int results_h = std::max(64, panel.h - 182 - 50 - 100);
            SDL_Rect lr = { panel.x + 16, panel.y + 182, panel.w - 32, results_h };
            if (mx >= lr.x && mx < lr.x + lr.w &&
                my >= lr.y && my < lr.y + lr.h) {
                int rel = my - lr.y - 6 + impl_->search_scroll_ * 22;
                int idx = rel / 22;
                std::lock_guard<std::mutex> lk(impl_->search_mutex_);
                if (idx >= 0 && idx < (int)impl_->search_results_.size()) {
                    impl_->search_selected_ = idx;
                    impl_->search_status_ = "Result selected; review the preview, then apply.";
                }
                return true;
            }
            return true;
        }
        if (e.type == SDL_MOUSEWHEEL) {
            int mx, my; SDL_GetMouseState(&mx, &my);
            SDL_Rect panel = centered_panel_(w, h, 760, 540);
            int results_h = std::max(64, panel.h - 182 - 50 - 100);
            SDL_Rect lr = { panel.x + 16, panel.y + 182, panel.w - 32, results_h };
            if (mx >= lr.x && mx < lr.x + lr.w &&
                my >= lr.y && my < lr.y + lr.h) {
                size_t n = 0;
                { std::lock_guard<std::mutex> lk(impl_->search_mutex_);
                  n = impl_->search_results_.size(); }
                int max_scroll = std::max(0, (int)n * 22 - lr.h);
                impl_->search_scroll_ = std::clamp(impl_->search_scroll_ - e.wheel.y * 3,
                                                   0, max_scroll / 22);
            }
            return true;
        }
        return false;
    }

    if (options_open) {
        if (e.type == SDL_KEYDOWN && e.key.keysym.sym == SDLK_ESCAPE) {
            options_open = false;
            config.save(config_path_);
            return true;
        }
        if (e.type == SDL_MOUSEBUTTONDOWN && e.button.button == 1) {
            SDL_Rect panel = centered_panel_(w, h, 480, 620);
            int mx = e.button.x, my = e.button.y;
            if (mx < panel.x || mx >= panel.x + panel.w ||
                my < panel.y || my >= panel.y + panel.h) return true;
            SDL_Rect close = {panel.x + panel.w - 74, panel.y + panel.h - 32, 58, 22};
            if (mx >= close.x && mx < close.x + close.w &&
                my >= close.y && my < close.y + close.h) {
                options_open = false;
                config.save(config_path_);
                return true;
            }
            int rows_y = panel.y + 46;
            if (my < rows_y || my >= rows_y + 13 * 32) return true;
            int row = (my - rows_y) / 32;
            if (row < 7) {
                int minus_x = panel.x + panel.w - 72;
                int plus_x = panel.x + panel.w - 38;
                int delta = (mx >= minus_x && mx < minus_x + 26) ? -1
                          : (mx >= plus_x && mx < plus_x + 26) ? 1 : 0;
                if (delta == 0) return true;
                switch (row) {
                    case 0: config.x = std::clamp(config.x + delta * 10, -1000, 1000); break;
                    case 1: config.y = std::clamp(config.y + delta * 10, -1000, 1000); break;
                    case 2: config.width = std::clamp(config.width + delta * 20, 80, 2000); break;
                    case 3: config.height = std::clamp(config.height + delta * 20, 60, 1600); break;
                    case 4: config.font_size = std::clamp(config.font_size + delta, 8, 72); break;
                    case 5: config.background_opacity = std::clamp(config.background_opacity + delta * 10, 0, 255); break;
                    case 6: config.shadow_offset = std::clamp(config.shadow_offset + delta, 0, 12); break;
                }
            } else if (row == 7) {
                static const char* alignments[] = {"left", "center", "right"};
                auto it = std::find(std::begin(alignments), std::end(alignments), config.alignment);
                size_t index = it == std::end(alignments) ? 1 : (size_t)(it - std::begin(alignments));
                config.alignment = alignments[(index + 1) % std::size(alignments)];
            } else if (row == 8) {
                static const SDL_Color backgrounds[] = {
                    {34, 34, 34, 255}, {12, 20, 30, 255},
                    {24, 12, 28, 255}, {8, 28, 24, 255}
                };
                auto it = std::find_if(std::begin(backgrounds), std::end(backgrounds),
                    [&](SDL_Color c) { return c.r == config.background_color.r &&
                                              c.g == config.background_color.g &&
                                              c.b == config.background_color.b; });
                size_t index = it == std::end(backgrounds) ? 0 : (size_t)(it - std::begin(backgrounds));
                config.background_color = backgrounds[(index + 1) % std::size(backgrounds)];
            } else if (row == 9) config.show_shadow = !config.show_shadow;
            else if (row == 10) config.auto_scroll = !config.auto_scroll;
            else if (row == 11) config.dynamic_color = !config.dynamic_color;
            else if (row == 12) config.dynamic_shadow = !config.dynamic_shadow;
            config.save(config_path_);
            if (app_) app_->needs_redraw = true;
            return true;
        }
        return true;
    }
    if (!editor_open) return false;

    SDL_Rect panel = centered_panel_(w, h, 800, 640);
    SDL_Rect ed    = { panel.x + 8, panel.y + 76,
                       panel.w - 16, panel.h - 76 - 40 };
    const int EDITOR_FONT_SIZE = 12;
    const int line_h = 20;

    auto cursor_from_mouse_ = [&](int mx, int my) -> int {
        if (mx < ed.x || mx >= ed.x + ed.w ||
            my < ed.y || my >= ed.y + ed.h) return -1;
        int line_in_view = (my - ed.y - 6) / line_h;
        if (line_in_view < 0) line_in_view = 0;
        int abs_line = line_in_view + impl_->scroll_;
        if (abs_line < 0) abs_line = 0;
        std::string line_text = get_line_text_(impl_->text_buf_, abs_line);
        int rel_x = mx - (ed.x + 10);
        if (rel_x < 0) rel_x = 0;
        int col = x_to_col_(line_text, rel_x, EDITOR_FONT_SIZE, false);
        int line_start = linecol_to_cursor_(impl_->text_buf_, abs_line, 0);
        return linecol_to_cursor_(impl_->text_buf_, abs_line, col);
    };

    if (e.type == SDL_TEXTINPUT) {
        on_text_input(e.text.text);
        return true;
    }

    if (e.type == SDL_KEYDOWN) {
        SDL_Keycode k = e.key.keysym.sym;
        Uint16 mod    = e.key.keysym.mod;

        if (k == SDLK_ESCAPE) {
            if (has_selection_(impl_->text_buf_, impl_->cursor_, impl_->selection_anchor)) {
                int s = sel_start_(impl_->cursor_, impl_->selection_anchor);
                impl_->cursor_ = s;
                impl_->selection_anchor = -1;
            } else {
                close_editor();
            }
            return true;
        }
        if (app_ && app_->prefs.matches("add_word_timestamp", k, mod)) { add_word_timestamp(); return true; }
        if (app_ && app_->prefs.matches("add_timestamp", k, mod)) { add_timestamp(); return true; }
        if (mod & KMOD_CTRL) {
            if (k == SDLK_a) {
                impl_->selection_anchor = 0;
                impl_->cursor_ = (int)impl_->text_buf_.size();
                return true;
            }
            if (k == SDLK_c) {
                if (has_selection_(impl_->text_buf_, impl_->cursor_, impl_->selection_anchor)) {
                    int s = sel_start_(impl_->cursor_, impl_->selection_anchor);
                    int e2 = sel_end_(impl_->cursor_, impl_->selection_anchor);
                    clipboard_set_text(impl_->text_buf_.substr(s, e2 - s));
                }
                return true;
            }
            if (k == SDLK_x) {
                if (has_selection_(impl_->text_buf_, impl_->cursor_, impl_->selection_anchor)) {
                    int s = sel_start_(impl_->cursor_, impl_->selection_anchor);
                    int e2 = sel_end_(impl_->cursor_, impl_->selection_anchor);
                    clipboard_set_text(impl_->text_buf_.substr(s, e2 - s));
                    impl_->text_buf_.erase(s, e2 - s);
                    impl_->cursor_ = s;
                    impl_->selection_anchor = -1;
                    impl_->dirty_ = true;
                    impl_->last_edit_time_ = now_seconds();
                }
                return true;
            }
            if (k == SDLK_v) {
                std::string txt = normalize_newlines(FileDialog::clipboard_text());
                if (!txt.empty()) {
                    if (has_selection_(impl_->text_buf_, impl_->cursor_, impl_->selection_anchor)) {
                        int s = sel_start_(impl_->cursor_, impl_->selection_anchor);
                        int e2 = sel_end_(impl_->cursor_, impl_->selection_anchor);
                        impl_->text_buf_.erase(s, e2 - s);
                        impl_->cursor_ = s;
                        impl_->selection_anchor = -1;
                    }
                    impl_->text_buf_.insert(impl_->cursor_, txt);
                    impl_->cursor_ += (int)txt.size();
                    impl_->dirty_ = true;
                    impl_->last_edit_time_ = now_seconds();
                }
                return true;
            }
            if (k == SDLK_s) { save_lyrics(false); return true; }
            if (k == SDLK_t) { add_timestamp(); return true; }
            if (k == SDLK_w) { add_word_timestamp(); return true; }
        }
        if (k == SDLK_BACKSPACE) {
            if (has_selection_(impl_->text_buf_, impl_->cursor_, impl_->selection_anchor)) {
                int s = sel_start_(impl_->cursor_, impl_->selection_anchor);
                int e2 = sel_end_(impl_->cursor_, impl_->selection_anchor);
                impl_->text_buf_.erase(s, e2 - s);
                impl_->cursor_ = s;
                impl_->selection_anchor = -1;
                impl_->dirty_ = true;
                impl_->last_edit_time_ = now_seconds();
            } else if (impl_->cursor_ > 0) {
                int previous = utf8_prev_offset_(impl_->text_buf_, impl_->cursor_);
                impl_->text_buf_.erase(previous, impl_->cursor_ - previous);
                impl_->cursor_ = previous;
                impl_->dirty_ = true;
                impl_->last_edit_time_ = now_seconds();
            }
            return true;
        }
        if (k == SDLK_DELETE) {
            if (has_selection_(impl_->text_buf_, impl_->cursor_, impl_->selection_anchor)) {
                int s = sel_start_(impl_->cursor_, impl_->selection_anchor);
                int e2 = sel_end_(impl_->cursor_, impl_->selection_anchor);
                impl_->text_buf_.erase(s, e2 - s);
                impl_->cursor_ = s;
                impl_->selection_anchor = -1;
                impl_->dirty_ = true;
                impl_->last_edit_time_ = now_seconds();
            } else if (impl_->cursor_ < (int)impl_->text_buf_.size()) {
                int next = utf8_next_offset_(impl_->text_buf_, impl_->cursor_);
                impl_->text_buf_.erase(impl_->cursor_, next - impl_->cursor_);
                impl_->dirty_ = true;
                impl_->last_edit_time_ = now_seconds();
            }
            return true;
        }
        if (k == SDLK_RETURN) {
            if (has_selection_(impl_->text_buf_, impl_->cursor_, impl_->selection_anchor)) {
                int s = sel_start_(impl_->cursor_, impl_->selection_anchor);
                int e2 = sel_end_(impl_->cursor_, impl_->selection_anchor);
                impl_->text_buf_.erase(s, e2 - s);
                impl_->cursor_ = s;
                impl_->selection_anchor = -1;
            }
            impl_->text_buf_.insert(impl_->cursor_, "\n");
            impl_->cursor_++;
            impl_->dirty_ = true;
            impl_->last_edit_time_ = now_seconds();
            return true;
        }
        if (k == SDLK_LEFT) {
            if (mod & KMOD_SHIFT) {
                if (impl_->selection_anchor < 0)
                    impl_->selection_anchor = impl_->cursor_;
                if (impl_->cursor_ > 0) impl_->cursor_--;
            } else {
                if (impl_->selection_anchor >= 0) {
                    impl_->cursor_ = std::min(impl_->cursor_, impl_->selection_anchor);
                    impl_->selection_anchor = -1;
                } else if (impl_->cursor_ > 0) {
                    impl_->cursor_ = utf8_prev_offset_(impl_->text_buf_, impl_->cursor_);
                }
            }
            return true;
        }
        if (k == SDLK_RIGHT) {
            if (mod & KMOD_SHIFT) {
                if (impl_->selection_anchor < 0)
                    impl_->selection_anchor = impl_->cursor_;
                if (impl_->cursor_ < (int)impl_->text_buf_.size())
                    impl_->cursor_++;
            } else {
                if (impl_->selection_anchor >= 0) {
                    impl_->cursor_ = std::max(impl_->cursor_, impl_->selection_anchor);
                    impl_->selection_anchor = -1;
                } else if (impl_->cursor_ < (int)impl_->text_buf_.size()) {
                    impl_->cursor_ = utf8_next_offset_(impl_->text_buf_, impl_->cursor_);
                }
            }
            return true;
        }
        if (k == SDLK_UP || k == SDLK_DOWN) {
            int line, col;
            cursor_to_linecol_(impl_->text_buf_, impl_->cursor_, line, col);
            if (mod & KMOD_SHIFT) {
                if (impl_->selection_anchor < 0)
                    impl_->selection_anchor = impl_->cursor_;
            } else {
                impl_->selection_anchor = -1;
            }
            if (k == SDLK_UP)  line--;
            if (k == SDLK_DOWN) line++;
            impl_->cursor_ = linecol_to_cursor_(impl_->text_buf_, line, col);
            return true;
        }
        if (k == SDLK_HOME) {
            int line, col;
            cursor_to_linecol_(impl_->text_buf_, impl_->cursor_, line, col);
            if (mod & KMOD_SHIFT && impl_->selection_anchor < 0)
                impl_->selection_anchor = impl_->cursor_;
            else if (!(mod & KMOD_SHIFT))
                impl_->selection_anchor = -1;
            impl_->cursor_ = linecol_to_cursor_(impl_->text_buf_, line, 0);
            return true;
        }
        if (k == SDLK_END) {
            int line, col;
            cursor_to_linecol_(impl_->text_buf_, impl_->cursor_, line, col);
            if (mod & KMOD_SHIFT && impl_->selection_anchor < 0)
                impl_->selection_anchor = impl_->cursor_;
            else if (!(mod & KMOD_SHIFT))
                impl_->selection_anchor = -1;
            impl_->cursor_ = linecol_to_cursor_(impl_->text_buf_, line, 99999);
            return true;
        }
        return true;
    }

    if (e.type == SDL_MOUSEBUTTONDOWN && e.button.button == 1) {
        int mx = e.button.x, my = e.button.y;
        if (mx < panel.x || mx >= panel.x + panel.w ||
            my < panel.y || my >= panel.y + panel.h) {
            return true;
        }
        SDL_Rect tb2 = { panel.x, panel.y + 34, panel.w, 34 };
        if (impl_->tag_menu_open_) {
            const char* tag_labs[] = {"+ TS", "[MelRoms]", "-5s", "+5s", "Search", "DeDupe", "Options", "Tags v"};
            int tag_x = panel.x + 8;
            for (int i = 0; i < 7; ++i) {
                int tw, th; g_fonts.measure(tag_labs[i], 12, false, tw, th);
                tag_x += tw + 16 + 6;
            }
            int menu_w = 150, row_h = 22;
            int menu_x = std::min(tag_x, panel.x + panel.w - menu_w - 4);
            SDL_Rect menu = {menu_x, tb2.y + tb2.h, menu_w,
                             (int)LYRICS_SECTION_TAGS.size() * row_h + 8};
            if (mx >= menu.x && mx < menu.x + menu.w &&
                my >= menu.y + 4 && my < menu.y + menu.h - 4) {
                size_t index = (size_t)((my - menu.y - 4) / row_h);
                if (index < LYRICS_SECTION_TAGS.size()) {
                    int line_start = impl_->cursor_;
                    while (line_start > 0 && impl_->text_buf_[line_start - 1] != '\n') line_start--;
                    int line_end = impl_->cursor_;
                    while (line_end < (int)impl_->text_buf_.size() && impl_->text_buf_[line_end] != '\n') line_end++;
                    std::string line = impl_->text_buf_.substr(line_start, line_end - line_start);
                    static const std::regex timestamp_prefix(R"(^\[t?\d+:\d+(?:\.\d+)?\]\s*)");
                    static const std::regex section_prefix(R"(^\[(?:intro|verse|pre-chorus|chorus|refrain|bridge|instrumental|solo|breakdown|build|drop|outro|spoken|ad-lib)\]\s*)", std::regex::icase);
                    std::smatch match;
                    std::string timestamp;
                    if (std::regex_search(line, match, timestamp_prefix) && match.position() == 0) {
                        timestamp = match.str();
                        line.erase(0, match.length());
                    }
                    if (std::regex_search(line, match, section_prefix) && match.position() == 0)
                        line.erase(0, match.length());
                    std::string tag = "[" + LYRICS_SECTION_TAGS[index] + "] ";
                    std::string updated = timestamp + tag + line;
                    impl_->text_buf_.replace(line_start, line_end - line_start, updated);
                    impl_->cursor_ = line_start + (int)timestamp.size() + (int)tag.size();
                    impl_->selection_anchor = -1;
                    impl_->dirty_ = true;
                    impl_->last_edit_time_ = now_seconds();
                    sync_lyrics_from_text();
                }
                impl_->tag_menu_open_ = false;
                return true;
            }
            impl_->tag_menu_open_ = false;
        }
        int bx = panel.x + 8;
        const char* labs[] = {"+ TS", "[MelRoms]", "-5s", "+5s", "Search", "DeDupe", "Options", "Tags v", "+ Word"};
        for (int i = 0; i < 9; ++i) {
            int tw, th; g_fonts.measure(labs[i], 12, false, tw, th);
            SDL_Rect rr = { bx, tb2.y + 6, tw + 16, 22 };
            if (mx >= rr.x && mx < rr.x + rr.w &&
                my >= rr.y && my < rr.y + rr.h) {
                switch (i) {
                    case 0: add_timestamp(); break;
                    case 1: wrap_melroms(); break;
                    case 2: if (app_) app_->skip_seconds(-5); break;
                    case 3: if (app_) app_->skip_seconds(5); break;
                    case 4: open_search(); break;
                    case 5: dedupe_lyrics(); break;
                    case 6: open_options(); break;
                    case 7: impl_->tag_menu_open_ = true; break;
                    case 8: add_word_timestamp(); break;
                }
                return true;
            }
            bx += rr.w + 6;
        }
        {
            int tw, th; g_fonts.measure("Save", 12, true, tw, th);
            SDL_Rect rr = { panel.x + panel.w - tw - 24, tb2.y + 6, tw + 16, 22 };
            if (mx >= rr.x && mx < rr.x + rr.w &&
                my >= rr.y && my < rr.y + rr.h) {
                save_lyrics(false);
                return true;
            }
        }
        int new_cursor = cursor_from_mouse_(mx, my);
        if (new_cursor >= 0) {
            Uint16 mod = SDL_GetModState();
            if (mod & KMOD_SHIFT) {
                if (impl_->selection_anchor < 0)
                    impl_->selection_anchor = impl_->cursor_;
                impl_->cursor_ = new_cursor;
            } else {
                impl_->cursor_ = new_cursor;
                impl_->selection_anchor = -1;
            }
            impl_->mouse_selecting = true;
            impl_->cursor_visible  = true;
            return true;
        }
        return true;
    }
    if (e.type == SDL_MOUSEBUTTONUP && e.button.button == 1) {
        impl_->mouse_selecting = false;
        return true;
    }
    if (e.type == SDL_MOUSEMOTION) {
        if (impl_->mouse_selecting) {
            int new_cursor = cursor_from_mouse_(e.motion.x, e.motion.y);
            if (new_cursor >= 0) {
                if (impl_->selection_anchor < 0)
                    impl_->selection_anchor = impl_->cursor_;
                impl_->cursor_ = new_cursor;
                impl_->cursor_visible = true;
            }
            return true;
        }
        return true;
    }
    if (e.type == SDL_MOUSEWHEEL) {
        int mx, my; SDL_GetMouseState(&mx, &my);
        if (mx >= panel.x && mx < panel.x + panel.w &&
            my >= panel.y && my < panel.y + panel.h) {
            impl_->scroll_ -= e.wheel.y * 3;
            if (impl_->scroll_ < 0) impl_->scroll_ = 0;
            int total = 1;
            for (char c : impl_->text_buf_) if (c == '\n') total++;
            int visible = ed.h / line_h - 1;
            if (visible < 1) visible = 1;
            int max_s = std::max(0, total - visible);
            if (impl_->scroll_ > max_s) impl_->scroll_ = max_s;
        }
        return true;
    }
    return true;
}

void LyricsEditor::on_text_input(const std::string& utf8) {
    if (search_open) {
        if (impl_->search_focus == 0) impl_->search_artist_ += utf8;
        else                          impl_->search_song_   += utf8;
        return;
    }
    if (editor_open) {
        if (has_selection_(impl_->text_buf_, impl_->cursor_, impl_->selection_anchor)) {
            int s = sel_start_(impl_->cursor_, impl_->selection_anchor);
            int e2 = sel_end_(impl_->cursor_, impl_->selection_anchor);
            impl_->text_buf_.erase(s, e2 - s);
            impl_->cursor_ = s;
            impl_->selection_anchor = -1;
        }
        impl_->text_buf_.insert(impl_->cursor_, utf8);
        impl_->cursor_ += (int)utf8.size();
        impl_->dirty_ = true;
        impl_->last_edit_time_ = now_seconds();
        impl_->cursor_visible  = true;
    }
}




struct PropertiesEditor::Impl {
    std::vector<Field> basic;
    std::vector<Field> extended;
    std::vector<Field> custom;
    std::string file_path;
    int  tab = 0;
    int  scroll = 0;
    int  focus_field = -1;
    std::vector<uint8_t> cover_bytes;
    SDL_Texture* cover_tex = nullptr;
    std::string status;
    ~Impl() { if (cover_tex) SDL_DestroyTexture(cover_tex); }
};

PropertiesEditor::PropertiesEditor() : impl_(new Impl) {}
PropertiesEditor::~PropertiesEditor() = default;

static void read_props_(PropertiesEditor::Impl* I, const std::string& path) {
    I->basic.clear(); I->extended.clear(); I->custom.clear();
    I->file_path = path;
    if (I->cover_tex) { SDL_DestroyTexture(I->cover_tex); I->cover_tex = nullptr; }
    I->cover_bytes.clear();

#ifdef _WIN32
    std::wstring wp = u8_to_w_(path);
    TagLib::FileRef f(wp.c_str());
#else
    TagLib::FileRef f(path.c_str());
#endif
    std::string sz;
    try { sz = format_size((int64_t)fs::file_size(U8P_(path))); } catch (...) { sz = "?"; }
    TagLib::PropertyMap pm0;
    if (!f.isNull() && f.file()) pm0 = f.file()->properties();
    auto pget = [&](const std::string& k) -> std::string {
        auto it = pm0.find(k);
        if (it == pm0.end() || it->second.isEmpty()) return "";
        return it->second.front().to8Bit(true);
    };
    auto add = [&](std::vector<PropertiesEditor::Field>& v,
                   const std::string& label, const std::string& key,
                   const std::string& val) {
        v.push_back({label, key, val});
    };
    std::string title, artist, album, date, genre, track, disc;
    if (!f.isNull() && f.tag()) {
        auto t = f.tag();
        title  = t->title().to8Bit(true);
        artist = t->artist().to8Bit(true);
        album  = t->album().to8Bit(true);
        genre  = t->genre().to8Bit(true);
        if (t->year() > 0) date = std::to_string(t->year());
        if (t->track() > 0) track = std::to_string(t->track());
    }
    if (title.empty())  title  = pget("TITLE");
    if (artist.empty()) artist = pget("ARTIST");
    if (album.empty())  album  = pget("ALBUM");
    if (genre.empty())  genre  = pget("GENRE");
    if (date.empty())   date   = pget("DATE");
    if (track.empty())  track  = pget("TRACKNUMBER");
    disc = pget("DISCNUMBER");
    add(I->basic, "Title:",  "TITLE",  title);
    add(I->basic, "Artist:", "ARTIST", artist);
    add(I->basic, "Album:",  "ALBUM",  album);
    add(I->basic, "Year:",   "DATE",   date);
    add(I->basic, "Genre:",  "GENRE",  genre);
    add(I->basic, "Track:",  "TRACKNUMBER", track);
    add(I->basic, "Disc:",   "DISCNUMBER",  disc);

    if (!f.isNull() && f.file()) {
        auto pm = f.file()->properties();
        auto get = [&](const std::string& k) -> std::string {
            auto it = pm.find(k);
            if (it == pm.end()) return "";
            if (it->second.isEmpty()) return "";
            return it->second.front().to8Bit(true);
        };
        add(I->extended, "Composer:",       "COMPOSER",     get("COMPOSER"));
        add(I->extended, "Conductor:",      "CONDUCTOR",    get("CONDUCTOR"));
        add(I->extended, "Album Artist:",   "ALBUMARTIST",  get("ALBUMARTIST"));
        add(I->extended, "Lyricist:",       "LYRICIST",     get("LYRICIST"));
        add(I->extended, "Copyright:",      "COPYRIGHT",    get("COPYRIGHT"));
        add(I->extended, "Encoder:",        "ENCODEDBY",    get("ENCODEDBY"));
        add(I->extended, "Comment:",        "COMMENT",
            !get("COMMENT").empty() ? get("COMMENT")
                : (f.tag() ? f.tag()->comment().to8Bit(true) : std::string()));
        add(I->extended, "Publisher:",      "LABEL",        get("LABEL"));
        add(I->extended, "BPM:",            "BPM",          get("BPM"));
        add(I->extended, "ISRC:",           "ISRC",         get("ISRC"));
        add(I->extended, "Mood:",           "MOOD",         get("MOOD"));
        add(I->extended, "Media:",          "MEDIA",        get("MEDIA"));
        add(I->extended, "Catalog #:",      "CATALOGNUMBER",get("CATALOGNUMBER"));
        add(I->extended, "Release Country:", "RELEASECOUNTRY", get("RELEASECOUNTRY"));
        add(I->extended, "Album Sort:",     "ALBUMSORT",    get("ALBUMSORT"));
        add(I->extended, "Artist Sort:",    "ARTISTSORT",   get("ARTISTSORT"));
        add(I->extended, "Title Sort:",     "TITLESORT",    get("TITLESORT"));
        add(I->extended, "Composer Sort:",  "COMPOSERSORT", get("COMPOSERSORT"));
        add(I->extended, "Disc Subtitle:",  "DISCSUBTITLE", get("DISCSUBTITLE"));
        add(I->extended, "Remixer:",        "REMIXER",      get("REMIXER"));
        add(I->extended, "Grouping:",       "GROUPING",     get("GROUPING"));
        add(I->extended, "Compilation:",    "COMPILATION",  get("COMPILATION"));
    }
    I->status = "File: " + path + "   (" + sz + ")";
}

void PropertiesEditor::open(const std::string& file_path) {
    if (!fs::exists(U8P_(file_path))) { impl_->status = "File not found"; return; }
    read_props_(impl_.get(), file_path);
    open_ = true;
}

void PropertiesEditor::close() { open_ = false; }

static void save_props_(PropertiesEditor::Impl* I) {
    if (I->file_path.empty()) return;
#ifdef _WIN32
    std::wstring wp = u8_to_w_(I->file_path);
    TagLib::FileRef f(wp.c_str());
#else
    TagLib::FileRef f(I->file_path.c_str());
#endif
    if (f.isNull()) return;
    auto t = f.tag();
    if (!t) return;
    for (auto& b : I->basic) {
        std::string v = b.value;
        if      (b.key == "TITLE")  t->setTitle(TagLib::String(v, TagLib::String::UTF8));
        else if (b.key == "ARTIST") t->setArtist(TagLib::String(v, TagLib::String::UTF8));
        else if (b.key == "ALBUM")  t->setAlbum(TagLib::String(v, TagLib::String::UTF8));
        else if (b.key == "GENRE")  t->setGenre(TagLib::String(v, TagLib::String::UTF8));
        else if (b.key == "DATE")   { try { t->setYear(std::stoi(v)); } catch (...) {} }
        else if (b.key == "TRACKNUMBER") { try { t->setTrack(std::stoi(v)); } catch (...) {} }
    }
    auto pm = f.file()->properties();
    for (auto& b : I->basic) {
        if (b.key != "DISCNUMBER") continue;
        TagLib::StringList lst;
        if (!b.value.empty()) lst.append(TagLib::String(b.value, TagLib::String::UTF8));
        pm.replace("DISCNUMBER", lst);
    }
    for (auto& c : I->custom) {
        TagLib::StringList lst;
        lst.append(TagLib::String(c.value, TagLib::String::UTF8));
        pm.replace(c.key.c_str(), lst);
    }
    f.file()->setProperties(pm);
    f.save();
    I->status = "Saved.";
}

void PropertiesEditor::draw(SDL_Renderer* r, int w, int h) {
    if (!open_) return;
    SDL_Rect panel = { (w - 820) / 2, (h - 700) / 2, 820, 700 };
    draw_panel(r, panel, 12, {15, 15, 20, 248}, {70, 70, 100, 255});

    SDL_Rect tb = { panel.x, panel.y, panel.w, 34 };
    draw_fill_rect(r, tb, {26, 26, 30, 255});
    g_fonts.render(r, "Edit Properties - " + basename_no_ext(impl_->file_path),
                   panel.x + 12, panel.y + 8, THEME.nowplaying, 13, true);

    const char* tabs[] = {"Basic Info", "Extended Tags", "Cover Art"};
    int tx = panel.x + 12;
    for (int i = 0; i < 3; ++i) {
        int tw, th; g_fonts.measure(tabs[i], 12, false, tw, th);
        SDL_Rect tr = { tx, panel.y + 40, tw + 20, 24 };
        SDL_Color bg = (impl_->tab == i) ? SDL_Color{60,40,80,255} : SDL_Color{30,30,40,255};
        draw_fill_rect(r, tr, bg);
        g_fonts.render(r, tabs[i], tr.x + 10, tr.y + 5,
                       impl_->tab == i ? THEME.nowplaying : THEME.text, 12, false);
        tx += tr.w + 4;
    }

    int y = panel.y + 80;
    auto draw_rows = [&](std::vector<PropertiesEditor::Field>& rows) {
        for (size_t i = 0; i < rows.size(); ++i) {
            int ry = y + (int)i * 26 - impl_->scroll * 26;
            if (ry < panel.y + 76 || ry > panel.y + panel.h - 60) continue;
            g_fonts.render(r, rows[i].label, panel.x + 20, ry + 4, THEME.text, 12, false);
            SDL_Rect fr = { panel.x + 180, ry, panel.w - 200, 24 };
            SDL_Color bg = (impl_->focus_field == (int)i) ? SDL_Color{60,40,80,255}
                                                          : SDL_Color{30,30,40,255};
            draw_fill_rect(r, fr, bg);
            draw_outline_rect(r, fr, {60,60,70,255}, 1);
            g_fonts.render(r, rows[i].value, fr.x + 6, fr.y + 5, THEME.text, 12, false);
        }
    };
    if      (impl_->tab == 0) draw_rows(impl_->basic);
    else if (impl_->tab == 1) draw_rows(impl_->extended);
    else {
        SDL_Rect cr = { panel.x + 20, y, 300, 300 };
        draw_fill_rect(r, cr, {30,30,40,255});
        if (impl_->cover_tex) {
            SDL_Rect dst = { cr.x + 50, cr.y + 50, 200, 200 };
            SDL_RenderCopy(r, impl_->cover_tex, nullptr, &dst);
        } else {
            g_fonts.render(r, "(no cover art)", cr.x + 90, cr.y + 140,
                           THEME.text_dim, 12, false);
        }
        SDL_Rect b1 = { cr.x, cr.y + 320, 140, 26 };
        draw_fill_rect(r, b1, {42,42,62,255});
        g_fonts.render(r, "Select Cover...", b1.x + 8, b1.y + 6, THEME.nowplaying, 12, false);
        SDL_Rect b2 = { cr.x + 160, cr.y + 320, 140, 26 };
        draw_fill_rect(r, b2, {42,42,62,255});
        g_fonts.render(r, "Clear Cover", b2.x + 8, b2.y + 6, {255,107,107,255}, 12, false);
    }

    g_fonts.render(r, impl_->status, panel.x + 20, panel.y + panel.h - 34,
                   THEME.text_dim, 11, false);

    SDL_Rect save_btn = { panel.x + panel.w - 220, panel.y + panel.h - 40, 100, 28 };
    draw_fill_rect(r, save_btn, {42,42,62,255});
    g_fonts.render(r, "Save", save_btn.x + 20, save_btn.y + 6, {0,255,136,255}, 12, true);

    SDL_Rect close_btn = { panel.x + panel.w - 110, panel.y + panel.h - 40, 100, 28 };
    draw_fill_rect(r, close_btn, {42,42,62,255});
    g_fonts.render(r, "Close", close_btn.x + 26, close_btn.y + 6, THEME.text, 12, false);
}

bool PropertiesEditor::handle_event(const SDL_Event& e, int w, int h) {
    if (!open_) return false;
    if (e.type == SDL_KEYDOWN && e.key.keysym.sym == SDLK_ESCAPE) {
        close(); return true;
    }
    if (e.type == SDL_MOUSEBUTTONDOWN && e.button.button == 1) {
        int mx = e.button.x, my = e.button.y;
        SDL_Rect panel = { (w - 820) / 2, (h - 700) / 2, 820, 700 };
        if (mx < panel.x || mx > panel.x + panel.w ||
            my < panel.y || my > panel.y + panel.h) {
            close(); return true;
        }
        int tx = panel.x + 12;
        const char* tabs[] = {"Basic Info", "Extended Tags", "Cover Art"};
        for (int i = 0; i < 3; ++i) {
            int tw, th; g_fonts.measure(tabs[i], 12, false, tw, th);
            SDL_Rect tr = { tx, panel.y + 40, tw + 20, 24 };
            if (mx >= tr.x && mx < tr.x + tr.w && my >= tr.y && my < tr.y + tr.h) {
                impl_->tab = i; impl_->scroll = 0; return true;
            }
            tx += tr.w + 4;
        }
        SDL_Rect save_btn = { panel.x + panel.w - 220, panel.y + panel.h - 40, 100, 28 };
        if (mx >= save_btn.x && mx < save_btn.x + save_btn.w &&
            my >= save_btn.y && my < save_btn.y + save_btn.h) {
            save_props_(impl_.get()); return true;
        }
        SDL_Rect close_btn = { panel.x + panel.w - 110, panel.y + panel.h - 40, 100, 28 };
        if (mx >= close_btn.x && mx < close_btn.x + close_btn.w &&
            my >= close_btn.y && my < close_btn.y + close_btn.h) {
            close(); return true;
        }
        if (impl_->tab == 2) {
            SDL_Rect cr = { panel.x + 20, panel.y + 80, 300, 300 };
            SDL_Rect b1 = { cr.x, cr.y + 320, 140, 26 };
            if (mx >= b1.x && mx < b1.x + b1.w && my >= b1.y && my < b1.y + b1.h) {
                std::string path = FileDialog::open_file("Select Cover Image",
                    "Images\0*.jpg;*.jpeg;*.png;*.bmp;*.gif\0All\0*.*\0");
                if (!path.empty()) {
                    try {
                        std::ifstream ff(path, std::ios::binary);
                        impl_->cover_bytes.assign(std::istreambuf_iterator<char>(ff), {});
                        SDL_RWops* rw = SDL_RWFromConstMem(impl_->cover_bytes.data(),
                                                          (int)impl_->cover_bytes.size());
                        SDL_Surface* s = IMG_Load_RW(rw, 1);
                        if (s) {
                            if (impl_->cover_tex) SDL_DestroyTexture(impl_->cover_tex);
                            impl_->cover_tex = SDL_CreateTextureFromSurface(g_renderer, s);
                            SDL_FreeSurface(s);
                        }
                    } catch (...) {}
                }
                return true;
            }
            SDL_Rect b2 = { cr.x + 160, cr.y + 320, 140, 26 };
            if (mx >= b2.x && mx < b2.x + b2.w && my >= b2.y && my < b2.y + b2.h) {
                if (impl_->cover_tex) {
                    SDL_DestroyTexture(impl_->cover_tex);
                    impl_->cover_tex = nullptr;
                }
                impl_->cover_bytes.clear();
                return true;
            }
        }
        return true;
    }
    if (e.type == SDL_MOUSEWHEEL) {
        impl_->scroll -= e.wheel.y;
        if (impl_->scroll < 0) impl_->scroll = 0;
        return true;
    }
    return true;
}

void PropertiesEditor::on_text_input(const std::string& utf8) {
    if (impl_->focus_field < 0) return;
    auto& rows = (impl_->tab == 0) ? impl_->basic : impl_->extended;
    if (impl_->focus_field < (int)rows.size()) {
        rows[impl_->focus_field].value += utf8;
    }
}




void Preferences::set_defaults() {
    auto kb = [](int key, int mods=0){
        Keybind k; k.key=key; k.mods=mods; k.used=true; return k;
    };
    keybinds.clear();
    keybinds["play_pause"]           = kb(SDLK_SPACE);
    keybinds["next_track"]           = kb(SDLK_n);
    keybinds["prev_track"]           = kb(SDLK_p);
    keybinds["volume_up"]            = kb(SDLK_UP);
    keybinds["volume_down"]          = kb(SDLK_DOWN);
    keybinds["skip_forward"]         = kb(SDLK_RIGHT);
    keybinds["skip_backward"]        = kb(SDLK_LEFT);
    keybinds["toggle_visualizer"]    = kb(SDLK_v, KMOD_CTRL);
    keybinds["toggle_search"]        = kb(SDLK_f, KMOD_CTRL);
    keybinds["add_timestamp"]        = kb(SDLK_t, KMOD_CTRL);
    keybinds["add_word_timestamp"]   = kb(SDLK_w, KMOD_CTRL);
    keybinds["toggle_video_display"] = kb(SDLK_m, KMOD_CTRL);
    visualizer_fps = 60;
}
const std::vector<ThemeField>& theme_fields() {
    static const std::vector<ThemeField> f = {
        {"bg", "Window background", &Theme::bg},
        {"sidebar", "Sidebar / panels", &Theme::sidebar},
        {"list_bg", "List background", &Theme::list_bg},
        {"header_bg", "Header bars", &Theme::header_bg},
        {"menu_bg", "Menus and dialogs", &Theme::menu_bg},
        {"border", "Borders", &Theme::border},
        {"text", "Main text", &Theme::text},
        {"text_dim", "Dim text", &Theme::text_dim},
        {"accent", "Accent / selection", &Theme::accent},
        {"accent_light", "Accent (light)", &Theme::accent_light},
        {"accent_green", "Success / toggle on", &Theme::accent_green},
        {"nowplaying", "Now playing", &Theme::nowplaying},
        {"blurple", "Buttons and hover", &Theme::blurple},
        {"sidebar_accent", "Section headings", &Theme::sidebar_accent},
        {"search_accent", "Queued / search", &Theme::search_accent},
        {"col_title", "List: title", &Theme::col_title},
        {"col_artist", "List: artist", &Theme::col_artist},
        {"col_album", "List: album", &Theme::col_album},
        {"col_time", "List: time / lyric stamp", &Theme::col_time},
        {"col_number", "List: row numbers", &Theme::col_number},
        {"col_tag", "Lyric editor: tags", &Theme::col_tag},
        {"col_word_tag", "Lyric editor: word stamps", &Theme::col_word_tag},
        {"row_alt", "Alternate row stripe", &Theme::row_alt},
        {"row_line", "Row divider lines", &Theme::row_line},
        {"row_select", "Selected row", &Theme::row_select},
    };
    return f;
}

void Preferences::load_config() {
    std::string home = get_env("USERPROFILE");
    if (home.empty()) home = get_env("HOME");
    if (home.empty()) home = ".";
    config_path = join_path(home, ".melroms_config.json");
    set_defaults();
    try {
        if (!fs::exists(config_path)) { save_config(); return; }
        std::ifstream f(config_path);
        json j; f >> j;
        for (auto& [k, v] : j.items()) {
            if (k == "youtube_download_folder") {
                yt_folder = v.get<std::string>();
                continue;
            }
            if (k == "library_path") {
                library_path = v.get<std::string>();
                continue;
            }
            if (k == "library_folders" && v.is_array()) {
                library_folders.clear();
                for (const auto& folder : v)
                    if (folder.is_string()) library_folders.push_back(folder.get<std::string>());
                continue;
            }
            if (k == "library_excluded_folders" && v.is_array()) {
                library_excluded_folders.clear();
                for (const auto& folder : v)
                    if (folder.is_string()) library_excluded_folders.push_back(folder.get<std::string>());
                continue;
            }
            if (k == "cookies_path") {
                cookies_path = v.get<std::string>();
                continue;
            }
            if (k == "layout" && v.is_object()) {
                layout_custom = v.value("custom", false);
                layout_snap = v.value("snap", true);
                lyrics_detached = v.value("lyrics_detached", false);
                if (v.contains("rects") && v["rects"].is_array()) {
                    for (size_t i = 0; i < v["rects"].size() && i < (size_t)PN_COUNT; ++i) {
                        auto& a = v["rects"][i];
                        if (!a.is_array() || a.size() < 4) continue;
                        for (int q = 0; q < 4; ++q) panel_rect[i][q] = a[q].get<float>();
                    }
                }
                if (v.contains("hidden") && v["hidden"].is_array()) {
                    for (size_t i = 0; i < v["hidden"].size() && i < (size_t)PN_COUNT; ++i)
                        if (v["hidden"][i].is_boolean()) panel_hidden[i] = v["hidden"][i].get<bool>();
                }
                continue;
            }
            if (k == "visualizer_fps") {
                if (v.is_number_integer()) {
                    int fps = v.get<int>();
                    if (fps == 0 || fps == 30 || fps == 60 || fps == 90 ||
                        fps == 120 || fps == 180) visualizer_fps = fps;
                }
                continue;
            }
            auto geti = [&](const char* n, int& dst, int lo, int hi) {
                if (k != n) return false;
                if (v.is_number_integer()) dst = std::clamp(v.get<int>(), lo, hi);
                return true;
            };
            auto getb = [&](const char* n, bool& dst) {
                if (k != n) return false;
                if (v.is_boolean()) dst = v.get<bool>();
                return true;
            };
            if (geti("library_grouping", library_grouping, 0, 4) ||
                getb("library_include_root", library_include_root) ||
                getb("library_recursive", library_recursive) ||
                geti("art_opacity", art_opacity, 0, 100) ||
                geti("video_opacity", video_opacity, 0, 100) ||
                geti("art_dim", art_dim, 0, 100) ||
                geti("vis_opacity", vis_opacity, 0, 100) ||
                geti("vis_sensitivity", vis_sensitivity, 20, 300) ||
                geti("vis_cycle_seconds", vis_cycle_seconds, 0, 3600) ||
                geti("click_volume", click_volume, 0, 100) ||
                geti("ui_scale", ui_scale, 50, 200) ||
                geti("vis_bg_opacity", vis_bg_opacity, 5, 100) ||
                geti("seek_style", seek_style, 0, 1) || geti("seek_amp", seek_amp, 0, 100) ||
                geti("seek_speed", seek_speed, 5, 200) || geti("seek_height", seek_height, 6, 40) ||
                geti("seek_rgb_a", seek_rgb_a, 0, 0xFFFFFF) || geti("seek_rgb_b", seek_rgb_b, 0, 0xFFFFFF) ||
                geti("vol_style", vol_style, 0, 1) || geti("vol_width", vol_width, 50, 200) ||
                geti("timer_size", timer_size, 9, 24) || geti("btn_scale", btn_scale, 70, 160) ||
                geti("ui_anim_speed", ui_anim_speed, 5, 200) ||
                getb("vis_background", vis_background) || getb("seek_react", seek_react) ||
                getb("seek_custom_colors", seek_custom_colors) || getb("show_timer", show_timer) ||
                getb("show_volume", show_volume) || getb("show_skip", show_skip) ||
                getb("ui_anim", ui_anim) ||
                getb("ui_auto_scale", ui_auto_scale) ||
                getb("vis_scanlines", vis_scanlines) ||
                getb("vis_logo", vis_logo) ||
                getb("vis_auto_cycle", vis_auto_cycle)) continue;
            if (k.rfind("theme_", 0) == 0) {
                if (v.is_array() && v.size() >= 3) {
                    for (auto& tf : theme_fields())
                        if (k == std::string("theme_") + tf.key) {
                            SDL_Color& c = THEME.*(tf.member);
                            c.r = (Uint8)std::clamp(v[0].get<int>(), 0, 255);
                            c.g = (Uint8)std::clamp(v[1].get<int>(), 0, 255);
                            c.b = (Uint8)std::clamp(v[2].get<int>(), 0, 255);
                            if (v.size() >= 4) c.a = (Uint8)std::clamp(v[3].get<int>(), 0, 255);
                        }
                }
                continue;
            }
            if (!keybinds.count(k)) continue;
            if (v.is_array() && v.size() == 2) {
                keybinds[k].key  = v[0].get<int>();
                keybinds[k].mods = v[1].get<int>();
            } else if (v.is_number_integer()) {
                keybinds[k].key = v.get<int>();
                keybinds[k].mods = 0;
            }
        }
    } catch (...) { set_defaults(); }
}
void Preferences::save_config() {
    try {
        json j;
        for (auto& [k, v] : keybinds) {
            if (v.mods) j[k] = json::array({v.key, v.mods});
            else        j[k] = v.key;
        }
        if (!yt_folder.empty())      j["youtube_download_folder"] = yt_folder;
        if (!library_path.empty())   j["library_path"] = library_path;
        j["library_folders"] = library_folders;
        j["library_excluded_folders"] = library_excluded_folders;
        j["library_include_root"] = library_include_root;
        j["library_recursive"] = library_recursive;
        j["library_grouping"] = library_grouping;
        if (!cookies_path.empty())   j["cookies_path"] = cookies_path;
        j["visualizer_fps"] = visualizer_fps;
        j["art_opacity"] = art_opacity; j["video_opacity"] = video_opacity;
        j["art_dim"] = art_dim; j["vis_opacity"] = vis_opacity;
        j["vis_sensitivity"] = vis_sensitivity; j["vis_cycle_seconds"] = vis_cycle_seconds;
        j["vis_scanlines"] = vis_scanlines; j["vis_logo"] = vis_logo;
        j["vis_auto_cycle"] = vis_auto_cycle;
        j["click_volume"] = click_volume; j["ui_scale"] = ui_scale;
        j["ui_auto_scale"] = ui_auto_scale;
        j["vis_background"] = vis_background; j["vis_bg_opacity"] = vis_bg_opacity;
        j["seek_style"] = seek_style; j["seek_amp"] = seek_amp; j["seek_speed"] = seek_speed;
        j["seek_height"] = seek_height; j["seek_react"] = seek_react;
        j["seek_custom_colors"] = seek_custom_colors;
        j["seek_rgb_a"] = seek_rgb_a; j["seek_rgb_b"] = seek_rgb_b;
        j["vol_style"] = vol_style; j["vol_width"] = vol_width;
        j["show_timer"] = show_timer; j["show_volume"] = show_volume; j["show_skip"] = show_skip;
        j["timer_size"] = timer_size; j["btn_scale"] = btn_scale;
        j["ui_anim"] = ui_anim; j["ui_anim_speed"] = ui_anim_speed;
        {
            json lay = json::object();
            lay["custom"] = layout_custom; lay["snap"] = layout_snap;
            lay["lyrics_detached"] = lyrics_detached;
            lay["rects"] = json::array(); lay["hidden"] = json::array();
            for (int i = 0; i < PN_COUNT; ++i) {
                lay["rects"].push_back(json::array({panel_rect[i][0], panel_rect[i][1],
                                                    panel_rect[i][2], panel_rect[i][3]}));
                lay["hidden"].push_back(panel_hidden[i]);
            }
            j["layout"] = lay;
        }
        {
            const Theme def{};
            for (auto& tf : theme_fields()) {
                const SDL_Color& c = THEME.*(tf.member);
                const SDL_Color& d = def.*(tf.member);
                if (c.r == d.r && c.g == d.g && c.b == d.b && c.a == d.a) continue;
                j[std::string("theme_") + tf.key] = json::array({c.r, c.g, c.b, c.a});
            }
        }
        std::ofstream f(config_path);
        f << j.dump(2);
    } catch (...) {}
}
std::string Preferences::key_name(const Keybind& k) const {
    std::string s;
    if (k.mods & KMOD_CTRL)  s += "Ctrl+";
    if (k.mods & KMOD_SHIFT) s += "Shift+";
    if (k.mods & KMOD_ALT)   s += "Alt+";
    const char* nm = SDL_GetKeyName(k.key);
    s += (nm && *nm) ? nm : "?";
    return s;
}
bool Preferences::matches(const std::string& action, int key, int mods) const {
    auto it = keybinds.find(action);
    if (it == keybinds.end()) return false;
    auto& b = it->second;
    if (b.key != key) return false;
    int need = 0, got = 0;
    if (b.mods & KMOD_CTRL)  need |= 1;
    if (b.mods & KMOD_SHIFT) need |= 2;
    if (b.mods & KMOD_ALT)   need |= 4;
    if (mods & KMOD_CTRL)  got |= 1;
    if (mods & KMOD_SHIFT) got |= 2;
    if (mods & KMOD_ALT)   got |= 4;
    return need == got;
}