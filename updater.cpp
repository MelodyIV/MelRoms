#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "melroms.h"
#include <curl/curl.h>
#include <windows.h>
#include <shellapi.h>

// Auto-updater: checks the latest GitHub release, downloads the installer exe
// and launches it (the player closes itself so the installer can replace files).
namespace Updater {
namespace {

const char* kRepo  = "MelodyIV/MelRoms";
const char* kAsset = "MelRomsInstaller.exe";

std::mutex g_mx;
State       g_state = State::Idle;
std::string g_tag, g_url, g_msg, g_installer;
std::atomic<int> g_progress{0};
std::thread g_thread;
struct ThreadGuard { ~ThreadGuard() { if (g_thread.joinable()) g_thread.detach(); } } g_thread_guard;
std::atomic<bool> g_prompt_visible{false};
bool g_launch_pending = false;
SDL_Rect g_btn_yes{}, g_btn_no{};

fs::path state_file() {
    std::string base = get_env("LOCALAPPDATA");
    if (base.empty()) base = ".";
    fs::path dir = fs::path(base) / "MelRoms";
    std::error_code ec;
    fs::create_directories(dir, ec);
    return dir / "installed_release.txt";
}
std::string read_installed_tag() {
    std::ifstream f(state_file());
    std::string s;
    std::getline(f, s);
    return trim(s);
}
void write_installed_tag(const std::string& t) {
    std::ofstream f(state_file(), std::ios::trunc);
    f << t << "\n";
}

void set_state(State s, const std::string& msg = "") {
    std::lock_guard<std::mutex> lk(g_mx);
    g_state = s;
    g_msg = msg;
}

int xfer_cb(void*, curl_off_t total, curl_off_t now, curl_off_t, curl_off_t) {
    if (total > 0) g_progress = (int)(now * 100 / total);
    return 0;
}
size_t write_cb(void* p, size_t sz, size_t nm, void* ud) {
    return fwrite(p, sz, nm, (FILE*)ud);
}

bool download(const std::string& url, const fs::path& out) {
    FILE* f = std::fopen(out.string().c_str(), "wb");
    if (!f) return false;
    CURL* c = curl_easy_init();
    if (!c) { std::fclose(f); return false; }
    curl_easy_setopt(c, CURLOPT_URL, url.c_str());
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, write_cb);
    curl_easy_setopt(c, CURLOPT_WRITEDATA, f);
    curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, 15L);
    curl_easy_setopt(c, CURLOPT_FAILONERROR, 1L);
    curl_easy_setopt(c, CURLOPT_USERAGENT, "MelRomsPlayer-Updater");
    curl_easy_setopt(c, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(c, CURLOPT_XFERINFOFUNCTION, xfer_cb);
    CURLcode res = curl_easy_perform(c);
    curl_easy_cleanup(c);
    std::fclose(f);
    if (res != CURLE_OK) { std::error_code ec; fs::remove(out, ec); return false; }
    return true;
}

void join_worker() {
    if (g_thread.joinable()) g_thread.join();
}

} // namespace

State state() { std::lock_guard<std::mutex> lk(g_mx); return g_state; }
std::string message() { std::lock_guard<std::mutex> lk(g_mx); return g_msg; }

void check(bool manual) {
    {
        std::lock_guard<std::mutex> lk(g_mx);
        if (g_state == State::Checking || g_state == State::Downloading) return;
        g_state = State::Checking;
    }
    join_worker();
    g_thread = std::thread([manual]() {
        std::string body;
        std::string api = std::string("https://api.github.com/repos/") + kRepo + "/releases/latest";
        if (!HttpClient::get(api, body)) {
            set_state(State::Failed, "Could not reach GitHub");
            g_prompt_visible = manual;
            return;
        }
        std::smatch m;
        static const std::regex tag_re("\"tag_name\"\\s*:\\s*\"([^\"]+)\"");
        if (!std::regex_search(body, m, tag_re)) {
            set_state(State::Failed, "No release found");
            g_prompt_visible = manual;
            return;
        }
        std::string tag = m[1].str();
        std::string url;
        std::regex url_re("\"browser_download_url\"\\s*:\\s*\"([^\"]*" +
                          std::string(kAsset) + ")\"", std::regex::icase);
        std::string first_exe;
        if (std::regex_search(body, m, url_re)) url = m[1].str();
        else {
            static const std::regex any_exe("\"browser_download_url\"\\s*:\\s*\"([^\"]+\\.exe)\"",
                                            std::regex::icase);
            if (std::regex_search(body, m, any_exe)) url = m[1].str();
        }
        if (url.empty()) {
            set_state(State::Failed, "Release has no installer exe");
            g_prompt_visible = manual;
            return;
        }
        std::string installed = read_installed_tag();
        if (installed.empty() && !manual) {
            // first run: assume this build is the current release
            write_installed_tag(tag);
            set_state(State::UpToDate);
            return;
        }
        if (installed == tag) {
            set_state(State::UpToDate, "You're up to date (" + tag + ")");
            g_prompt_visible = manual;
            return;
        }
        {
            std::lock_guard<std::mutex> lk(g_mx);
            g_tag = tag; g_url = url;
        }
        set_state(State::Available);
        g_prompt_visible = true;
    });
}

void start_download() {
    std::string url, tag;
    {
        std::lock_guard<std::mutex> lk(g_mx);
        if (g_state != State::Available) return;
        url = g_url; tag = g_tag;
        g_state = State::Downloading;
    }
    join_worker();
    g_progress = 0;
    g_thread = std::thread([url, tag]() {
        char tmp[MAX_PATH] = {0};
        GetTempPathA(MAX_PATH, tmp);
        fs::path out = fs::path(tmp) / ("MelRomsInstaller_" + sanitize_filename(tag) + ".exe");
        if (!download(url, out)) {
            set_state(State::Failed, "Download failed");
            return;
        }
        write_installed_tag(tag);
        {
            std::lock_guard<std::mutex> lk(g_mx);
            g_installer = out.string();
            g_launch_pending = true;
        }
        set_state(State::Ready);
    });
}

bool launch_if_ready() {
    std::string exe;
    {
        std::lock_guard<std::mutex> lk(g_mx);
        if (!g_launch_pending) return false;
        g_launch_pending = false;
        exe = g_installer;
    }
    join_worker();
    HINSTANCE r = ShellExecuteA(nullptr, "open", exe.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    if ((INT_PTR)r <= 32) {
        set_state(State::Failed, "Could not start installer: " + exe);
        g_prompt_visible = true;
        return false;
    }
    return true;
}

bool needs_attention() {
    return g_prompt_visible;
}

void draw(SDL_Renderer* r, int w, int h) {
    if (!g_prompt_visible) return;
    State s = state();
    if (s == State::Idle || s == State::Checking) return;
    std::string msg = message(), tag;
    { std::lock_guard<std::mutex> lk(g_mx); tag = g_tag; }

    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
    draw_fill_rect(r, {0, 0, w, h}, {0, 0, 0, 140});
    SDL_Rect p = {w / 2 - 190, h / 2 - 70, 380, 140};
    draw_panel(r, p, 8, THEME.menu_bg, THEME.nowplaying, true);
    draw_fill_rect(r, {p.x + 12, p.y + 34, p.w - 24, 1}, THEME.sidebar_accent);

    std::string title = "Update";
    std::string line;
    bool show_buttons = false;
    if (s == State::Available) {
        title = "Update available";
        line = "Version " + tag + " is ready. Install now?";
        show_buttons = true;
    } else if (s == State::Downloading) {
        title = "Downloading update";
        line = std::to_string(g_progress.load()) + "%";
    } else if (s == State::Ready) {
        title = "Launching installer";
        line = "Closing the player...";
    } else if (s == State::UpToDate) {
        title = "No updates";
        line = msg;
        show_buttons = true;
    } else {
        title = "Update failed";
        line = msg;
        show_buttons = true;
    }
    g_fonts.render(r, title, p.x + 16, p.y + 10, THEME.nowplaying, 14, true);
    g_fonts.render(r, line, p.x + 16, p.y + 50, THEME.text, 12, false, p.w - 32);

    if (s == State::Downloading) {
        SDL_Rect bar = {p.x + 16, p.y + 84, p.w - 32, 10};
        draw_fill_rect(r, bar, THEME.header_bg);
        draw_fill_rect(r, {bar.x, bar.y, bar.w * g_progress.load() / 100, bar.h}, THEME.nowplaying);
    }
    g_btn_yes = g_btn_no = {0, 0, 0, 0};
    if (show_buttons) {
        int mx, my; SDL_GetMouseState(&mx, &my);
        bool two = (s == State::Available);
        g_btn_no  = {p.x + p.w - 96, p.y + p.h - 38, 80, 26};
        if (two) g_btn_yes = {p.x + p.w - 196, p.y + p.h - 38, 90, 26};
        auto btn = [&](SDL_Rect b, const char* label, SDL_Color base) {
            bool hov = mx >= b.x && mx < b.x + b.w && my >= b.y && my < b.y + b.h;
            draw_panel(r, b, 6, hov ? THEME.blurple : base, THEME.border, false);
            int tw = 0, th = 0;
            g_fonts.measure(label, 12, true, tw, th);
            g_fonts.render(r, label, b.x + (b.w - tw) / 2, b.y + 5, THEME.text, 12, true);
        };
        if (two) btn(g_btn_yes, "Update", THEME.button_gradient_start);
        btn(g_btn_no, two ? "Later" : "OK", THEME.header_bg);
    }
}

bool handle_event(const SDL_Event& e) {
    if (!g_prompt_visible) return false;
    State s = state();
    if (s == State::Idle || s == State::Checking) return false;
    if (e.type == SDL_KEYDOWN) {
        if (s == State::Downloading || s == State::Ready) return true;
        if (e.key.keysym.sym == SDLK_ESCAPE) { g_prompt_visible = false; return true; }
        if (e.key.keysym.sym == SDLK_RETURN && s == State::Available) { start_download(); return true; }
        return true;
    }
    if (e.type == SDL_MOUSEBUTTONDOWN && e.button.button == 1) {
        auto in = [&](SDL_Rect b) {
            return b.w > 0 && e.button.x >= b.x && e.button.x < b.x + b.w &&
                   e.button.y >= b.y && e.button.y < b.y + b.h;
        };
        if (in(g_btn_yes) && s == State::Available) start_download();
        else if (in(g_btn_no)) g_prompt_visible = false;
        return true;
    }
    return e.type == SDL_MOUSEBUTTONUP || e.type == SDL_MOUSEMOTION || e.type == SDL_MOUSEWHEEL ||
           e.type == SDL_TEXTINPUT;
}

} // namespace Updater
