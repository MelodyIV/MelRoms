#include "melroms.h"
#include "deezer.h"

#ifdef _WIN32
  #ifndef WIN32_LEAN_AND_MEAN
    #define WIN32_LEAN_AND_MEAN
  #endif
  #include <windows.h>
  #include <shlobj.h>
  #include <commdlg.h>
  #include <shellapi.h>
  #include <shlwapi.h>
#endif

#include <curl/curl.h>
#include <zip.h>

#include <taglib/fileref.h>
#include <taglib/tag.h>
#include <taglib/tstring.h>
#include <taglib/tpropertymap.h>
#include <taglib/audioproperties.h>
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
#include <taglib/tdebuglistener.h>
#include "dsp.h"
#include <nlohmann/json.hpp>
using json = nlohmann::json;

#ifdef _WIN32
static std::wstring u8_to_w(const std::string& s) {
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0);
    if (n <= 0) return L"";
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), w.data(), n);
    return w;
}
static std::string w_to_u8(const std::wstring& w) {
    if (w.empty()) return "";
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    if (n <= 0) return "";
    std::string s(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), s.data(), n, nullptr, nullptr);
    return s;
}
static fs::path U8P(const std::string& utf8) { return fs::path(u8_to_w(utf8)); }
#else
static fs::path U8P(const std::string& s) { return fs::path(s); }
#endif

namespace {
class SilentTagLibListener : public TagLib::DebugListener {
public:
    void printMessage(const TagLib::String&) override {}
};
SilentTagLibListener g_silent_taglib_listener;
struct TagLibSilencer {
    TagLibSilencer() { TagLib::setDebugListener(&g_silent_taglib_listener); }
};
TagLibSilencer g_taglib_silencer;
}

Theme THEME{};
SDL_Window*   g_window   = nullptr;
SDL_Renderer* g_renderer = nullptr;

static std::mt19937& _rng() {
    static std::mt19937 rng((unsigned)std::chrono::steady_clock::now().time_since_epoch().count());
    return rng;
}
int   rand_int(int lo, int hi) {
    if (hi < lo) std::swap(lo, hi);
    std::uniform_int_distribution<int> d(lo, hi);
    return d(_rng());
}
float rand_float(float lo, float hi) {
    if (hi < lo) std::swap(lo, hi);
    std::uniform_real_distribution<float> d(lo, hi);
    return d(_rng());
}
double rand_double(double lo, double hi) {
    if (hi < lo) std::swap(lo, hi);
    std::uniform_real_distribution<double> d(lo, hi);
    return d(_rng());
}
double now_seconds() {
    using namespace std::chrono;
    return duration<double>(steady_clock::now().time_since_epoch()).count();
}
uint64_t fnv1a_hash(const std::string& s) {
    uint64_t h = 14695981039346656037ULL;
    for (unsigned char c : s) {
        h ^= c;
        h *= 1099511628211ULL;
    }
    return h;
}
std::string to_lower(const std::string& s) {
    std::string o = s;
    std::transform(o.begin(), o.end(), o.begin(), [](unsigned char c){ return (char)std::tolower(c); });
    return o;
}
std::string trim(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n");
    size_t b = s.find_last_not_of(" \t\r\n");
    if (a == std::string::npos) return "";
    return s.substr(a, b - a + 1);
}
std::string basename_no_ext(const std::string& path) {
    std::string p = path;
    auto pos = p.find("::");
    if (pos != std::string::npos) p = p.substr(pos + 2);
    auto slash = p.find_last_of("/\\");
    std::string base = (slash == std::string::npos) ? p : p.substr(slash + 1);
    auto dot = base.find_last_of('.');
    return (dot == std::string::npos) ? base : base.substr(0, dot);
}
std::string dirname_of(const std::string& path) {
    std::string p = path;
    auto pos = p.find("::");
    if (pos != std::string::npos) p = p.substr(0, pos);
    auto slash = p.find_last_of("/\\");
    return (slash == std::string::npos) ? "" : p.substr(0, slash);
}
std::string join_path(const std::string& a, const std::string& b) {
    if (a.empty()) return b;
    if (b.empty()) return a;
    char last = a.back();
    if (last == '/' || last == '\\') return a + b;
    return a + "/" + b;
}
std::string get_env(const std::string& name) {
    const char* v = std::getenv(name.c_str());
    return v ? v : "";
}
bool url_is_youtube(const std::string& q) {
    std::string l = to_lower(q);
    return l.rfind("http://", 0) == 0 || l.rfind("https://", 0) == 0
        || l.find("youtube.com") != std::string::npos
        || l.find("youtu.be")    != std::string::npos;
}
bool is_video_ext(const std::string& ext) {
    std::string e = to_lower(ext);
    return e == ".mp4" || e == ".avi" || e == ".mkv" ||
           e == ".mov" || e == ".webm" || e == ".m4v";
}
std::string sanitize_filename(const std::string& name) {
    std::string s;
    s.reserve(name.size());
    for (char c : name) {
        if (c == '<' || c == '>' || c == ':' || c == '"' || c == '/' ||
            c == '\\' || c == '|' || c == '?' || c == '*') s += '_';
        else s += c;
    }
    size_t a = s.find_first_not_of(" \t\r\n");
    size_t b = s.find_last_not_of(" \t\r\n");
    if (a == std::string::npos) return "";
    return s.substr(a, b - a + 1);
}
std::string format_size(int64_t bytes) {
    if (bytes <= 0) return "0KB";
    double kb = bytes / 1024.0;
    if (kb < 1024.0) { char buf[32]; std::snprintf(buf, sizeof(buf), "%.1fKB", kb); return buf; }
    double mb = kb / 1024.0;
    if (mb < 1024.0) { char buf[32]; std::snprintf(buf, sizeof(buf), "%.1fMB", mb); return buf; }
    double gb = mb / 1024.0;
    char buf[32]; std::snprintf(buf, sizeof(buf), "%.2fGB", gb); return buf;
}
std::string format_time(double s) {
    if (s < 0) s = 0;
    int m = (int)(s / 60.0);
    int ss = (int)(s) % 60;
    char buf[32]; std::snprintf(buf, sizeof(buf), "%02d:%02d", m, ss); return buf;
}
std::string format_time_mmss_cs(double s) {
    if (s < 0) s = 0;
    int m = (int)(s / 60.0);
    double rem = s - m * 60.0;
    char buf[32]; std::snprintf(buf, sizeof(buf), "%02d:%05.2f", m, rem); return buf;
}
SDL_Color hsv_to_rgb(float h, float s, float v) {
    h = std::fmod(h, 1.0f);
    if (h < 0) h += 1.0f;
    float r = 0, g = 0, b = 0;
    int i = (int)(h * 6);
    float f = h * 6 - i;
    float p = v * (1 - s);
    float q = v * (1 - f * s);
    float t = v * (1 - (1 - f) * s);
    switch (i % 6) {
        case 0: r = v; g = t; b = p; break;
        case 1: r = q; g = v; b = p; break;
        case 2: r = p; g = v; b = t; break;
        case 3: r = p; g = q; b = v; break;
        case 4: r = t; g = p; b = v; break;
        case 5: r = v; g = p; b = q; break;
    }
    return { (Uint8)(r*255), (Uint8)(g*255), (Uint8)(b*255), 255 };
}
SDL_Color with_alpha(SDL_Color c, uint8_t a) { return { c.r, c.g, c.b, a }; }
SDL_Color mix_colors(SDL_Color a, SDL_Color b, float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    return {
        (Uint8)(a.r * (1-t) + b.r * t),
        (Uint8)(a.g * (1-t) + b.g * t),
        (Uint8)(a.b * (1-t) + b.b * t),
        (Uint8)(a.a * (1-t) + b.a * t)
    };
}

void draw_fill_rect(SDL_Renderer* r, SDL_Rect rect, SDL_Color col) {
    SDL_SetRenderDrawBlendMode(r, col.a < 255 ? SDL_BLENDMODE_BLEND : SDL_BLENDMODE_NONE);
    SDL_SetRenderDrawColor(r, col.r, col.g, col.b, col.a);
    SDL_RenderFillRect(r, &rect);
}
void draw_outline_rect(SDL_Renderer* r, SDL_Rect rect, SDL_Color col, int th) {
    if (th < 1) th = 1;
    SDL_SetRenderDrawBlendMode(r, col.a < 255 ? SDL_BLENDMODE_BLEND : SDL_BLENDMODE_NONE);
    SDL_SetRenderDrawColor(r, col.r, col.g, col.b, col.a);
    for (int i = 0; i < th; ++i) {
        SDL_Rect rr = { rect.x - i, rect.y - i, rect.w + 2*i, rect.h + 2*i };
        SDL_RenderDrawRect(r, &rr);
    }
}
void draw_rounded_rect(SDL_Renderer* r, SDL_Rect rect, int radius, SDL_Color fill) {
    radius = std::min(radius, std::min(rect.w, rect.h) / 2);
    if (radius <= 0) { draw_fill_rect(r, rect, fill); return; }
    SDL_SetRenderDrawBlendMode(r, fill.a < 255 ? SDL_BLENDMODE_BLEND : SDL_BLENDMODE_NONE);
    SDL_SetRenderDrawColor(r, fill.r, fill.g, fill.b, fill.a);
    SDL_Rect mid = { rect.x, rect.y + radius, rect.w, rect.h - 2*radius };
    if (mid.h > 0) SDL_RenderFillRect(r, &mid);
    for (int dy = 0; dy < radius; ++dy) {
        double ey = radius - dy - 0.5;
        int inset = radius - (int)std::lround(std::sqrt(std::max(0.0, (double)radius*radius - ey*ey)));
        int x0 = rect.x + inset, x1 = rect.x + rect.w - inset - 1;
        SDL_RenderDrawLine(r, x0, rect.y + dy, x1, rect.y + dy);
        SDL_RenderDrawLine(r, x0, rect.y + rect.h - dy - 1, x1, rect.y + rect.h - dy - 1);
    }
}
void draw_filled_circle(SDL_Renderer* r, int cx, int cy, int rad, SDL_Color col) {
    if (rad <= 0) return;
    SDL_SetRenderDrawBlendMode(r, col.a < 255 ? SDL_BLENDMODE_BLEND : SDL_BLENDMODE_NONE);
    SDL_SetRenderDrawColor(r, col.r, col.g, col.b, col.a);
    int x = rad - 1, y = 0, dx = 1, dy = 1;
    int err = dx - (rad << 1);
    while (x >= y) {
        SDL_RenderDrawLine(r, cx - x, cy + y, cx + x, cy + y);
        SDL_RenderDrawLine(r, cx - y, cy + x, cx + y, cy + x);
        SDL_RenderDrawLine(r, cx - x, cy - y, cx + x, cy - y);
        SDL_RenderDrawLine(r, cx - y, cy - x, cx + y, cy - x);
        if (err <= 0) { y++; err += dy; dy += 2; }
        if (err >  0) { x--; dx += 2; err += dx - (rad << 1); }
    }
}
void draw_circle_ring(SDL_Renderer* r, int cx, int cy, int rad, int th, SDL_Color col) {
    if (rad <= 0) return;
    SDL_SetRenderDrawBlendMode(r, col.a < 255 ? SDL_BLENDMODE_BLEND : SDL_BLENDMODE_NONE);
    SDL_SetRenderDrawColor(r, col.r, col.g, col.b, col.a);
    for (int i = 0; i < th; ++i) {
        int rr = rad - i;
        if (rr < 1) break;
        int x = rr - 1, y = 0, dx = 1, dy = 1;
        int err = dx - (rr << 1);
        while (x >= y) {
            SDL_RenderDrawPoint(r, cx - x, cy + y);
            SDL_RenderDrawPoint(r, cx + x, cy + y);
            SDL_RenderDrawPoint(r, cx - y, cy + x);
            SDL_RenderDrawPoint(r, cx + y, cy + x);
            SDL_RenderDrawPoint(r, cx - x, cy - y);
            SDL_RenderDrawPoint(r, cx + x, cy - y);
            SDL_RenderDrawPoint(r, cx - y, cy - x);
            SDL_RenderDrawPoint(r, cx + y, cy - x);
            if (err <= 0) { y++; err += dy; dy += 2; }
            if (err >  0) { x--; dx += 2; err += dx - (rr << 1); }
        }
    }
}
void draw_line_c(SDL_Renderer* r, int x1, int y1, int x2, int y2, SDL_Color col) {
    SDL_SetRenderDrawBlendMode(r, col.a < 255 ? SDL_BLENDMODE_BLEND : SDL_BLENDMODE_NONE);
    SDL_SetRenderDrawColor(r, col.r, col.g, col.b, col.a);
    SDL_RenderDrawLine(r, x1, y1, x2, y2);
}
void draw_blended_texture(SDL_Renderer* r, SDL_Texture* tex, SDL_Rect dst, uint8_t alpha) {
    if (!tex) return;
    SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
    SDL_SetTextureAlphaMod(tex, alpha);
    SDL_RenderCopy(r, tex, nullptr, &dst);
    SDL_SetTextureAlphaMod(tex, 255);
}

void draw_shadow(SDL_Renderer* r, SDL_Rect rect, int radius, int spread) {
    for (int i = spread; i >= 1; --i) {
        uint8_t a = (uint8_t)(70 * (spread - i + 1) / (spread * spread + 1) + 4);
        draw_rounded_rect(r, { rect.x - i, rect.y - i + spread / 2,
                               rect.w + 2 * i, rect.h + 2 * i },
                          radius + i, { 0, 0, 0, a });
    }
}
void draw_panel(SDL_Renderer* r, SDL_Rect rect, int radius, SDL_Color fill,
                SDL_Color border, bool shadow) {
    if (shadow) draw_shadow(r, rect, radius, 8);
    draw_rounded_rect(r, rect, radius, border);
    draw_rounded_rect(r, { rect.x + 1, rect.y + 1, rect.w - 2, rect.h - 2 },
                      std::max(0, radius - 1), fill);
}
void draw_gradient_v(SDL_Renderer* r, SDL_Rect rect, SDL_Color top, SDL_Color bottom) {
    for (int i = 0; i < rect.h; ++i) {
        SDL_Color c = mix_colors(top, bottom, rect.h > 1 ? (float)i / (rect.h - 1) : 0.0f);
        draw_fill_rect(r, { rect.x, rect.y + i, rect.w, 1 }, c);
    }
}
void draw_triangle(SDL_Renderer* r, int x1, int y1, int x2, int y2, int x3, int y3, SDL_Color col) {
    SDL_SetRenderDrawBlendMode(r, col.a < 255 ? SDL_BLENDMODE_BLEND : SDL_BLENDMODE_NONE);
    SDL_SetRenderDrawColor(r, col.r, col.g, col.b, col.a);
    int ymin = std::min({y1, y2, y3}), ymax = std::max({y1, y2, y3});
    for (int y = ymin; y <= ymax; ++y) {
        float lo = 1e9f, hi = -1e9f;
        auto edge = [&](int ax, int ay, int bx, int by) {
            if (ay == by) {
                if (ay == y) { lo = std::min({lo, (float)ax, (float)bx}); hi = std::max({hi, (float)ax, (float)bx}); }
                return;
            }
            if ((y < std::min(ay, by)) || (y > std::max(ay, by))) return;
            float t = (float)(y - ay) / (float)(by - ay);
            float x = ax + t * (bx - ax);
            lo = std::min(lo, x); hi = std::max(hi, x);
        };
        edge(x1, y1, x2, y2); edge(x2, y2, x3, y3); edge(x3, y3, x1, y1);
        if (hi >= lo) SDL_RenderDrawLine(r, (int)std::floor(lo + 0.5f), y, (int)std::floor(hi + 0.5f), y);
    }
}

namespace FileDialog {

std::string open_file(const std::string& title, const char* filter) {
#ifdef _WIN32
    char buf[MAX_PATH] = {0};
    OPENFILENAMEA ofn = {0};
    ofn.lStructSize = sizeof(ofn);
    ofn.lpstrFilter = filter;
    ofn.lpstrFile   = buf;
    ofn.nMaxFile    = MAX_PATH;
    ofn.lpstrTitle  = title.c_str();
    ofn.Flags       = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (GetOpenFileNameA(&ofn)) return std::string(buf);
#endif
    return "";
}

std::string save_file(const std::string& title, const char* filter,
                      const std::string& default_name, const std::string& default_extension) {
#ifdef _WIN32
    char buf[MAX_PATH] = {0};
    std::snprintf(buf, sizeof(buf), "%s", default_name.c_str());
    OPENFILENAMEA ofn = {0};
    ofn.lStructSize = sizeof(ofn);
    ofn.lpstrFilter = filter;
    ofn.lpstrFile = buf;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrTitle = title.c_str();
    ofn.lpstrDefExt = default_extension.c_str();
    ofn.Flags = OFN_PATHMUSTEXIST | OFN_OVERWRITEPROMPT | OFN_NOCHANGEDIR;
    if (GetSaveFileNameA(&ofn)) return std::string(buf);
#else
    (void)title; (void)filter; (void)default_name; (void)default_extension;
#endif
    return "";
}

std::string pick_folder(const std::string& title) {
#ifdef _WIN32
    char display[MAX_PATH] = {0};
    BROWSEINFOA bi = {0};
    bi.lpszTitle = title.c_str();
    bi.ulFlags   = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
    LPITEMIDLIST pidl = SHBrowseForFolderA(&bi);
    if (pidl) {
        SHGetPathFromIDListA(pidl, display);
        CoTaskMemFree(pidl);
        return std::string(display);
    }
#endif
    return "";
}

void message_box(const std::string& title, const std::string& msg, bool error) {
#ifdef _WIN32
    UINT flags = error ? (MB_OK | MB_ICONERROR) : (MB_OK | MB_ICONINFORMATION);
    MessageBoxA(nullptr, msg.c_str(), title.c_str(), flags);
#else
    (void)title; (void)msg; (void)error;
#endif
}

void open_in_explorer(const std::string& path) {
#ifdef _WIN32
    std::string p = path;
    auto pos = p.find("::");
    if (pos != std::string::npos) p = p.substr(0, pos);
    if (p.empty()) return;

    std::string lower = p;
    std::transform(lower.begin(), lower.end(), lower.begin(),
                   [](unsigned char c){ return (char)std::tolower(c); });

    if (lower.rfind("http://", 0) == 0 || lower.rfind("https://", 0) == 0) {
        std::wstring wurl = u8_to_w(p);
        ShellExecuteW(nullptr, L"open", wurl.c_str(), nullptr, nullptr, SW_SHOW);
        return;
    }
    std::wstring wfile = u8_to_w(p);
    std::error_code ec;
    if (!fs::exists(fs::path(wfile), ec)) {
        std::wstring wdir = wfile;
        auto slash = wdir.find_last_of(L"/\\");
        if (slash != std::wstring::npos) wdir = wdir.substr(0, slash);
        if (!wdir.empty())
            ShellExecuteW(nullptr, L"open", L"explorer.exe", wdir.c_str(), nullptr, SW_SHOW);
        return;
    }
    std::wstring arg = L"/select,\"" + wfile + L"\"";
    ShellExecuteW(nullptr, L"open", L"explorer.exe", arg.c_str(), nullptr, SW_SHOW);
#else
    (void)path;
#endif
}

std::string clipboard_text() {
#ifdef _WIN32
    if (!OpenClipboard(nullptr)) return "";
    HANDLE h = GetClipboardData(CF_UNICODETEXT);
    std::string out;
    if (h) {
        const wchar_t* p = (const wchar_t*)GlobalLock(h);
        if (p) out = w_to_u8(p);
        GlobalUnlock(h);
    }
    CloseClipboard();
    return out;
#else
    return "";
#endif
}

}

namespace {

size_t curl_write_str(void* ptr, size_t sz, size_t nm, void* ud) {
    std::string* s = (std::string*)ud;
    s->append((char*)ptr, sz * nm);
    return sz * nm;
}
size_t curl_write_vec(void* ptr, size_t sz, size_t nm, void* ud) {
    std::vector<uint8_t>* v = (std::vector<uint8_t>*)ud;
    size_t n = sz * nm;
    size_t old = v->size();
    v->resize(old + n);
    std::memcpy(v->data() + old, ptr, n);
    return n;
}
size_t curl_write_file(void* ptr, size_t sz, size_t nm, void* ud) {
    FILE* f = (FILE*)ud;
    return fwrite(ptr, sz, nm, f);
}

struct CurlGlobal {
    CurlGlobal() { curl_global_init(CURL_GLOBAL_ALL); }
    ~CurlGlobal() { curl_global_cleanup(); }
} _curl_init;

}

bool HttpClient::get(const std::string& url, std::string& out) {
    CURL* c = curl_easy_init();
    if (!c) return false;
    out.clear();
    curl_easy_setopt(c, CURLOPT_URL, url.c_str());
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, curl_write_str);
    curl_easy_setopt(c, CURLOPT_WRITEDATA, &out);
    curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(c, CURLOPT_TIMEOUT, 15L);
    curl_easy_setopt(c, CURLOPT_USERAGENT, "Mozilla/5.0 (Windows NT 10.0; Win64; x64) MelRomsPlayer");
    CURLcode res = curl_easy_perform(c);
    long code = 0;
    curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &code);
    curl_easy_cleanup(c);
    return res == CURLE_OK && code >= 200 && code < 300;
}
bool HttpClient::get_bytes(const std::string& url, std::vector<uint8_t>& out) {
    CURL* c = curl_easy_init();
    if (!c) return false;
    out.clear();
    curl_easy_setopt(c, CURLOPT_URL, url.c_str());
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, curl_write_vec);
    curl_easy_setopt(c, CURLOPT_WRITEDATA, &out);
    curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(c, CURLOPT_TIMEOUT, 20L);
    curl_easy_setopt(c, CURLOPT_USERAGENT, "Mozilla/5.0 (Windows NT 10.0; Win64; x64) MelRomsPlayer");
    CURLcode res = curl_easy_perform(c);
    curl_easy_cleanup(c);
    return res == CURLE_OK;
}
bool HttpClient::get_to_file(const std::string& url, const fs::path& out_path) {
    FILE* f = std::fopen(out_path.string().c_str(), "wb");
    if (!f) return false;
    CURL* c = curl_easy_init();
    if (!c) { std::fclose(f); return false; }
    curl_easy_setopt(c, CURLOPT_URL, url.c_str());
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, curl_write_file);
    curl_easy_setopt(c, CURLOPT_WRITEDATA, f);
    curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(c, CURLOPT_TIMEOUT, 60L);
    curl_easy_setopt(c, CURLOPT_USERAGENT, "Mozilla/5.0");
    CURLcode res = curl_easy_perform(c);
    curl_easy_cleanup(c);
    std::fclose(f);
    return res == CURLE_OK;
}

FontManager g_fonts;

std::string FontManager::pick_name(bool bold, bool mono) {
    (void)bold; (void)mono;
    return mono ? "Consolas" : "Yu Gothic";
}

namespace {
std::string font_exe_dir() {
#ifdef _WIN32
    char buf[MAX_PATH] = {0};
    GetModuleFileNameA(nullptr, buf, MAX_PATH);
    std::string p = buf;
    auto slash = p.find_last_of("/\\");
    return (slash == std::string::npos) ? "." : p.substr(0, slash);
#else
    return ".";
#endif
}
}

TTF_Font* FontManager::font(int size, bool bold, bool mono) {
    std::string key = std::to_string(size) + "_" + (bold ? "1" : "0") + "_" + (mono ? "m" : "u");
    auto it = cache_.find(key);
    if (it != cache_.end()) return it->second;

    std::string exedir = font_exe_dir();
    std::vector<std::string> c;

    if (mono) {
        if (bold) {
            c.push_back("C:/Windows/Fonts/consolab.ttf");
            c.push_back("C:/Windows/Fonts/courbd.ttf");
        } else {
            c.push_back("C:/Windows/Fonts/consola.ttf");
            c.push_back("C:/Windows/Fonts/cour.ttf");
        }
    } else {
        if (bold) {
            c.push_back(join_path(exedir, "YuGothB.ttc"));
            c.push_back(join_path(exedir, "YuGothM.ttc"));
            c.push_back(join_path(exedir, "YuGothR.ttc"));
            c.push_back("C:/Windows/Fonts/YuGothB.ttc");
            c.push_back("C:/Windows/Fonts/YuGothM.ttc");
            c.push_back("C:/Windows/Fonts/YuGothR.ttc");
            c.push_back("C:/Windows/Fonts/meiryob.ttc");
            c.push_back("C:/Windows/Fonts/meiryo.ttc");
            c.push_back("C:/Windows/Fonts/segoeuib.ttf");
        } else {
            c.push_back(join_path(exedir, "YuGothR.ttc"));
            c.push_back(join_path(exedir, "YuGothM.ttc"));
            c.push_back("C:/Windows/Fonts/YuGothR.ttc");
            c.push_back("C:/Windows/Fonts/YuGothM.ttc");
            c.push_back("C:/Windows/Fonts/meiryo.ttc");
            c.push_back("C:/Windows/Fonts/segoeui.ttf");
        }
    }

    TTF_Font* f = nullptr;
    for (auto& p : c) {
        if (!fs::exists(U8P(p))) continue;
        f = TTF_OpenFontIndex(p.c_str(), size, 0);
        if (f) {
            TTF_SetFontHinting(f, TTF_HINTING_LIGHT);
            TTF_SetFontKerning(f, 1);
            break;
        }
    }
    cache_[key] = f;
    return f;
}

void FontManager::render(SDL_Renderer* r, const std::string& text, int x, int y,
                         SDL_Color color, int size, bool bold, int max_width) {
    if (text.empty()) return;
    const float sc = g_ui_scale;
    const int psize = std::max(1, (int)std::lround(size * sc));
    TTF_Font* f = font(psize, bold);
    if (!f) return;
    std::string s = text;
    s.erase(std::remove(s.begin(), s.end(), '\0'), s.end());
    if (s.empty()) return;
    if (max_width > 0) {
        const int pmax = (int)std::lround(max_width * sc);
        int tw, th;
        TTF_SizeUTF8(f, s.c_str(), &tw, &th);
        if (tw > pmax) {
            const std::string ell = "...";
            while (!s.empty()) {
                std::string t = s + ell;
                TTF_SizeUTF8(f, t.c_str(), &tw, &th);
                if (tw <= pmax) break;
                s.pop_back();
            }
            s += ell;
        }
    }
    char keybuf[64];
    std::snprintf(keybuf, sizeof(keybuf), "|%d|%d|%d,%d,%d", psize, bold ? 1 : 0, color.r, color.g, color.b);
    std::string key = s + keybuf;
    auto draw = [&](SDL_Texture* tex, int tw, int th) {
        SDL_FRect dst = { std::round(x * sc) / sc, std::round(y * sc) / sc, tw / sc, th / sc };
        SDL_SetTextureAlphaMod(tex, use_alpha_ ? color.a : 255);
        SDL_RenderCopyF(r, tex, nullptr, &dst);
    };
    auto it = text_cache_.find(key);
    if (it != text_cache_.end()) {
        const CachedText& ct = it->second;
        if (ct.tex) draw(ct.tex, ct.w, ct.h);
        return;
    }
    SDL_Color cc = { color.r, color.g, color.b, 255 };
    SDL_Surface* surf = TTF_RenderUTF8_Blended(f, s.c_str(), cc);
    if (!surf) return;
    SDL_Texture* tex = SDL_CreateTextureFromSurface(r, surf);
    SDL_FreeSurface(surf);
    if (!tex) return;
    int tw, th;
    SDL_QueryTexture(tex, nullptr, nullptr, &tw, &th);
    if (text_cache_.size() >= TEXT_CACHE_CAP) {
        for (auto& [k, v] : text_cache_) if (v.tex) SDL_DestroyTexture(v.tex);
        text_cache_.clear();
    }
    CachedText ct{ tex, tw, th };
    text_cache_.emplace(std::move(key), ct);
    draw(tex, tw, th);
}

void FontManager::render_alpha(SDL_Renderer* r, const std::string& text, int x, int y,
                               SDL_Color color, int size, bool bold, int max_width) {
    if (color.a == 0) return;
    use_alpha_ = true;
    render(r, text, x, y, color, size, bold, max_width);
    use_alpha_ = false;
}

void FontManager::measure(const std::string& text, int size, bool bold, int& out_w, int& out_h) {
    const float sc = g_ui_scale;
    TTF_Font* f = font(std::max(1, (int)std::lround(size * sc)), bold);
    if (!f) { out_w = 0; out_h = 0; return; }
    int pw = 0, ph = 0;
    TTF_SizeUTF8(f, text.c_str(), &pw, &ph);
    out_w = (int)std::lround(pw / sc);
    out_h = (int)std::lround(ph / sc);
}

float g_ui_scale = 1.0f;

Uint32 ui_mouse_state(int* x, int* y) {
    int px = 0, py = 0;
    Uint32 b = (SDL_GetMouseState)(&px, &py);
    if (x) *x = (int)std::lround(px / g_ui_scale);
    if (y) *y = (int)std::lround(py / g_ui_scale);
    return b;
}

void FontManager::shutdown() {
    for (auto& [k, v] : text_cache_) if (v.tex) SDL_DestroyTexture(v.tex);
    text_cache_.clear();
    for (auto& [k, f] : cache_) if (f) TTF_CloseFont(f);
    cache_.clear();
}

bool AudioEngine::init() {
    if (Mix_OpenAudio(44100, MIX_DEFAULT_FORMAT, 2, 1024) != 0) {
        std::cerr << "Mix_OpenAudio failed: " << Mix_GetError() << "\n";
        return false;
    }
    Mix_AllocateChannels(16);
    return true;
}
void AudioEngine::shutdown() { stop(); unload(); Mix_CloseAudio(); }
bool AudioEngine::load_file(const std::string& path) {
    std::lock_guard<std::mutex> lk(lock_);
    unload();
    music_ = Mix_LoadMUS(path.c_str());
    if (!music_) return false;
    double d = Mix_MusicDuration(music_);
    duration_ = d > 0 ? d : 0.0;
    return true;
}
bool AudioEngine::load_memory(const std::vector<uint8_t>& data) {
    std::lock_guard<std::mutex> lk(lock_);
    unload();
    if (data.empty()) return false;
    static std::vector<uint8_t> scratch;
    scratch = data;
    SDL_RWops* rw = SDL_RWFromConstMem(scratch.data(), (int)scratch.size());
    if (!rw) return false;
    music_ = Mix_LoadMUS_RW(rw, 1);
    if (!music_) return false;
    double d = Mix_MusicDuration(music_);
    duration_ = d > 0 ? d : 0.0;
    return true;
}

void AudioEngine::play(double start_seconds) {
    if (!music_) return;
    if (Mix_PlayMusic(music_, 1) != 0) return;
    Mix_VolumeMusic((int)(MIX_MAX_VOLUME * volume_.load()));
    if (start_seconds > 0.1) Mix_SetMusicPosition(start_seconds);
    start_offset_ = start_seconds;
    current_track_position_hack_ = start_seconds;
    start_tp_ = std::chrono::steady_clock::now();
    playing_.store(true);
    paused_.store(false);
}
void AudioEngine::pause() {
    if (!playing_.load() || paused_.load()) return;
    current_track_position_hack_ = get_position();
    Mix_PauseMusic();
    paused_.store(true);
}
void AudioEngine::resume() {
    if (!playing_.load() || !paused_.load()) return;
    Mix_ResumeMusic();
    paused_.store(false);
    start_offset_ = current_track_position_hack_;
    start_tp_ = std::chrono::steady_clock::now();
}
void AudioEngine::stop() { Mix_HaltMusic(); playing_.store(false); paused_.store(false); }
void AudioEngine::unload() { if (music_) { Mix_FreeMusic(music_); music_ = nullptr; } duration_ = 0; }
bool AudioEngine::is_playing() { return playing_.load() && Mix_PlayingMusic(); }
void AudioEngine::set_volume(float v) {
    volume_.store(std::clamp(v, 0.0f, 1.0f));
    Mix_VolumeMusic((int)(MIX_MAX_VOLUME * volume_.load()));
}
double AudioEngine::get_position() const {
    if (!playing_.load()) return start_offset_;
    if (paused_.load()) return current_track_position_hack_;
    auto now = std::chrono::steady_clock::now();
    double elapsed = std::chrono::duration<double>(now - start_tp_).count();
    return start_offset_ + elapsed;
}
void AudioEngine::set_position(double s) {
    if (!music_) return;
    double clamped = std::max(0.0, std::min(s, duration_ > 0 ? duration_ : s));
    Mix_SetMusicPosition(clamped);
    start_offset_ = clamped;
    current_track_position_hack_ = clamped;
    start_tp_ = std::chrono::steady_clock::now();
}

namespace {

std::string t2s(const TagLib::String& t) { return t.to8Bit(true); }

std::string local_exe_dir() {
#ifdef _WIN32
    std::vector<wchar_t> buffer(32768, L'\0');
    DWORD length = GetModuleFileNameW(nullptr, buffer.data(),
                                      static_cast<DWORD>(buffer.size()));
    if (length == 0 || length >= buffer.size()) return ".";
    return w_to_u8(fs::path(std::wstring(buffer.data(), length))
                       .parent_path().wstring());
#else
    return ".";
#endif
}

std::string local_find_ffmpeg() {
    std::string dir = local_exe_dir();
    { std::string p = join_path(dir, "ffmpeg.exe");
      if (fs::exists(U8P(p))) return p; }
    { std::string p = join_path(join_path(dir, "bin"), "ffmpeg.exe");
      if (fs::exists(U8P(p))) return p; }
    {
        auto slash = dir.find_last_of("/\\");
        if (slash != std::string::npos) {
            std::string parent = dir.substr(0, slash);
            std::string p = join_path(join_path(parent, "melroms_bin"), "ffmpeg.exe");
            if (fs::exists(U8P(p))) return p;
        }
    }
#ifdef _WIN32
    {
        std::string path = get_env("PATH");
        std::istringstream ss(path);
        std::string entry;
        while (std::getline(ss, entry, ';')) {
            if (entry.empty()) continue;
            std::string p = join_path(entry, "ffmpeg.exe");
            if (fs::exists(U8P(p))) return p;
        }
    }
#endif
    return "ffmpeg.exe";
}

double parse_hms_duration_(const std::string& s) {
    int hh = 0, mm = 0;
    double ss = 0;
    if (std::sscanf(s.c_str(), "%d:%d:%lf", &hh, &mm, &ss) != 3) return 0.0;
    return hh * 3600.0 + mm * 60.0 + ss;
}

double probe_duration_ffmpeg_(const std::string& path) {
#ifdef _WIN32
    std::string ffmpeg = local_find_ffmpeg();
    if (ffmpeg.empty()) return 0.0;
    std::string cmd = "\"" + ffmpeg + "\" -hide_banner -i \"" + path + "\" 2>&1";
    FILE* p = _popen(cmd.c_str(), "r");
    if (!p) return 0.0;
    std::string buf;
    char tmp[512];
    while (std::fgets(tmp, sizeof(tmp), p)) {
        buf += tmp;
        if (buf.size() > 16384) break;
    }
    _pclose(p);
    auto pos = buf.find("Duration:");
    if (pos == std::string::npos) return 0.0;
    pos += 9;
    while (pos < buf.size() && (buf[pos] == ' ' || buf[pos] == '\t')) ++pos;
    if (pos + 11 > buf.size()) return 0.0;
    return parse_hms_duration_(buf.substr(pos, 11));
#else
    (void)path;
    return 0.0;
#endif
}

double probe_mp4_moov_(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return 0.0;
    f.seekg(0, std::ios::end);
    std::streamoff sz = f.tellg();
    if (sz <= 16) return 0.0;
    f.seekg(0, std::ios::beg);

    auto read_u32 = [&](std::istream& s) -> uint32_t {
        uint8_t b[4] = {0,0,0,0};
        s.read((char*)b, 4);
        return ((uint32_t)b[0] << 24) | ((uint32_t)b[1] << 16) | ((uint32_t)b[2] << 8) | b[3];
    };
    auto read_u64 = [&](std::istream& s) -> uint64_t {
        uint8_t b[8] = {0};
        s.read((char*)b, 8);
        uint64_t v = 0;
        for (int i = 0; i < 8; ++i) v = (v << 8) | b[i];
        return v;
    };

    std::streamoff pos = 0;
    int guard = 0;
    while (pos + 8 <= sz && guard++ < 100000) {
        f.seekg(pos, std::ios::beg);
        if (!f) break;
        uint32_t size = read_u32(f);
        char tag[5] = {0};
        f.read(tag, 4);
        std::streamoff hdr = 8;
        if (size == 1) {
            if (pos + 16 > sz) break;
            uint64_t big = read_u64(f);
            size = (big > (uint64_t)sz) ? (uint32_t)(sz - pos) : (uint32_t)big;
            hdr = 16;
        } else if (size == 0) {
            size = (uint32_t)(sz - pos);
        }
        if (size < hdr) break;
        if ((std::streamoff)size > sz - pos) size = (uint32_t)(sz - pos);
        if (std::memcmp(tag, "moov", 4) == 0) {
            std::streamoff mp = pos + hdr, me = pos + size;
            int g2 = 0;
            while (mp + 8 <= me && g2++ < 10000) {
                f.seekg(mp, std::ios::beg);
                if (!f) break;
                uint32_t msz = read_u32(f);
                char mtag[5] = {0};
                f.read(mtag, 4);
                if (msz < 8) break;
                if ((std::streamoff)msz > me - mp) break;
                if (std::memcmp(mtag, "mvhd", 4) == 0) {
                    uint8_t ver = 0;
                    f.read((char*)&ver, 1);
                    f.seekg(3, std::ios::cur);
                    if (ver == 0) {
                        f.seekg(8, std::ios::cur);
                        uint32_t ts = read_u32(f), dur = read_u32(f);
                        if (ts > 0) return (double)dur / (double)ts;
                    } else if (ver == 1) {
                        f.seekg(16, std::ios::cur);
                        uint32_t ts = read_u32(f);
                        uint64_t dur = read_u64(f);
                        if (ts > 0) return (double)dur / (double)ts;
                    }
                    return 0.0;
                }
                mp += msz;
            }
            return 0.0;
        }
        pos += size;
    }
    return 0.0;
}

double probe_mp3_estimate_(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return 0.0;

    uint8_t id3hdr[10] = {0};
    f.read((char*)id3hdr, 10);
    size_t audio_start = 0;
    if (f.gcount() >= 10 && id3hdr[0] == 'I' && id3hdr[1] == 'D' && id3hdr[2] == '3') {
        size_t sz = ((size_t)(id3hdr[6] & 0x7F) << 21)
                  | ((size_t)(id3hdr[7] & 0x7F) << 14)
                  | ((size_t)(id3hdr[8] & 0x7F) << 7)
                  | ((size_t)(id3hdr[9] & 0x7F));
        audio_start = 10 + sz;
    }

    f.clear();
    f.seekg((std::streamoff)audio_start, std::ios::beg);
    if (!f) return 0.0;

    uint8_t buf[16384];
    f.read((char*)buf, sizeof(buf));
    size_t got = (size_t)f.gcount();
    if (got < 4) return 0.0;

    static const int br_v1l3[] = { 0, 32, 40, 48, 56, 64, 80, 96,
                                   112, 128, 160, 192, 224, 256, 320, 0 };
    static const int br_v2l3[] = { 0, 8, 16, 24, 32, 40, 48, 56,
                                   64, 80, 96, 112, 128, 144, 160, 0 };

    for (size_t i = 0; i + 4 <= got; ++i) {
        if (buf[i] == 0xFF && (buf[i + 1] & 0xE0) == 0xE0) {
            int ver_bits = (buf[i + 1] >> 3) & 0x03;
            int layer    = (buf[i + 1] >> 1) & 0x03;
            int br_idx   = (buf[i + 2] >> 4) & 0x0F;
            int sr_idx   = (buf[i + 2] >> 2) & 0x03;
            if (br_idx == 0 || br_idx == 15 || sr_idx == 3) continue;
            if (layer != 0x01) continue;

            int bitrate_kbps = 0;
            if (ver_bits == 0x03 || ver_bits == 0x02) bitrate_kbps = br_v1l3[br_idx];
            else                                      bitrate_kbps = br_v2l3[br_idx];
            if (bitrate_kbps <= 0) continue;

            int bitrate = bitrate_kbps * 1000;
            std::error_code ec;
            auto fsz = (uint64_t)fs::file_size(path, ec);
            if (ec || fsz == 0 || bitrate == 0) return 0.0;
            double dur = ((double)(fsz - audio_start) * 8.0) / (double)bitrate;
            return dur;
        }
    }
    return 0.0;
}

double probe_duration_fallback_(const std::string& path, const std::string& ext) {
    double d = 0.0;
    if (ext == ".mp3") d = probe_mp3_estimate_(path);
    if (d > 0) return d;
    if (ext == ".mp4" || ext == ".m4a" || ext == ".m4v" || ext == ".mov")
        d = probe_mp4_moov_(path);
    if (d > 0) return d;
    return probe_duration_ffmpeg_(path);
}

}

MetadataResult Metadata::read(const std::string& path) {
    MetadataResult m;
    if (path.find("::") != std::string::npos) {
        std::string zp = path.substr(0, path.find("::"));
        std::string inner = path.substr(path.find("::") + 2);
        std::string ext = to_lower(fs::path(inner).extension().string());
        fs::path tmp = fs::temp_directory_path() /
            ("melroms_meta_" + std::to_string(fnv1a_hash(path)) + ext);
        bool ok = false;
        int err = 0;
        zip_t* z = zip_open(zp.c_str(), ZIP_RDONLY, &err);
        if (z) {
            zip_stat_t st;
            zip_file_t* zf = (zip_stat(z, inner.c_str(), 0, &st) == 0)
                           ? zip_fopen(z, inner.c_str(), 0) : nullptr;
            if (zf) {
                std::ofstream out(tmp, std::ios::binary);
                std::vector<char> buf(1 << 16);
                zip_int64_t n;
                while ((n = zip_fread(zf, buf.data(), buf.size())) > 0)
                    out.write(buf.data(), n);
                ok = (bool)out;
                zip_fclose(zf);
            }
            zip_close(z);
        }
        if (ok) {
            m = Metadata::read(tmp.string());
            std::error_code ec; fs::remove(tmp, ec);
            if (m.title.empty() || m.title == basename_no_ext(tmp.string()))
                m.title = basename_no_ext(inner);
            return m;
        }
        m.title = basename_no_ext(inner);
        m.duration = "??:??";
        m.raw_duration = 0;
        return m;
    }
    std::string ext;
    { auto dot = path.find_last_of('.');
      if (dot != std::string::npos) ext = to_lower(path.substr(dot)); }
    try {
#ifdef _WIN32
        std::wstring wp = u8_to_w(path);
        TagLib::FileRef f(wp.c_str());
#else
        TagLib::FileRef f(path.c_str());
#endif
        if (f.isNull() || !f.file()) {
            m.title = basename_no_ext(path);
            m.artist = "Unknown Artist";
            m.album = "Unknown Album";
        } else {
            if (f.tag()) {
                auto tag = f.tag();
                if (!tag->title().isEmpty())  m.title  = t2s(tag->title());
                if (!tag->artist().isEmpty()) m.artist = t2s(tag->artist());
                if (!tag->album().isEmpty())  m.album  = t2s(tag->album());
                if (tag->track() > 0)         m.track_number = tag->track();
            }
            if (f.audioProperties()) {
                auto* ap = f.audioProperties();
                m.raw_duration = ap->lengthInMilliseconds() / 1000.0;
                m.bitrate      = ap->bitrate();
                m.sample_rate  = ap->sampleRate();
            }
        }
    } catch (...) {}
    if (m.raw_duration <= 0) m.raw_duration = probe_duration_fallback_(path, ext);
    if (m.raw_duration > 0) {
        int mm = (int)(m.raw_duration / 60);
        int ss = (int)(m.raw_duration) % 60;
        char buf[16]; std::snprintf(buf, sizeof(buf), "%02d:%02d", mm, ss);
        m.duration = buf;
    } else m.duration = "??:??";
    if (m.title.empty())  m.title  = basename_no_ext(path);
    if (m.artist.empty()) m.artist = "Unknown Artist";
    if (m.album.empty())  m.album  = "Unknown Album";
    if (m.track_number == 0) {
        std::string base = basename_no_ext(path);
        int idx = 0;
        while (idx < (int)base.size() && std::isdigit((unsigned char)base[idx])) idx++;
        if (idx > 0 && idx < (int)base.size()
            && (base[idx] == ' ' || base[idx] == '.' || base[idx] == '_' || base[idx] == '-')) {
            try { m.track_number = std::stoi(base.substr(0, idx)); } catch (...) {}
        }
    }
    return m;
}

std::vector<uint8_t> Metadata::read_cover(const std::string& path) {
    std::vector<uint8_t> out;
    if (path.find("::") != std::string::npos) return out;
    std::string ext;
    auto dot = path.find_last_of('.');
    if (dot != std::string::npos) ext = to_lower(path.substr(dot));
    const size_t MAX_COVER = 50u * 1024u * 1024u;
    try {
#ifdef _WIN32
        std::wstring wp = u8_to_w(path);
        const wchar_t* wpath = wp.c_str();
#else
        const char* wpath = path.c_str();
#endif
        if (ext == ".mp3") {
            TagLib::MPEG::File f(wpath);
            if (!f.isValid()) return out;
            auto* id3 = f.ID3v2Tag();
            if (!id3) return out;
            auto frames = id3->frameList("APIC");
            for (auto* fr : frames) {
                auto* pic = dynamic_cast<TagLib::ID3v2::AttachedPictureFrame*>(fr);
                if (!pic) continue;
                TagLib::ByteVector bv = pic->picture();
                unsigned int sz = bv.size();
                if (sz == 0 || sz > MAX_COVER) continue;
                const uint8_t* p = reinterpret_cast<const uint8_t*>(bv.data());
                if (!p) continue;
                out.assign(p, p + sz);
                return out;
            }
        } else if (ext == ".flac") {
            TagLib::FLAC::File f(wpath);
            if (!f.isValid()) return out;
            const auto& list = f.pictureList();
            for (auto* pic : list) {
                if (!pic) continue;
                TagLib::ByteVector bv = pic->data();
                unsigned int sz = bv.size();
                if (sz == 0 || sz > MAX_COVER) continue;
                const uint8_t* p = reinterpret_cast<const uint8_t*>(bv.data());
                if (!p) continue;
                out.assign(p, p + sz);
                return out;
            }
        } else if (ext == ".m4a" || ext == ".mp4" || ext == ".m4v" || ext == ".mov") {
            TagLib::MP4::File f(wpath);
            if (!f.isValid()) return out;
            auto* tag = f.tag();
            if (!tag) return out;
            auto list = tag->item("covr").toCoverArtList();
            for (auto& ca : list) {
                TagLib::ByteVector bv = ca.data();
                unsigned int sz = bv.size();
                if (sz == 0 || sz > MAX_COVER) continue;
                const uint8_t* p = reinterpret_cast<const uint8_t*>(bv.data());
                if (!p) continue;
                out.assign(p, p + sz);
                return out;
            }
        } else if (ext == ".ogg" || ext == ".opus") {
            TagLib::Ogg::Vorbis::File f(wpath);
            if (!f.isValid()) return out;
            auto* tag = f.tag();
            if (!tag) return out;
            auto pm = tag->properties();
            auto it = pm.find("METADATA_BLOCK_PICTURE");
            if (it == pm.end()) it = pm.find("metadata_block_picture");
            if (it != pm.end() && !it->second.isEmpty()) {
                std::string b64 = t2s(it->second.front());
                if (b64.size() > 100u * 1024u * 1024u) return out;
                std::string decoded;
                decoded.reserve(b64.size());
                int val = 0, valb = -8;
                for (unsigned char c : b64) {
                    if (c >= 'A' && c <= 'Z') val = (val << 6) + (c - 'A');
                    else if (c >= 'a' && c <= 'z') val = (val << 6) + (c - 'a' + 26);
                    else if (c >= '0' && c <= '9') val = (val << 6) + (c - '0' + 52);
                    else if (c == '+') val = (val << 6) + 62;
                    else if (c == '/') val = (val << 6) + 63;
                    else if (c == '=') break;
                    else continue;
                    valb += 6;
                    if (valb >= 0) { decoded += (char)((val >> valb) & 0xFF); valb -= 8; }
                }
                if (decoded.size() > 32 && decoded.size() < MAX_COVER) {
                    uint32_t mimeLen = ((uint8_t)decoded[8]) << 24
                                     | ((uint8_t)decoded[9]) << 16
                                     | ((uint8_t)decoded[10]) << 8
                                     | ((uint8_t)decoded[11]);
                    size_t off = 12u + mimeLen + 4u;
                    if (off < decoded.size()) {
                        uint32_t descLen = ((uint8_t)decoded[12 + mimeLen]) << 24
                                         | ((uint8_t)decoded[12 + mimeLen + 1]) << 16
                                         | ((uint8_t)decoded[12 + mimeLen + 2]) << 8
                                         | ((uint8_t)decoded[12 + mimeLen + 3]);
                        off = 12u + mimeLen + 4u + descLen + 16u;
                        if (off < decoded.size() && decoded.size() - off < MAX_COVER)
                            out.assign(decoded.begin() + off, decoded.end());
                    }
                }
            }
        }
    } catch (...) {}
    return out;
}

SDL_Texture* Metadata::read_cover_texture(SDL_Renderer* r, const std::string& path) {
    auto bytes = read_cover(path);
    if (bytes.empty()) return nullptr;
    SDL_RWops* rw = SDL_RWFromConstMem(bytes.data(), (int)bytes.size());
    if (!rw) return nullptr;
    SDL_Surface* surf = IMG_Load_RW(rw, 1);
    if (!surf) return nullptr;
    SDL_Texture* tex = SDL_CreateTextureFromSurface(r, surf);
    SDL_FreeSurface(surf);
    return tex;
}

const std::set<std::string> MusicLibrary::SUPPORTED_EXTS = {
    ".mp3", ".flac", ".m4a", ".mp4", ".ogg", ".wav", ".aiff", ".aif",
    ".webm", ".avi", ".mkv", ".mov", ".m4v"
};

MusicLibrary::MusicLibrary() {
    std::string home = get_env("USERPROFILE");
    if (home.empty()) home = get_env("HOME");
    if (home.empty()) home = ".";
    cache_file_ = U8P(home) / ".melroms_cache.json";
    load_cache();
}

MusicLibrary::~MusicLibrary() {
    if (cache_save_thread_.joinable()) cache_save_thread_.join();
}

std::string MusicLibrary::get_cache_key(const std::string& path) const { return path; }

int MusicLibrary::extract_track_from_filename(const std::string& name) const {
    size_t i = 0;
    while (i < name.size() && std::isdigit((unsigned char)name[i])) i++;
    if (i > 0 && i < name.size() &&
        (name[i] == ' ' || name[i] == '.' || name[i] == '_' || name[i] == '-')) {
        try { return std::stoi(name.substr(0, i)); } catch (...) {}
    }
    auto pos = to_lower(name).find("track");
    if (pos != std::string::npos) {
        size_t j = pos + 5;
        while (j < name.size() && !std::isdigit((unsigned char)name[j])) j++;
        size_t k = j;
        while (k < name.size() && std::isdigit((unsigned char)name[k])) k++;
        if (k > j) { try { return std::stoi(name.substr(j, k - j)); } catch (...) {} }
    }
    return 0;
}

MetadataResult MusicLibrary::get_file_metadata(const std::string& path) {
    std::string key = get_cache_key(path);
    {
        std::lock_guard<std::mutex> lk(metadata_mutex_);
        auto it = metadata_cache_.find(key);
        if (it != metadata_cache_.end()) return it->second;
    }
    MetadataResult m = Metadata::read(path);
    {
        std::lock_guard<std::mutex> lk(metadata_mutex_);
        metadata_cache_[key] = m;
    }
    return m;
}

SDL_Texture* MusicLibrary::get_folder_cover(SDL_Renderer* r, const std::string& path) {
    if (path.find("::") != std::string::npos) return nullptr;
    std::string folder = dirname_of(path);
    if (folder.empty()) return nullptr;
    static const char* std_names[] = {
        "cover.png", "cover.jpg", "cover.jpeg",
        "folder.png", "folder.jpg", "folder.jpeg",
        "album.png", "album.jpg", "album.jpeg",
        "albumart.png", "albumart.jpg", "albumart.jpeg",
        "art.png", "art.jpg", "art.jpeg",
        "front.png", "front.jpg", "front.jpeg",
        "Cover.png", "Cover.jpg", "Cover.jpeg",
        "Folder.png", "Folder.jpg", "Folder.jpeg",
    };
    auto load_image = [&](const std::string& image_path) -> SDL_Texture* {
        if (!fs::exists(U8P(image_path))) return nullptr;
        SDL_Surface* surface = IMG_Load(image_path.c_str());
        if (!surface) return nullptr;
        SDL_Texture* texture = SDL_CreateTextureFromSurface(r, surface);
        SDL_FreeSurface(surface);
        return texture;
    };
    auto try_named_covers = [&](const std::string& cover_folder) -> SDL_Texture* {
        for (auto name : std_names) {
            if (SDL_Texture* texture = load_image(join_path(cover_folder, name)))
                return texture;
        }
        std::string base = basename_no_ext(cover_folder);
        for (auto ext : {".png", ".jpg", ".jpeg", ".PNG", ".JPG", ".JPEG", ".webp", ".WEBP"}) {
            if (SDL_Texture* texture = load_image(join_path(cover_folder, base + ext)))
                return texture;
        }
        return nullptr;
    };
    if (SDL_Texture* texture = try_named_covers(folder)) {
        album_art_cache_[path] = texture;
        album_art_retry_after_.erase(path);
        return texture;
    }
    std::string parent_folder = dirname_of(folder);
    if (!parent_folder.empty() && parent_folder != folder) {
        if (SDL_Texture* texture = try_named_covers(parent_folder)) {
            album_art_cache_[path] = texture;
            album_art_retry_after_.erase(path);
            return texture;
        }
    }

    std::string track_base = basename_no_ext(path);
    for (auto ext : {".jpg", ".jpeg", ".png", ".webp", ".JPG", ".JPEG", ".PNG"}) {
        std::string p = join_path(folder, track_base + ext);
        if (!fs::exists(U8P(p))) continue;
        if (SDL_Texture* t = load_image(p)) { album_art_cache_[path] = t; return t; }
    }
    try {
        std::vector<std::string> candidates;
        for (auto& e : fs::directory_iterator(U8P(folder))) {
            if (!e.is_regular_file()) continue;
            std::string ext = to_lower(e.path().extension().string());
            if (ext != ".jpg" && ext != ".jpeg" && ext != ".png" &&
                ext != ".bmp" && ext != ".webp") continue;
            candidates.push_back(w_to_u8(e.path().wstring()));
        }
        if (!candidates.empty()) {
            size_t start = (size_t)rand_int(0, (int)candidates.size() - 1);
            for (size_t i = 0; i < candidates.size(); ++i) {
                auto& candidate = candidates[(start + i) % candidates.size()];
                if (SDL_Texture* texture = load_image(candidate)) {
                    album_art_cache_[path] = texture;
                    album_art_retry_after_.erase(path);
                    return texture;
                }
            }
        }

        std::vector<std::string> nearby_tracks;
        std::string current_path = to_lower(path);
        for (auto& e : fs::directory_iterator(U8P(folder))) {
            if (!e.is_regular_file()) continue;
            std::string ext = to_lower(e.path().extension().string());
            if (!SUPPORTED_EXTS.count(ext)) continue;
            std::string candidate = w_to_u8(e.path().wstring());
            if (to_lower(candidate) != current_path)
                nearby_tracks.push_back(std::move(candidate));
        }
        if (!nearby_tracks.empty()) {
            size_t start = (size_t)rand_int(0, (int)nearby_tracks.size() - 1);
            size_t attempts = std::min<size_t>(nearby_tracks.size(), 16);
            for (size_t i = 0; i < attempts; ++i) {
                const std::string& candidate =
                    nearby_tracks[(start + i) % nearby_tracks.size()];
                if (SDL_Texture* texture = Metadata::read_cover_texture(r, candidate)) {
                    album_art_cache_[path] = texture;
                    album_art_retry_after_.erase(path);
                    return texture;
                }
            }
        }
    } catch (...) {}
    return nullptr;
}

SDL_Texture* MusicLibrary::get_album_art(SDL_Renderer* r, const std::string& path) {
    auto it = album_art_cache_.find(path);
    if (it != album_art_cache_.end() && it->second) return it->second;
    double now = now_seconds();
    auto retry = album_art_retry_after_.find(path);
    if (retry != album_art_retry_after_.end() && now < retry->second) return nullptr;
    if (path.find("::") != std::string::npos) {
        SDL_Texture* folder = get_folder_cover(r, path);
        if (folder) { album_art_cache_[path] = folder; return folder; }
        album_art_cache_[path] = nullptr;
        album_art_retry_after_[path] = now + 5.0;
        return nullptr;
    }
    SDL_Texture* tex = nullptr;
    try { tex = Metadata::read_cover_texture(r, path); } catch (...) {}
    if (!tex) tex = get_folder_cover(r, path);
    album_art_cache_[path] = tex;
    if (tex) album_art_retry_after_.erase(path);
    else album_art_retry_after_[path] = now + 5.0;
    return tex;
}
void MusicLibrary::prune_excluded() {
    if (exclude_root_.empty()) {
        std::cerr << "[Library] exclude_root_ is empty, nothing pruned\n";
        return;
    }


    auto norm = [](std::string s) {
        for (auto& c : s) {
            if (c == '/') c = '\\';
            else c = (char)std::tolower((unsigned char)c);
        }
        return s;
    };
    std::string r = norm(exclude_root_.string());
    if (!r.empty() && r.back() != '\\') r += '\\';

    std::cerr << "[Library] pruning artists under: " << r << "\n";

    size_t removed_tracks = 0, removed_artists = 0;

    for (auto& artist : artists) {
        size_t before = artist.tracks.size();
        artist.tracks.erase(
            std::remove_if(artist.tracks.begin(), artist.tracks.end(),
                [&](const Track& t){

                    std::string p = t.path;
                    auto sep = p.find("::");
                    if (sep != std::string::npos) p = p.substr(0, sep);
                    p = norm(p);
                    return p.size() >= r.size() &&
                           p.compare(0, r.size(), r) == 0;
                }),
            artist.tracks.end());
        removed_tracks += before - artist.tracks.size();
    }

    size_t before_artists = artists.size();
    artists.erase(
        std::remove_if(artists.begin(), artists.end(),
            [](const Artist& a){ return a.tracks.empty(); }),
        artists.end());
    removed_artists = before_artists - artists.size();

    total_tracks = 0;
    for (auto& a : artists) total_tracks += (int)a.tracks.size();

    std::cerr << "[Library] pruned " << removed_tracks << " tracks, "
              << removed_artists << " empty artists. Remaining: "
              << artists.size() << " artists, "
              << total_tracks << " tracks\n";
}

std::vector<Track> MusicLibrary::scan_directory(const std::string& dir, bool recursive, bool* scan_ok) {
    std::vector<Track> out;
    fs::path root = U8P(dir);
    if (scan_ok) *scan_ok = false;
    if (!fs::exists(root)) return out;
    try {
        fs::recursive_directory_iterator end;
        for (fs::recursive_directory_iterator it(root); it != end; ++it) {
            const auto& entry = *it;
            if (!recursive && entry.is_directory()) it.disable_recursion_pending();
            if (!entry.is_regular_file()) continue;
            std::string name = w_to_u8(entry.path().filename().wstring());
            if (!name.empty() && name[0] == '.') continue;
            std::string ext = to_lower(w_to_u8(entry.path().extension().wstring()));
            if (SUPPORTED_EXTS.count(ext)) {
                try {
                    auto sz = (int64_t)fs::file_size(entry.path());
                    if (sz <= 0) continue;
                    Track t;
                    t.name = name;
                    t.path = w_to_u8(entry.path().wstring());
                    t.size = sz;
                    out.push_back(t);
                } catch (...) {}
            } else if (ext == ".zip") {
                std::string zpath = w_to_u8(entry.path().wstring());
                int err = 0;
                zip_t* z = zip_open(zpath.c_str(), ZIP_RDONLY, &err);
                if (!z) continue;
                zip_int64_t n = zip_get_num_entries(z, 0);
                for (zip_int64_t i = 0; i < n; ++i) {
                    const char* inner = zip_get_name(z, i, 0);
                    if (!inner) continue;
                    std::string iname = inner;
                    std::string iext = to_lower(fs::path(iname).extension().string());
                    if (!SUPPORTED_EXTS.count(iext)) continue;
                    zip_stat_t st;
                    if (zip_stat_index(z, i, 0, &st) == 0) {
                        Track t;
                        t.name = fs::path(iname).filename().string();
                        t.path = zpath + "::" + iname;
                        t.size = (int64_t)st.size;
                        out.push_back(t);
                    }
                }
                zip_close(z);
            }
        }
    } catch (const fs::filesystem_error& e) {
        std::cerr << "[Library] Could not scan " << dir << ": " << e.what() << "\n";
        return out;
    }
    if (scan_ok) *scan_ok = true;
    return out;
}

bool MusicLibrary::rebuild(const std::vector<std::string>& folders,
                           const std::vector<std::string>& excluded_folders,
                           bool include_root, bool recursive, int grouping) {
    std::vector<std::string> roots = folders;
    if (include_root && !base_path.empty()) roots.push_back(base_path);
    auto key = [](const fs::path& p) {
        std::error_code ec;
        fs::path resolved = fs::weakly_canonical(p, ec);
        if (ec) resolved = p.lexically_normal();
        return to_lower(w_to_u8(resolved.wstring()));
    };
    auto inside = [](const std::string& path, const std::string& root) {
        if (root.empty() || path.size() < root.size() || path.compare(0, root.size(), root) != 0)
            return false;
        return path.size() == root.size() || root.back() == '\\' || root.back() == '/' ||
               path[root.size()] == '\\' || path[root.size()] == '/';
    };
    for (const auto& root : roots) {
        std::error_code ec;
        if (!fs::is_directory(U8P(root), ec) || ec) {
            std::cerr << "[Library] Folder unavailable, keeping current library: " << root << "\n";
            return false;
        }
    }
    std::stable_sort(roots.begin(), roots.end(), [&](const std::string& a, const std::string& b) {
        return key(U8P(a)).size() > key(U8P(b)).size();
    });
    std::map<std::string, Artist> groups;
    std::set<std::string> seen;
    const std::string excluded = exclude_root_.empty() ? "" : key(exclude_root_);
    std::vector<std::string> excluded_keys;
    for (const auto& folder : excluded_folders)
        if (!folder.empty()) excluded_keys.push_back(key(U8P(folder)));
    for (const auto& artist : artists) {
        for (const auto& track : artist.tracks) {
            std::string path = track.path.substr(0, track.path.find("::"));
            if (!excluded.empty() && inside(key(U8P(path)), excluded)) {
                if (!seen.insert(key(U8P(path)) + track.path.substr(path.size())).second)
                    continue;
                groups["YouTube"].name = "YouTube";
                groups["YouTube"].tracks.push_back(track);
            }
        }
    }
    for (const auto& root : roots) {
        const fs::path root_path = U8P(root);
        fs::path named_root = root_path;
        if (named_root.filename().empty()) named_root = named_root.parent_path();
        const std::string root_name = w_to_u8(named_root.filename().wstring());
        bool scan_ok = false;
        auto tracks = scan_directory(root, recursive, &scan_ok);
        if (!scan_ok) return false;
        for (auto& track : tracks) {
            std::string path = track.path.substr(0, track.path.find("::"));
            std::string path_key = key(U8P(path));
            bool ignored = std::any_of(excluded_keys.begin(), excluded_keys.end(),
                [&](const std::string& folder) { return inside(path_key, folder); });
            if (ignored) continue;
            if ((!excluded.empty() && inside(path_key, excluded)) ||
                !seen.insert(path_key + track.path.substr(path.size())).second) continue;
            std::string name;
            if (grouping == 1) {
                name = root_name;
            } else if (grouping == 2) {
                name = w_to_u8(U8P(path).parent_path().filename().wstring());
            } else if (grouping == 3) {
                name = get_file_metadata(path).artist;
            } else if (grouping == 4) {
                name = "All music";
            } else {
                std::error_code ec;
                fs::path rel = fs::relative(U8P(path), root_path, ec);
                if (!ec && rel.begin() != rel.end())
                    name = w_to_u8((*rel.begin()).wstring());
            }
            if (name.empty()) name = "Unknown Artist";
            auto& group = groups[name];
            group.name = name;
            if (grouping != 3) track.artist = name;
            group.tracks.push_back(std::move(track));
        }
    }
    std::vector<Artist> result;
    for (auto& item : groups) result.push_back(std::move(item.second));
    std::sort(result.begin(), result.end(), [](const Artist& a, const Artist& b) {
        return to_lower(a.name) < to_lower(b.name);
    });
    artists = std::move(result);
    track_cache_.clear();
    total_tracks = 0;
    for (const auto& artist : artists) total_tracks += (int)artist.tracks.size();
    save_cache();
    return true;
}

std::vector<Artist> MusicLibrary::organize_by_artist(const std::vector<Track>& files) {
    std::map<std::string, Artist> by_artist;
    for (const auto& f : files) {
        std::string artist_name = "Unknown Artist";
        if (!base_path.empty()) {
            try {
                std::string fs_path = f.path;
                auto pos = fs_path.find("::");
                if (pos != std::string::npos) fs_path = fs_path.substr(0, pos);
                auto rel = fs::relative(U8P(fs_path), U8P(base_path));
                std::string first = w_to_u8((*rel.begin()).wstring());
                if (first != "." && first != "..") artist_name = first;
            } catch (...) {}
        }
        auto& a = by_artist[artist_name];
        a.name = artist_name;
        Track t = f;
        t.artist = artist_name;
        a.tracks.push_back(t);
    }
    std::vector<Artist> out;
    for (auto& [_, a] : by_artist) out.push_back(a);
    std::sort(out.begin(), out.end(), [](const Artist& x, const Artist& y) {
        return to_lower(x.name) < to_lower(y.name);
    });
    return out;
}

int64_t MusicLibrary::get_file_size(const std::string& path) const {
    try {
        auto pos = path.find("::");
        if (pos != std::string::npos) {
            std::string zp = path.substr(0, pos);
            std::string inner = path.substr(pos + 2);
            int err = 0;
            zip_t* z = zip_open(zp.c_str(), ZIP_RDONLY, &err);
            if (!z) return 0;
            zip_stat_t st;
            int64_t sz = 0;
            if (zip_stat(z, inner.c_str(), 0, &st) == 0) sz = (int64_t)st.size;
            zip_close(z);
            return sz;
        }
        return (int64_t)fs::file_size(U8P(path));
    } catch (...) { return 0; }
}

std::vector<Track>& MusicLibrary::get_files_in_artist(int idx) {
    static std::vector<Track> empty;
    if (idx < 0 || idx >= (int)artists.size()) return empty;
    auto it = track_cache_.find(std::to_string(idx));
    if (it == track_cache_.end()) {
        track_cache_[std::to_string(idx)] = artists[idx].tracks;
        return track_cache_[std::to_string(idx)];
    }
    return it->second;
}

Track& MusicLibrary::lazy_load_metadata(Track& t) {
    if (t.is_youtube() || t.is_deezer()) return t;
    if (t.path.empty()) return t;

    bool need_title = t.title.empty() || t.album.empty();
    bool need_dur   = t.raw_duration <= 0 || t.duration_str.empty() || t.duration_str == "??:??";
    if (!need_title && !need_dur) return t;

    std::string key = get_cache_key(t.path);
    MetadataResult m;
    bool found = false;
    {
        std::lock_guard<std::mutex> lk(metadata_mutex_);
        auto it = metadata_cache_.find(key);
        if (it != metadata_cache_.end()) { m = it->second; found = true; }
    }

    if (!found) return t;

    if (t.title.empty())       t.title        = m.title;
    if (m.artist != "Unknown Artist" && !m.artist.empty()) t.artist = m.artist;
    else if (t.artist.empty()) t.artist       = m.artist;
    if (t.album.empty())       t.album        = m.album;
    if (t.raw_duration <= 0)   t.raw_duration = m.raw_duration;
    if (t.duration_str.empty() || t.duration_str == "??:??") t.duration_str = m.duration;
    if (t.track_number == 0)   t.track_number = m.track_number;
    return t;
}
bool MusicLibrary::select_and_update_path(SDL_Window*) {
    std::string folder = FileDialog::pick_folder("Select Music Library Folder");
    if (folder.empty()) return false;
    base_path = folder;
    artists.clear();
    track_cache_.clear();
    {
        std::lock_guard<std::mutex> lk(metadata_mutex_);
        metadata_cache_.clear();
    }
    auto files = scan_directory(folder);
    artists = organize_by_artist(files);
    total_tracks = 0;
    for (auto& a : artists) total_tracks += (int)a.tracks.size();
    save_cache();
    return true;
}

std::vector<Track> MusicLibrary::search(const std::string& query) {
    std::vector<Track> out;
    if (query.size() < 2) return out;
    std::string q = to_lower(query);
    for (auto& a : artists) {
        std::string al = to_lower(a.name);
        for (auto& t : a.tracks) {
            bool hit =
                to_lower(t.name).find(q)   != std::string::npos ||
                to_lower(t.title).find(q)  != std::string::npos ||
                to_lower(t.album).find(q)  != std::string::npos ||
                to_lower(t.artist).find(q) != std::string::npos ||
                al.find(q)                 != std::string::npos;
            if (hit) {
                Track c = t;
                c.artist = a.name;
                out.push_back(c);
            }
        }
    }
    return out;
}

void MusicLibrary::load_cache() {
    try {
        if (!fs::exists(cache_file_)) return;
        std::ifstream f(cache_file_);
        if (!f) return;
        json j;
        f >> j;
        base_path = j.value("base_path", "");
        if (!base_path.empty() && !fs::exists(U8P(base_path))) {
            base_path.clear();
            artists.clear();
            {
                std::lock_guard<std::mutex> lk(metadata_mutex_);
                metadata_cache_.clear();
            }
            total_tracks = 0;
            return;
        }
        artists.clear();
        for (auto& ja : j["artists"]) {
            Artist a;
            a.name = ja.value("name", "");
            for (auto& jt : ja["tracks"]) {
                Track t;
                t.path         = jt.value("path", "");
                t.name         = jt.value("name", "");
                t.title        = jt.value("title", "");
                t.artist       = jt.value("artist", "");
                t.album        = jt.value("album", "");
                t.size         = jt.value("size", (int64_t)0);
                t.raw_duration = jt.value("raw_duration", 0.0);
                t.duration_str = jt.value("duration_str", std::string("??:??"));
                t.track_number = jt.value("track_number", 0);
                a.tracks.push_back(std::move(t));
            }
            artists.push_back(std::move(a));
        }
        total_tracks = 0;
        for (auto& a : artists) total_tracks += (int)a.tracks.size();
    } catch (...) {}
}

void MusicLibrary::save_cache() {
    if (cache_save_thread_.joinable()) cache_save_thread_.join();
    std::string bp = base_path;
    std::vector<Artist> artists_copy;
    {
        std::lock_guard<std::mutex> lk(metadata_mutex_);
        artists_copy = artists;
        for (auto& a : artists_copy) {
            for (auto& t : a.tracks) {
                bool need_dur = t.raw_duration <= 0 || t.duration_str.empty() ||
                                t.duration_str == "??:??";
                if (!need_dur && !t.title.empty() && !t.album.empty()) continue;
                auto it = metadata_cache_.find(t.path);
                if (it == metadata_cache_.end()) continue;
                const auto& m = it->second;
                if (t.title.empty()) t.title = m.title;
                if (m.artist != "Unknown Artist" && !m.artist.empty()) t.artist = m.artist;
                else if (t.artist.empty()) t.artist = m.artist;
                if (t.album.empty()) t.album = m.album;
                if (t.raw_duration <= 0) t.raw_duration = m.raw_duration;
                if (t.duration_str.empty() || t.duration_str == "??:??")
                    t.duration_str = m.duration;
                if (t.track_number == 0) t.track_number = m.track_number;
            }
        }
    }
    cache_save_thread_ = std::thread(
        [this, bp = std::move(bp), artists_copy = std::move(artists_copy)]() {
            try {
                json j;
                j["base_path"] = bp;
                j["artists"] = json::array();
                for (auto& a : artists_copy) {
                    json ja;
                    ja["name"] = a.name;
                    ja["tracks"] = json::array();
                    for (auto& t : a.tracks) {
                        json jt;
                        jt["path"]         = t.path;
                        jt["name"]         = t.name;
                        jt["title"]        = t.title;
                        jt["artist"]       = t.artist;
                        jt["album"]        = t.album;
                        jt["size"]         = t.size;
                        jt["raw_duration"] = t.raw_duration;
                        jt["duration_str"] = t.duration_str;
                        jt["track_number"] = t.track_number;
                        ja["tracks"].push_back(std::move(jt));
                    }
                    j["artists"].push_back(std::move(ja));
                }
                std::ofstream f(cache_file_);
                f << j.dump();
            } catch (...) {}
        });
}

namespace {

struct ProcResult { int exit_code = -1; std::string out; };

ProcResult run_hidden(const std::wstring& cmdline) {
    ProcResult res;
#ifdef _WIN32
    SECURITY_ATTRIBUTES sa = { sizeof(sa), nullptr, TRUE };
    HANDLE rOut = nullptr, wOut = nullptr;
    if (!CreatePipe(&rOut, &wOut, &sa, 0)) return res;
    SetHandleInformation(rOut, HANDLE_FLAG_INHERIT, 0);
    STARTUPINFOW si = { sizeof(si) };
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdOutput = wOut;
    si.hStdError  = wOut;
    si.hStdInput  = GetStdHandle(STD_INPUT_HANDLE);
    PROCESS_INFORMATION pi = {};
    std::wstring cmd = cmdline;
    BOOL ok = CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, TRUE,
                             CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
    CloseHandle(wOut);
    if (!ok) { CloseHandle(rOut); return res; }
    char buf[4096];
    DWORD n = 0;
    while (ReadFile(rOut, buf, sizeof(buf), &n, nullptr) && n > 0) res.out.append(buf, n);
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 0;
    GetExitCodeProcess(pi.hProcess, &code);
    res.exit_code = (int)code;
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    CloseHandle(rOut);
#endif
    return res;
}
std::string exe_dir() {
#ifdef _WIN32
    std::vector<wchar_t> buffer(32768, L'\0');
    DWORD length = GetModuleFileNameW(nullptr, buffer.data(),
                                      static_cast<DWORD>(buffer.size()));
    if (length == 0 || length >= buffer.size()) return ".";
    return w_to_u8(fs::path(std::wstring(buffer.data(), length))
                       .parent_path().wstring());
#else
    return ".";
#endif
}
std::vector<std::string> candidate_bin_dirs() {
    std::vector<std::string> dirs;
    auto push = [&](const std::string& d) {
        if (d.empty()) return;
        for (auto& x : dirs) if (x == d) return;
        dirs.push_back(d);
    };
    std::string exe = exe_dir();
    push(exe);
    push(join_path(exe, "bin"));
    push(join_path(exe, "melroms_bin"));
    std::string parent = dirname_of(exe);
    if (!parent.empty() && parent != exe) {
        push(parent);
        push(join_path(parent, "melroms_bin"));
        std::string grand = dirname_of(parent);
        if (!grand.empty() && grand != parent) {
            push(join_path(grand, "melroms_bin"));
            push(grand);
        }
    }
#ifdef _WIN32
    {
        char cwd[MAX_PATH] = {0};
        if (GetCurrentDirectoryA(MAX_PATH, cwd)) push(std::string(cwd));
    }
    {
        std::vector<char> env(32768, 0);
        DWORD n = GetEnvironmentVariableA("PATH", env.data(), (DWORD)env.size());
        if (n > 0 && n < env.size()) {
            std::string path(env.data(), n);
            std::istringstream ss(path);
            std::string entry;
            while (std::getline(ss, entry, ';'))
                if (!entry.empty()) push(entry);
        }
    }
#endif
    return dirs;
}

std::string find_ytdlp() {
    for (auto& d : candidate_bin_dirs()) {
        std::string p = join_path(d, "yt-dlp.exe");
        if (fs::exists(U8P(p))) {
            for (auto& c : p) if (c == '/') c = '\\';
            std::cerr << "[YT] found yt-dlp: " << p << "\n";
            return p;
        }
    }
    std::cerr << "[YT] yt-dlp.exe NOT FOUND, falling back to PATH\n";
    return "yt-dlp.exe";
}

std::string find_ffmpeg() {
    for (auto& d : candidate_bin_dirs()) {
        std::string p = join_path(d, "ffmpeg.exe");
        if (fs::exists(U8P(p))) {
            for (auto& c : p) if (c == '/') c = '\\';
            std::cerr << "[YT] found ffmpeg: " << p << "\n";
            return p;
        }
    }
    std::cerr << "[YT] ffmpeg.exe NOT FOUND, falling back to PATH\n";
    return "ffmpeg.exe";
}
std::string find_cookies_file() {
    std::string dir = exe_dir();
    { std::string p = join_path(dir, "cookies.txt");
      if (fs::exists(U8P(p))) return p; }
    { std::string p = join_path(join_path(dir, "bin"), "cookies.txt");
      if (fs::exists(U8P(p))) return p; }
    {
        auto slash = dir.find_last_of("/\\");
        if (slash != std::string::npos) {
            std::string parent = dir.substr(0, slash);
            std::string p = join_path(join_path(parent, "melroms_bin"), "cookies.txt");
            if (fs::exists(U8P(p))) return p;
        }
    }
    return "";
}
std::wstring to_wide(const std::string& s) { return u8_to_w(s); }

}

void maybe_update_ytdlp_() {
    static std::once_flag once_;
    std::call_once(once_, []() {
        std::string ytdlp = find_ytdlp();
        if (!fs::exists(U8P(ytdlp))) return;
        std::thread([](std::string exe) {
            std::string cmd = "\"" + exe + "\" -U --no-warnings";
            ProcResult pr = run_hidden(u8_to_w(cmd));
            if (pr.exit_code == 0) std::cerr << "[YT] update check ok\n";
            else std::cerr << "[YT] update check exit " << pr.exit_code << "\n";
        }, std::move(ytdlp)).detach();
    });
}

bool Metadata::video_size(const std::string& path, int& w, int& h) {
    w = h = 0;
    if (path.find("::") != std::string::npos) return false;
    std::string cmd = "\"" + find_ffmpeg() + "\" -hide_banner -i \"" + path + "\"";
    ProcResult pr = run_hidden(u8_to_w(cmd));
    size_t v = pr.out.find("Video:");
    if (v == std::string::npos) return false;
    size_t eol = pr.out.find('\n', v);
    std::string line = pr.out.substr(v, eol == std::string::npos ? std::string::npos : eol - v);
    static const std::regex re(R"([ ,](\d{2,5})x(\d{2,5})[ ,\[])");
    std::smatch m;
    if (!std::regex_search(line, m, re)) return false;
    w = std::stoi(m[1]); h = std::stoi(m[2]);
    return w > 0 && h > 0;
}

std::vector<Track> search_youtube(const std::string& query, int limit) {
    std::vector<Track> results;
    std::string url = find_ytdlp();
    bool is_url = url_is_youtube(query);
    std::string cookie_arg;
    {
        std::string ck = find_cookies_file();
        if (!ck.empty()) cookie_arg = " --cookies \"" + ck + "\"";
    }


    std::string cmd = "\"" + url + "\" --dump-json --flat-playlist --no-warnings";
    cmd += cookie_arg + " ";

    if (is_url) cmd += "--playlist-end " + std::to_string(limit) + " \"" + query + "\"";
    else        cmd += "\"ytsearch" + std::to_string(limit) + ":" + query + "\"";

    ProcResult pr = run_hidden(to_wide(cmd));
    if (pr.exit_code != 0) {
        std::cerr << "[YT] search exit " << pr.exit_code << "\n";
        return results;
    }
    std::istringstream ss(pr.out);
    std::string line;
    while (std::getline(ss, line)) {
        if (line.empty()) continue;
        try {
            auto j = json::parse(line);
            Track t;
            t.id = j.value("id", "");
            t.title = j.value("title", "Unknown");
            t.uploader = j.value("uploader", "Unknown");
            t.url = j.value("webpage_url", "");
            if (t.url.empty() && !t.id.empty()) t.url = "https://youtube.com/watch?v=" + t.id;
            t.raw_duration = j.value("duration", 0.0);
            t.thumbnail = j.value("thumbnail", "");
            if (t.thumbnail.empty() && j.contains("thumbnails") && j["thumbnails"].is_array()) {
                for (auto it = j["thumbnails"].rbegin(); it != j["thumbnails"].rend(); ++it) {
                    std::string u = it->value("url", "");
                    if (!u.empty()) { t.thumbnail = u; break; }
                }
            }
            if (t.thumbnail.empty() && !t.id.empty())
                t.thumbnail = "https://i.ytimg.com/vi/" + t.id + "/hqdefault.jpg";
            t.source = "youtube";
            t.name = t.title;
            results.push_back(t);
        } catch (...) {}
    }
    return results;
}

YouTubePlayer::YouTubePlayer(float v) : volume_(v) {}
YouTubePlayer::~YouTubePlayer() { stop(); }

void YouTubePlayer::set_download_folder(const std::string& folder) {
    if (folder.empty()) { download_folder_.clear(); return; }
    download_folder_ = U8P(folder);
    try { fs::create_directories(download_folder_); } catch (...) {}
}
bool YouTubePlayer::play(const std::string& url, double duration,
                         const std::string& title, const std::string& uploader) {
    std::lock_guard<std::mutex> lk(lock_);
    if (worker_.joinable()) worker_.join();
    stop_requested_.store(false);
    url_ = url; title_ = title; uploader_ = uploader; duration_ = duration;
    is_playing_.store(false); is_paused_.store(false);
    worker_ = std::thread(&YouTubePlayer::download_and_play_thread, this);
    return true;
}
void YouTubePlayer::pause() {
    if (is_playing_.load() && !is_paused_.load()) {
        Mix_PauseMusic();
        is_paused_.store(true);
        paused_at_ = now_seconds();
    }
}
void YouTubePlayer::resume() {
    if (is_playing_.load() && is_paused_.load()) {
        Mix_ResumeMusic();
        is_paused_.store(false);
    }
}
void YouTubePlayer::stop() {
    stop_requested_.store(true);
    if (is_playing_.load()) { Mix_HaltMusic(); is_playing_.store(false); is_paused_.store(false); }
    if (worker_.joinable()) worker_.join();
    cleanup_temp();
    stop_requested_.store(false);
}
void YouTubePlayer::set_volume(float v) {
    volume_ = std::clamp(v, 0.0f, 1.0f);
    if (is_playing_.load()) Mix_VolumeMusic((int)(MIX_MAX_VOLUME * volume_));
}
double YouTubePlayer::get_position() const {
    if (!is_playing_.load()) return 0.0;
    if (is_paused_.load()) return now_seconds() - paused_at_;
    auto now = std::chrono::steady_clock::now();
    return std::chrono::duration<double>(now - start_tp_).count();
}
void YouTubePlayer::set_position(double seconds) {
    if (!is_playing_.load() || temp_file_.empty()) return;
    seconds = std::max(0.0, std::min(seconds, duration_));
    Mix_HaltMusic();
    Mix_Music* m = Mix_LoadMUS(temp_file_.string().c_str());
    if (m) { Mix_PlayMusic(m, 1); Mix_SetMusicPosition(seconds); }
    start_tp_ = std::chrono::steady_clock::now() - std::chrono::milliseconds((long)(seconds * 1000));
    is_paused_.store(false);
}
void YouTubePlayer::cleanup_temp() {
    if (!temp_file_.empty() && fs::exists(temp_file_)) {
        bool keep = false;
        if (!download_folder_.empty()) {
            try {
                auto rel = fs::relative(temp_file_, download_folder_);
                if (!rel.empty() && rel.string().find("..") == std::string::npos) keep = true;
            } catch (...) {}
        }
        if (!keep) { try { fs::remove(temp_file_); } catch (...) {} }
    }
    temp_file_.clear();
}

fs::path YouTubePlayer::download_audio_sync(const std::string& url,
                                             const std::string& cookies_path,
                                             const fs::path& out_no_ext) {
    std::string ytdlp = find_ytdlp();
    std::string base  = out_no_ext.string();
    std::string ffmpeg = find_ffmpeg();
    if (!fs::exists(U8P(ffmpeg))) {
        std::string ydir = dirname_of(ytdlp);
        std::string same = join_path(ydir, "ffmpeg.exe");
        if (fs::exists(U8P(same))) ffmpeg = same;
    }
    bool have_ffmpeg = fs::exists(U8P(ffmpeg));

    std::string cookie_arg;
    if (!cookies_path.empty() && fs::exists(cookies_path))
        cookie_arg = " --cookies \"" + cookies_path + "\"";
    else {
        std::string ck = find_cookies_file();
        if (!ck.empty()) cookie_arg = " --cookies \"" + ck + "\"";
    }

    const char* clients[] = { "", "tv_embedded", "android_vr" };

    for (auto client : clients) {
        for (auto ext : {".mp3", ".m4a", ".webm", ".opus", ".mp4", ".aac",
                         ".part", ".ytdl"}) {
            std::error_code ec;
            fs::remove(base + ext, ec);
        }
        std::string cmd = "\"" + ytdlp + "\"";
        cmd += " --no-playlist --no-warnings --no-progress";
        if (*client) cmd += " --extractor-args \"youtube:player_client=" + std::string(client) + "\"";
        if (have_ffmpeg) {
            cmd += " -x --audio-format mp3 --audio-quality 192";
            cmd += " --embed-thumbnail --convert-thumbnails jpg";
            cmd += " --ffmpeg-location \"" + ffmpeg + "\"";
        } else {
            cmd += " -f \"bestaudio[ext=m4a]/bestaudio[ext=mp3]/bestaudio[ext=opus]/bestaudio/best\"";
        }
        cmd += cookie_arg;
        cmd += " -o \"" + base + ".%(ext)s\"";
        cmd += " \"" + url + "\"";
        ProcResult pr = run_hidden(to_wide(cmd));
        std::string got_ext;
        for (auto ext : {".mp3", ".m4a", ".opus", ".webm", ".aac"}) {
            std::error_code ec;
            if (fs::exists(base + ext, ec)) { got_ext = ext; break; }
        }
        if (got_ext.empty() && !have_ffmpeg) {
            std::error_code ec;
            if (fs::exists(base + ".mp4", ec)) got_ext = ".mp4";
        }
        if (!got_ext.empty() && got_ext != ".mp4") return fs::path(base + got_ext);
        for (auto ext : {".mp3", ".m4a", ".webm", ".opus", ".mp4", ".aac",
                         ".part", ".ytdl"}) {
            std::error_code ec;
            fs::remove(base + ext, ec);
        }
    }
    return {};
}

fs::path YouTubePlayer::download_video_sync(const std::string& url,
                                             const std::string& cookies_path,
                                             const fs::path& out_no_ext) {
    std::string ytdlp  = find_ytdlp();
    std::string base   = out_no_ext.string();
    std::string ffmpeg = find_ffmpeg();
    bool have_ffmpeg   = fs::exists(U8P(ffmpeg));

    std::string cookie_arg;
    if (!cookies_path.empty() && fs::exists(cookies_path))
        cookie_arg = " --cookies \"" + cookies_path + "\"";
    else {
        std::string ck = find_cookies_file();
        if (!ck.empty()) cookie_arg = " --cookies \"" + ck + "\"";
    }


    const char* clients[] = { "", "tv_embedded", "android_vr" };

    for (auto client : clients) {
        for (auto ext : {".mp4", ".mkv", ".webm", ".jpg", ".jpeg", ".webp",
                         ".part", ".ytdl"}) {
            std::error_code ec;
            fs::remove(base + ext, ec);
        }
        std::string cmd = "\"" + ytdlp + "\"";
        cmd += " --no-playlist --no-warnings --no-progress";
        if (*client) cmd += " --extractor-args \"youtube:player_client=" + std::string(client) + "\"";
        cmd += " -f \"bv*[vcodec!=none]+ba/b[vcodec!=none]\"";
        cmd += " --merge-output-format mp4";
        cmd += " --write-thumbnail --convert-thumbnails jpg";
        if (have_ffmpeg) cmd += " --ffmpeg-location \"" + ffmpeg + "\"";
        cmd += cookie_arg;
        cmd += " -o \"" + base + ".%(ext)s\"";
        cmd += " \"" + url + "\"";
        ProcResult pr = run_hidden(to_wide(cmd));
        std::cerr << "[VideoDL] client=" << client
                  << " exit=" << pr.exit_code << "\n";
        std::string got_ext;
        for (auto ext : {".mp4", ".mkv", ".webm"}) {
            std::error_code ec;
            if (fs::exists(base + ext, ec)) { got_ext = ext; break; }
        }
        if (!got_ext.empty()) return fs::path(base + got_ext);
        for (auto ext : {".mp4", ".mkv", ".webm", ".part", ".ytdl"}) {
            std::error_code ec;
            fs::remove(base + ext, ec);
        }
    }
    return {};
}

bool YouTubePlayer::download_via_ytdlp(const fs::path& out_no_ext) {
    std::string cookie = cookies_path_;
    if (cookie.empty()) cookie = find_cookies_file();
    fs::path result = download_audio_sync(url_, cookie, out_no_ext);
    if (result.empty()) {
        std::cerr << "[YT] download failed for " << url_ << "\n";
        return false;
    }
    std::cerr << "[YT] downloaded to " << result << "\n";
    return true;
}
void YouTubePlayer::download_and_play_thread() {
    try {
        if (stop_requested_.load()) return;
        fs::path target;
        if (!download_folder_.empty()) {
            std::string artist = sanitize_filename(uploader_.empty() ? "Unknown" : uploader_);
            std::string title  = sanitize_filename(title_.empty() ? "video" : title_);
            std::string fname  = (artist != "Unknown")
                               ? (artist + " - " + title + ".mp3")
                               : (title + ".mp3");
            target = download_folder_ / U8P(fname);
        } else {
            fs::path tmp = fs::temp_directory_path();
            std::string uid = std::to_string(rand_int(10000000, 99999999));
            target = tmp / ("ytaudio_" + uid + ".mp3");
        }
        if (!fs::exists(target) || fs::file_size(target) < 1024) {
            fs::path noext = target;
            noext.replace_extension("");
            if (!download_via_ytdlp(noext)) throw std::runtime_error("yt-dlp download failed");
            std::string base = w_to_u8(noext.wstring());
            for (auto ext : {".mp3", ".m4a", ".webm", ".opus", ".mp4", ".aac"}) {
                if (fs::exists(U8P(base + ext))) { target = U8P(base + ext); break; }
            }
        }
        if (stop_requested_.load()) return;
        if (!fs::exists(target) || fs::file_size(target) < 1024)
            throw std::runtime_error("Downloaded file is empty");
        temp_file_ = target;
        std::string path_utf8 = w_to_u8(target.wstring());
        Mix_Music* m = Mix_LoadMUS(path_utf8.c_str());
        if (!m) throw std::runtime_error(std::string("Mix_LoadMUS: ") + Mix_GetError());
        if (Mix_PlayMusic(m, 1) != 0) throw std::runtime_error("Mix_PlayMusic failed");
        Mix_VolumeMusic((int)(MIX_MAX_VOLUME * volume_));
        start_tp_ = std::chrono::steady_clock::now();
        is_playing_.store(true);
        is_paused_.store(false);
        while (!stop_requested_.load() && (Mix_PlayingMusic() || is_paused_.load()))
            std::this_thread::sleep_for(std::chrono::milliseconds(200));
        if (!stop_requested_.load()) track_ended.store(true);
        is_playing_.store(false);
        if (download_folder_.empty()) cleanup_temp();
    } catch (const std::exception& e) {
        std::cerr << "YouTube error: " << e.what() << "\n";
        if (app_) app_->show_download_error(std::string("Download error: ") + e.what());
        is_playing_.store(false);
        cleanup_temp();
    }
}

VideoPlayer::VideoPlayer() {}
VideoPlayer::~VideoPlayer() { stop(); }

bool VideoPlayer::start(const std::string& ffmpeg_exe, const std::string& path,
                        int out_w, int out_h, int fps, double start_offset_seconds,
                        std::function<double()> audio_pos_fn) {
#ifdef _WIN32
    stop();
    if (!fs::exists(U8P(ffmpeg_exe))) { std::cerr << "[Video] ffmpeg not found: " << ffmpeg_exe << "\n"; return false; }
    if (!fs::exists(U8P(path))) { std::cerr << "[Video] file not found: " << path << "\n"; return false; }
    out_w_ = out_w; out_h_ = out_h; fps_ = std::max(1, fps);
    ffmpeg_ = ffmpeg_exe; path_ = path;
    start_offset_ = start_offset_seconds;
    audio_pos_fn_ = std::move(audio_pos_fn);
    std::string vf = "scale=" + std::to_string(out_w) + ":" + std::to_string(out_h) +
        ":force_original_aspect_ratio=decrease," +
        "pad=" + std::to_string(out_w) + ":" + std::to_string(out_h) + ":(ow-iw)/2:(oh-ih)/2:black";
    char ss_buf[64] = "";
    if (start_offset_seconds > 0.01)
        std::snprintf(ss_buf, sizeof(ss_buf), " -ss %.3f", start_offset_seconds);
    std::string cmd =
        "\"" + ffmpeg_exe + "\" -loglevel quiet -re" + std::string(ss_buf) +
        " -probesize 32M -analyzeduration 100M"
        " -i \"" + path + "\" -an"
        " -vf \"" + vf + "\""
        " -r " + std::to_string(fps_) +
        " -f rawvideo -pix_fmt rgba - ";
    SECURITY_ATTRIBUTES sa = { sizeof(sa), nullptr, TRUE };
    HANDLE rOut = nullptr, wOut = nullptr;
    if (!CreatePipe(&rOut, &wOut, &sa, 0)) { std::cerr << "[Video] CreatePipe failed\n"; return false; }
    SetHandleInformation(rOut, HANDLE_FLAG_INHERIT, 0);
    STARTUPINFOW si = { sizeof(si) };
    si.dwFlags     = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdOutput  = wOut;
    si.hStdError   = wOut;
    si.hStdInput   = GetStdHandle(STD_INPUT_HANDLE);
    PROCESS_INFORMATION pi = {};
    std::wstring wcmd = u8_to_w(cmd);
    BOOL ok = CreateProcessW(nullptr, wcmd.data(), nullptr, nullptr, TRUE,
                             CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
    CloseHandle(wOut);
    if (!ok) { CloseHandle(rOut); std::cerr << "[Video] CreateProcess failed (" << GetLastError() << ")\n"; return false; }
    CloseHandle(pi.hThread);
    proc_ = (void*)pi.hProcess;
    pipe_ = (void*)rOut;
    running_.store(true);
    stop_.store(false);
    paused_.store(false);
    first_frame_ready_.store(false);
    streaming_started_.store(false);
    {
        std::lock_guard<std::mutex> lk(frame_mutex_);
        frame_ready_ = false;
        pending_frame_.clear();
    }
    th_ = std::thread(&VideoPlayer::worker, this);
    return true;
#else
    (void)ffmpeg_exe; (void)path; (void)out_w; (void)out_h; (void)fps;
    (void)start_offset_seconds; (void)audio_pos_fn;
    return false;
#endif
}
void VideoPlayer::worker() {
#ifdef _WIN32
    const size_t frame_bytes = (size_t)out_w_ * out_h_ * 4;
    std::vector<uint8_t> buf(frame_bytes);
    HANDLE ph = (HANDLE)pipe_;
    DWORD got = 0;

    auto read_full_frame = [&]() -> bool {
        size_t filled = 0;
        while (filled < frame_bytes) {
            if (stop_.load()) return false;
            DWORD want = (DWORD)(frame_bytes - filled);
            if (!ReadFile(ph, buf.data() + filled, want, &got, nullptr)) return false;
            if (got == 0) return false;
            filled += got;
        }
        return true;
    };
    if (!read_full_frame()) { running_.store(false); return; }
    {
        std::lock_guard<std::mutex> lk(frame_mutex_);
        pending_frame_.assign(buf.begin(), buf.end());
        frame_ready_ = true;
    }
    first_frame_ready_.store(true);
    while (!stop_.load() && !streaming_started_.load())
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    if (stop_.load()) { running_.store(false); return; }

    uint64_t frame_idx = 0;

    while (!stop_.load()) {
        if (paused_.load()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(30));
            continue;
        }
        if (!read_full_frame()) break;

        if (audio_pos_fn_) {
            double audio_pos = audio_pos_fn_();
            if (audio_pos >= 0.0) {
                double video_pts = start_offset_ + (double)frame_idx / (double)fps_;
                double drift = video_pts - audio_pos;
                if (drift > 0.005) {
                    int ms = (int)(drift * 1000.0);
                    if (ms > 33) ms = 33;
                    if (ms > 0) std::this_thread::sleep_for(std::chrono::milliseconds(ms));
                }
            }
        }

        {
            std::lock_guard<std::mutex> lk(frame_mutex_);
            pending_frame_.assign(buf.begin(), buf.end());
            frame_ready_ = true;
        }
        frame_idx++;
    }
    running_.store(false);
#endif
}
SDL_Texture* VideoPlayer::get_texture(SDL_Renderer* r) {
    if (!r) return nullptr;
    if (!tex_ || tex_w_ != out_w_ || tex_h_ != out_h_) {
        if (tex_) SDL_DestroyTexture(tex_);
        tex_ = SDL_CreateTexture(r, SDL_PIXELFORMAT_ABGR8888, SDL_TEXTUREACCESS_STREAMING, out_w_, out_h_);
        tex_w_ = out_w_; tex_h_ = out_h_;
    }
    if (!tex_) return nullptr;
    std::vector<uint8_t> local;
    bool ready = false;
    {
        std::lock_guard<std::mutex> lk(frame_mutex_);
        if (frame_ready_) {
            local = std::move(pending_frame_);
            pending_frame_.clear();
            frame_ready_ = false;
            ready = true;
        }
    }
    if (ready && local.size() == (size_t)out_w_ * out_h_ * 4)
        SDL_UpdateTexture(tex_, nullptr, local.data(), out_w_ * 4);
    return tex_;
}
bool VideoPlayer::extract_audio(const std::string& ffmpeg_exe,
                                const std::string& in_video,
                                const std::string& out_mp3) {
#ifdef _WIN32
    if (!fs::exists(U8P(ffmpeg_exe))) {
        std::cerr << "[Video] ffmpeg missing: " << ffmpeg_exe << "\n";
        return false;
    }
    if (!fs::exists(U8P(in_video))) {
        std::cerr << "[Video] input missing: " << in_video << "\n";
        return false;
    }

    auto try_extract = [&](const std::string& out_path,
                           const std::string& codec_args) -> bool {
        std::string cmd = "\"" + ffmpeg_exe + "\" -y -hide_banner -loglevel warning"
            " -i \"" + in_video + "\" -vn " + codec_args + " \"" + out_path + "\"";
        std::cerr << "[Video] ffmpeg cmd: " << cmd << "\n";
        ProcResult pr = run_hidden(u8_to_w(cmd));
        if (pr.exit_code != 0) {
            std::cerr << "[Video] ffmpeg exited " << pr.exit_code
                      << " for " << codec_args << "\n";
            if (!pr.out.empty()) std::cerr << "[Video] ffmpeg said:\n" << pr.out << "\n";
            return false;
        }
        std::error_code ec;
        if (!fs::exists(U8P(out_path), ec)) {
            std::cerr << "[Video] no output file: " << out_path << "\n";
            return false;
        }
        auto sz = fs::file_size(U8P(out_path), ec);
        if (ec || sz < 1024) {
            std::cerr << "[Video] output too small (" << sz << " bytes): " << out_path << "\n";
            return false;
        }
        return true;
    };
    if (try_extract(out_mp3, "-acodec libmp3lame -ab 192k"))
        return true;
    std::cerr << "[Video] mp3 encoder unavailable; falling back to WAV\n";
    std::string wav = out_mp3;
    auto dot = wav.find_last_of('.');
    if (dot != std::string::npos) wav = wav.substr(0, dot) + ".wav";
    if (try_extract(wav, "-acodec pcm_s16le")) {
        std::error_code ec;
        fs::copy_file(wav, out_mp3, fs::copy_options::overwrite_existing, ec);
        if (!ec) {
            std::cerr << "[Video] WAV fallback succeeded\n";
            return true;
        }
        std::cerr << "[Video] WAV copy failed: " << ec.message() << "\n";
    }
    return false;
#else
    (void)ffmpeg_exe; (void)in_video; (void)out_mp3;
    return false;
#endif
}
void VideoPlayer::stop() {
#ifdef _WIN32
    stop_.store(true);
    running_.store(false);
    if (pipe_) { CloseHandle((HANDLE)pipe_); pipe_ = nullptr; }
    if (th_.joinable()) th_.join();
    if (proc_) { TerminateProcess((HANDLE)proc_, 0); CloseHandle((HANDLE)proc_); proc_ = nullptr; }
#endif
    if (tex_) { SDL_DestroyTexture(tex_); tex_ = nullptr; }
    tex_w_ = tex_h_ = 0;
    std::lock_guard<std::mutex> lk(frame_mutex_);
    pending_frame_.clear();
    frame_ready_ = false;
}

#ifdef _WIN32
DiscordRPC::DiscordRPC(const std::string& cid) : client_id_(cid) { cooldown_ = 8.0; }
DiscordRPC::~DiscordRPC() { close(); }
bool DiscordRPC::connect() {
    if (connected_) return true;
    for (int i = 0; i < 10; ++i) {
        std::wstring pipe = L"\\\\.\\pipe\\discord-ipc-" + std::to_wstring(i);
        HANDLE h = CreateFileW(pipe.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
        if (h != INVALID_HANDLE_VALUE) {
            pipe_ = (void*)h; connected_ = true;
            send_handshake(); pop_user_response();
            return true;
        }
    }
    return false;
}
void DiscordRPC::close() { if (pipe_) { CloseHandle((HANDLE)pipe_); pipe_ = nullptr; } connected_ = false; }
void DiscordRPC::send_handshake() {
    if (!pipe_) return;
    json j; j["v"] = 1; j["client_id"] = client_id_;
    std::string s = j.dump();
    uint32_t op = 0, len = (uint32_t)s.size(); DWORD w = 0; HANDLE h = (HANDLE)pipe_;
    WriteFile(h, &op, 4, &w, nullptr); WriteFile(h, &len, 4, &w, nullptr);
    WriteFile(h, s.data(), len, &w, nullptr);
}
void DiscordRPC::send_payload(const std::string& s) {
    if (!pipe_) return;
    uint32_t op = 1, len = (uint32_t)s.size(); DWORD w = 0; HANDLE h = (HANDLE)pipe_;
    WriteFile(h, &op, 4, &w, nullptr); WriteFile(h, &len, 4, &w, nullptr);
    WriteFile(h, s.data(), len, &w, nullptr);
}
void DiscordRPC::pop_user_response() {
    if (!pipe_) return;
    uint32_t op = 0, len = 0; DWORD rd = 0; HANDLE h = (HANDLE)pipe_;
    if (!ReadFile(h, &op, 4, &rd, nullptr)) { connected_ = false; return; }
    if (!ReadFile(h, &len, 4, &rd, nullptr)) { connected_ = false; return; }
    if (len > 0 && len < 65536) { std::string b(len, '\0'); ReadFile(h, b.data(), len, &rd, nullptr); }
}
void DiscordRPC::set_lyric_line(const std::string& lyric) {
    current_lyric = lyric;
    if (editing || last_song_.empty()) return;
    double now = now_seconds();
    if (now - last_update_ < cooldown_) return;
    send_payload(build_playback_json()); last_update_ = now;
}
void DiscordRPC::set_editing(bool e, const std::string& song, const std::string& artist, int line, int cc) {
    editing = e; edit_song_ = song; edit_artist_ = artist;
    edit_line_ = line; edit_char_count_ = cc;
    double now = now_seconds();
    if (now - last_update_ < cooldown_) return;
    if (editing) send_payload(build_editing_json());
    else if (!last_song_.empty()) send_payload(build_playback_json());
    last_update_ = now;
}
void DiscordRPC::set_idle() {
    if (!connected_) return;
    json activity;
    activity["details"] = "Idle";
    activity["state"] = "No track playing";
    activity["assets"]["large_image"] = "melroms_logo";
    activity["assets"]["large_text"] = "MelRoms Player";
    json j;
    j["cmd"] = "SET_ACTIVITY";
    j["args"]["pid"] = (int)GetCurrentProcessId();
    j["args"]["activity"] = activity;
    j["nonce"] = std::to_string(rand_int(100000, 999999));
    send_payload(j.dump());
}
std::string DiscordRPC::build_editing_json() {
    json activity;
    activity["details"] = std::string("Editing lyrics: ") + edit_song_.substr(0, 128);
    activity["state"] = std::string("Line ") + std::to_string(edit_line_) + " - " + std::to_string(edit_char_count_) + " chars";
    activity["assets"]["large_image"] = "melroms";
    activity["assets"]["large_text"]  = "MelRoms Player";
    activity["assets"]["small_image"] = "edit";
    activity["assets"]["small_text"]  = "Editing lyrics";
    json j;
    j["cmd"] = "SET_ACTIVITY";
    j["args"]["pid"] = (int)GetCurrentProcessId();
    j["args"]["activity"] = activity;
    j["nonce"] = std::to_string(rand_int(100000, 999999));
    return j.dump();
}
std::string DiscordRPC::build_playback_json() {
    json activity;
    std::string details;
    if (!last_song_.empty())
        details = (last_paused_ ? "[Paused] " : "Playing: ") + last_song_.substr(0, 120);
    else details = last_paused_ ? "Paused" : "Playing";
    activity["details"] = details;
    std::string state;
    if (lyric_mode && !current_lyric.empty()) state = current_lyric.substr(0, 128);
    else {
        std::string s1 = last_artist_.empty() ? "MelRoms" : ("by " + last_artist_.substr(0, 128));
        state = s1;
        if (last_volume_ >= 0) {
            char buf[16]; std::snprintf(buf, sizeof(buf), " - %d%%", (int)(last_volume_ * 100));
            state += buf;
        }
        if (last_track_count_ >= 0) state += " - " + std::to_string(last_track_count_) + " tracks";
        if (state.size() > 128) state = state.substr(0, 125) + "...";
    }
    activity["state"] = state;
    activity["assets"]["large_image"] = "melroms";
    activity["assets"]["large_text"]  = "MelRoms Player";
    activity["assets"]["small_image"] = last_paused_ ? "pause" : "play";
    activity["assets"]["small_text"]  = last_paused_ ? "Paused" : "Playing";
    if (!last_paused_ && last_duration_ > 0) {
        uint64_t now = (uint64_t)std::time(nullptr);
        uint64_t start = now - (uint64_t)last_position_;
        activity["timestamps"]["start"] = start;
        activity["timestamps"]["end"] = start + (uint64_t)last_duration_;
    }
    json j;
    j["cmd"] = "SET_ACTIVITY";
    j["args"]["pid"] = (int)GetCurrentProcessId();
    j["args"]["activity"] = activity;
    j["nonce"] = std::to_string(rand_int(100000, 999999));
    return j.dump();
}
void DiscordRPC::update(const std::string& song, const std::string& artist,
                        bool is_paused, double position, double duration,
                        double volume, int artist_track_count, const std::string& lyric_line) {
    if (editing) { send_payload(build_editing_json()); return; }
    if (!lyric_line.empty()) current_lyric = lyric_line;
    bool song_changed = (song != last_song_) || (artist != last_artist_);
    last_song_ = song; last_artist_ = artist;
    last_paused_ = is_paused; last_position_ = position; last_duration_ = duration;
    last_volume_ = volume; last_track_count_ = artist_track_count;
    double now = now_seconds();
    if (!song_changed && now - last_update_ < cooldown_) return;
    if (!connected_) connect();
    if (!connected_) return;
    send_payload(build_playback_json()); last_update_ = now;
}
#else
DiscordRPC::DiscordRPC(const std::string& c) : client_id_(c) {}
DiscordRPC::~DiscordRPC() {}
bool DiscordRPC::connect() { return false; }
void DiscordRPC::close() {}
void DiscordRPC::set_lyric_line(const std::string&) {}
void DiscordRPC::set_editing(bool, const std::string&, const std::string&, int, int) {}
void DiscordRPC::set_idle() {}
void DiscordRPC::update(const std::string&, const std::string&, bool, double, double, double, int, const std::string&) {}
std::string DiscordRPC::build_editing_json()   { return "{}"; }
std::string DiscordRPC::build_playback_json()  { return "{}"; }
void DiscordRPC::send_payload(const std::string&) {}
void DiscordRPC::send_handshake() {}
#endif