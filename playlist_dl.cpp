#include "melroms.h"

#ifdef _WIN32
  #ifndef WIN32_LEAN_AND_MEAN
    #define WIN32_LEAN_AND_MEAN
  #endif
  #ifndef NOMINMAX
    #define NOMINMAX
  #endif
  #include <windows.h>
#endif

#include <regex>
#include <deque>
#include <set>

namespace {

std::string exe_dir_() {
#ifdef _WIN32
    std::vector<wchar_t> buffer(32768, L'\0');
    DWORD length = GetModuleFileNameW(nullptr, buffer.data(),
                                      static_cast<DWORD>(buffer.size()));
    if (length == 0 || length >= buffer.size()) return ".";
    fs::path dir = fs::path(std::wstring(buffer.data(), length)).parent_path();
    int bytes = WideCharToMultiByte(CP_UTF8, 0, dir.c_str(), -1,
                                    nullptr, 0, nullptr, nullptr);
    if (bytes <= 0) return ".";
    std::string result(bytes, '\0');
    WideCharToMultiByte(CP_UTF8, 0, dir.c_str(), -1,
                        result.data(), bytes, nullptr, nullptr);
    result.pop_back();
    return result;
#else
    return ".";
#endif
}

bool tool_exists_(const std::string& path) {
    std::error_code ec;
    return fs::is_regular_file(fs::u8path(path), ec) && !ec;
}

std::string find_ytdlp_() {
    std::string dir = exe_dir_();
    std::string parent = dirname_of(dir);
    for (const auto& candidate : {
             join_path(dir, "yt-dlp.exe"),
             join_path(join_path(dir, "bin"), "yt-dlp.exe"),
             join_path(dir, "melroms_bin/yt-dlp.exe"),
             join_path(join_path(parent, "melroms_bin"), "yt-dlp.exe")}) {
        if (tool_exists_(candidate)) {
            std::cerr << "[PlaylistDL] using yt-dlp: " << candidate << "\n";
            return candidate;
        }
    }
    std::cerr << "[PlaylistDL] yt-dlp not found in install folders; using PATH\n";
    return "yt-dlp.exe";
}

std::string find_ffmpeg_() {
    std::string dir = exe_dir_();
    std::string parent = dirname_of(dir);
    for (const auto& candidate : {
             join_path(dir, "ffmpeg.exe"),
             join_path(join_path(dir, "bin"), "ffmpeg.exe"),
             join_path(dir, "melroms_bin/ffmpeg.exe"),
             join_path(join_path(parent, "melroms_bin"), "ffmpeg.exe")}) {
        if (tool_exists_(candidate)) {
            std::cerr << "[PlaylistDL] using ffmpeg: " << candidate << "\n";
            return candidate;
        }
    }
    std::cerr << "[PlaylistDL] ffmpeg not found in install folders; using PATH\n";
    return "ffmpeg.exe";
}

std::string trim_ws_(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n");
    size_t b = s.find_last_not_of(" \t\r\n");
    if (a == std::string::npos) return "";
    return s.substr(a, b - a + 1);
}

std::string parent_folder_name_(const std::string& path) {
    std::string folder = dirname_of(path);
    if (folder.empty()) return "Downloads";
    auto slash = folder.find_last_of("/\\");
    std::string name = (slash == std::string::npos) ? folder : folder.substr(slash + 1);
    if (name.empty()) name = "Downloads";
    return name;
}

std::string truncate_mid_(const std::string& s, size_t max_len) {
    if (s.size() <= max_len) return s;
    if (max_len < 6) return s.substr(0, max_len);
    size_t keep = (max_len - 3) / 2;
    return s.substr(0, keep) + "..." + s.substr(s.size() - keep);
}

}

struct PlaylistDownloader::Impl {
    std::string url_input;
    std::string out_dir;
    int  quality = 0;
    int  focus_field = 0;

    std::mutex state_mutex;
    std::string status      = "Idle";
    std::string current_title;
    int    tracks_total = 0;
    int    tracks_done  = 0;
    double current_pct  = 0.0;
    std::string current_speed;
    std::string current_eta;
    std::string current_size;
    bool   finished     = false;
    bool   failed       = false;
    bool   rate_limited = false;
    std::deque<std::string> log_lines;
    static constexpr size_t MAX_LOG = 18;

    std::string last_playlist_name;

    std::deque<Track> track_queue;

    std::string toast;
    double toast_until = 0.0;

    SDL_Rect btn_close   {};
    SDL_Rect btn_start   {};
    SDL_Rect btn_cancel  {};
    SDL_Rect btn_pick    {};
    SDL_Rect btn_refresh {};
    SDL_Rect btn_qual[4] {};
    SDL_Rect url_rect    {};
    SDL_Rect clear_rect  {};

    void push_log(const std::string& l) {
        std::lock_guard<std::mutex> lk(state_mutex);
        log_lines.push_back(l);
        while (log_lines.size() > MAX_LOG) log_lines.pop_front();
    }
    void clear_log() {
        std::lock_guard<std::mutex> lk(state_mutex);
        log_lines.clear();
    }
};

PlaylistDownloader::PlaylistDownloader(App* app)
    : impl_(new Impl), app_(app) {}

PlaylistDownloader::~PlaylistDownloader() {
    cancel_download();
    cancel_.store(true);
    if (worker_.joinable()) worker_.join();
    if (track_worker_.joinable()) track_worker_.join();
}

bool PlaylistDownloader::running() const {
    return running_.load() || track_worker_active_.load();
}

void PlaylistDownloader::open() {
    if (open_) return;
    open_ = true;
    impl_->focus_field = 0;
    impl_->toast.clear();
    impl_->toast_until = 0.0;

    if (impl_->out_dir.empty()) {
        if (app_ && !app_->youtube.download_folder().empty()) {
            impl_->out_dir = app_->youtube.download_folder().string();
        } else {
            std::string home = get_env("USERPROFILE");
            if (home.empty()) home = get_env("HOME");
            if (home.empty()) home = ".";
            impl_->out_dir = join_path(join_path(home, "Music"), "MelRoms Playlists");
        }
    }
    SDL_StartTextInput();
}

void PlaylistDownloader::open_with_url(const std::string& url) {
    open();
    impl_->url_input = url;
    impl_->focus_field = 0;
    SDL_StartTextInput();
}

void PlaylistDownloader::close() {
    open_ = false;
}

void PlaylistDownloader::cancel_download() {
    cancel_.store(true);
#ifdef _WIN32
    void* h = process_handle_.load();
    if (h) TerminateProcess((HANDLE)h, 1);
#endif
}

void PlaylistDownloader::queue_track(Track t, bool play_immediately) {
    if (t.url.empty() && !t.id.empty())
        t.url = "https://www.youtube.com/watch?v=" + t.id;
    if (t.url.empty()) return;

    t.play_after_download = play_immediately;
    open();

    {
        std::lock_guard<std::mutex> lk(impl_->state_mutex);
        impl_->track_queue.push_back(std::move(t));
    }

    if (!track_worker_active_.load()) {
        if (track_worker_.joinable()) track_worker_.join();
        track_worker_active_.store(true);
        track_worker_ = std::thread(&PlaylistDownloader::track_worker_loop, this);
    }

    impl_->toast = play_immediately ? "Downloading to play" : "Queued for download";
    impl_->toast_until = now_seconds() + 2.0;
    if (app_) app_->needs_redraw = true;
}

void PlaylistDownloader::track_worker_loop() {
    while (true) {
        if (cancel_.load()) break;
        Track cur;
        {
            std::lock_guard<std::mutex> lk(impl_->state_mutex);
            if (impl_->track_queue.empty()) break;
            cur = std::move(impl_->track_queue.front());
            impl_->track_queue.pop_front();
        }
        download_one_track(std::move(cur));
    }
    track_worker_active_.store(false);
    if (app_) app_->needs_redraw = true;
}

void PlaylistDownloader::download_one_track(Track t) {
    std::string cookie;
    fs::path out_dir;
    if (app_) {
        cookie = app_->prefs.cookies_path;
        if (cookie.empty()) cookie = app_->youtube.cookies_path();
        if (!app_->youtube.download_folder().empty())
            out_dir = app_->youtube.download_folder();
    }
    if (out_dir.empty()) {
        std::string home = get_env("USERPROFILE");
        if (home.empty()) home = get_env("HOME");
        if (home.empty()) home = ".";
        out_dir = fs::path(home) / "Music" / "MelRoms Queue";
    }

    std::string channel = sanitize_filename(
        t.uploader.empty() ? std::string("Unknown") : t.uploader);
    fs::path target_dir = out_dir / channel / "Singles";
    try { fs::create_directories(target_dir); } catch (...) {}

    std::string title_raw = t.title.empty() ? t.name : t.title;
    std::string stem = sanitize_filename(title_raw);
    if (stem.empty()) stem = !t.id.empty() ? t.id : "track";
    fs::path out_no_ext = target_dir / stem;

    {
        std::lock_guard<std::mutex> lk(impl_->state_mutex);
        impl_->status = "Downloading";
        impl_->current_title = title_raw;
        impl_->tracks_total = 1;
        impl_->tracks_done = 0;
        impl_->current_pct = 0.0;
        impl_->failed = false;
        impl_->finished = false;
    }
    impl_->push_log("> " + title_raw);

    fs::path result = YouTubePlayer::download_video_sync(t.url, cookie, out_no_ext);

    if (result.empty()) {
        impl_->push_log("!! failed: " + title_raw);
        std::lock_guard<std::mutex> lk(impl_->state_mutex);
        impl_->status = "Failed";
        impl_->failed = true;
        if (app_) app_->needs_redraw = true;
        return;
    }

    Track ready = t;
    ready.path         = result.string();
    ready.name         = title_raw;
    ready.title        = title_raw;
    ready.artist       = t.uploader.empty() ? "YouTube" : t.uploader;
    ready.album        = "Singles";
    ready.raw_duration = t.raw_duration;
    ready.duration_str = t.raw_duration > 0 ? format_time(t.raw_duration) : "??:??";
    try { ready.size = (int64_t)fs::file_size(result); } catch (...) {}
    ready.source       = "local";

    if (app_) {
        std::lock_guard<std::mutex> lk(app_->dl_queue_mutex_);
        app_->dl_queue_ready_.push_back(std::move(ready));
    }

    impl_->push_log("== " + title_raw);
    {
        std::lock_guard<std::mutex> lk(impl_->state_mutex);
        impl_->status = "Done";
        impl_->tracks_done = 1;
    }
    if (app_) app_->needs_redraw = true;
}

void PlaylistDownloader::start_download() {
    if (running_.load()) return;
    std::string url = trim_ws_(impl_->url_input);
    if (url.empty()) { impl_->status = "Paste a playlist URL first."; return; }
    if (url.find("http") != 0) { impl_->status = "That doesn't look like a URL."; return; }
    if (impl_->out_dir.empty()) { impl_->status = "Pick a download folder first."; return; }
    try { fs::create_directories(impl_->out_dir); } catch (...) {}

    {
        std::lock_guard<std::mutex> lk(impl_->state_mutex);
        impl_->status = "Starting...";
        impl_->current_title.clear();
        impl_->tracks_total = 0;
        impl_->tracks_done  = 0;
        impl_->current_pct  = 0.0;
        impl_->current_speed.clear();
        impl_->current_eta.clear();
        impl_->current_size.clear();
        impl_->finished     = false;
        impl_->failed       = false;
        impl_->log_lines.clear();
        impl_->last_playlist_name.clear();
    }

    cancel_.store(false);
    running_.store(true);

    std::string url_c  = url;
    std::string out_c  = impl_->out_dir;
    int         qual_c = impl_->quality;

    if (worker_.joinable()) worker_.join();
    worker_ = std::thread(&PlaylistDownloader::download_thread_main,
                          this, url_c, out_c, qual_c);
}

void PlaylistDownloader::download_thread_main(std::string url,
                                              std::string out_dir,
                                              int quality) {
#ifdef _WIN32
    std::string ytdlp  = find_ytdlp_();
    std::string ffmpeg = find_ffmpeg_();

    std::string cmd = "\"" + ytdlp + "\"";
    cmd += " --newline --no-warnings --ignore-errors --no-overwrites";
    cmd += " --yes-playlist --no-progress";
    cmd += " --ffmpeg-location \"" + fs::u8path(ffmpeg).parent_path().u8string() + "\"";


    cmd += " --extractor-args \"youtube:player_client=web,mweb,tv,ios,android\"";



    cmd += " --match-filter \"!is_unavailable"
           " & availability!='subscriber_only'"
           " & availability!='premium_only'"
           " & availability!='needs_auth'"
           " & availability!='private'\"";


    cmd += " --sleep-requests 1";


    cmd += " --retries 10 --fragment-retries 10 --file-access-retries 3";

    std::string cookie_path;
    if (app_) {
        cookie_path = app_->prefs.cookies_path;
        if (cookie_path.empty()) cookie_path = app_->youtube.cookies_path();
    }
    if (!cookie_path.empty() && fs::exists(cookie_path))
        cmd += " --cookies \"" + cookie_path + "\"";

    switch (quality) {
        case 0:
        case 1:
            cmd += " -f \"bv*[vcodec!=none]+ba/b[vcodec!=none]\""
                   " --merge-output-format mp4";
            break;
        case 2:
            cmd += " -f \"bv*[height<=1080]+ba/b[height<=1080]\""
                   " --merge-output-format mp4";
            break;
        case 3:
            cmd += " -f \"bv*[height<=720]+ba/b[height<=720]\""
                   " --merge-output-format mp4";
            break;
    }

    std::string outtmpl = out_dir + "\\%(channel|Unknown)s"
                        + "\\%(playlist_title|Singles)s"
                        + "\\%(playlist_index)03d - %(title)s.%(ext)s";
    cmd += " -o \"" + outtmpl + "\"";
    cmd += " \"" + url + "\"";

    std::cerr << "[PlaylistDL] command: " << cmd << "\n";
    impl_->push_log("$ yt-dlp starting...");

    SECURITY_ATTRIBUTES sa = { sizeof(sa), nullptr, TRUE };
    HANDLE rOut = nullptr, wOut = nullptr;
    if (!CreatePipe(&rOut, &wOut, &sa, 0)) {
        std::lock_guard<std::mutex> lk(impl_->state_mutex);
        impl_->failed = true;
        impl_->status = "CreatePipe failed";
        running_.store(false);
        return;
    }
    SetHandleInformation(rOut, HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOW si = { sizeof(si) };
    si.dwFlags     = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdOutput  = wOut;
    si.hStdError   = wOut;
    si.hStdInput   = GetStdHandle(STD_INPUT_HANDLE);

    PROCESS_INFORMATION pi = {};
    std::wstring wcmd;
    {
        int n = MultiByteToWideChar(CP_UTF8, 0, cmd.c_str(), -1, nullptr, 0);
        wcmd.resize(n);
        MultiByteToWideChar(CP_UTF8, 0, cmd.c_str(), -1, wcmd.data(), n);
    }
    BOOL ok = CreateProcessW(nullptr, wcmd.data(), nullptr, nullptr, TRUE,
                             CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
    CloseHandle(wOut);
    if (!ok) {
        CloseHandle(rOut);
        std::lock_guard<std::mutex> lk(impl_->state_mutex);
        impl_->failed = true;
        impl_->status = "CreateProcess failed (" +
                        std::to_string((int)GetLastError()) + ")";
        running_.store(false);
        return;
    }
    CloseHandle(pi.hThread);
    process_handle_.store((void*)pi.hProcess);

    std::string buf;
    char tmp[4096];
    DWORD got = 0;
    bool eof = false;

    static const std::regex re_item(R"(Downloading item (\d+) of (\d+))");
    static const std::regex re_dest(R"(Destination:\s*(.+))");
    static const std::regex re_pct (R"(^\s*\[download\]\s+(\d+(?:\.\d+)?)%)");
    static const std::regex re_speed_eta (R"(at\s+([\d\.]+[KMG]?i?B/s)\s+ETA\s+(\S+))");
    static const std::regex re_of_size(R"(of\s+~?\s*([\d\.]+[KMG]?i?B))");
    static const std::regex re_pl  (R"(Downloading playlist:\s*(.+))");
    static const std::regex re_err (R"(^ERROR:.*)");

    auto flush_line = [&](const std::string& raw) {
        std::string line = trim_ws_(raw);
        if (line.empty()) return;
        impl_->push_log(line);
        std::smatch m;
        std::lock_guard<std::mutex> lk(impl_->state_mutex);
        if (std::regex_search(line, m, re_pl)) {
            impl_->last_playlist_name = trim_ws_(m[1].str());
            impl_->status = "Playlist: " + impl_->last_playlist_name;
            return;
        }
        if (std::regex_search(line, m, re_item)) {
            impl_->tracks_total = std::stoi(m[2]);
            impl_->tracks_done  = std::max(0, std::stoi(m[1]) - 1);
            impl_->current_pct  = 0.0;
            impl_->status       = "Track " + m[1].str() + " of " + m[2].str();
            return;
        }
        if (std::regex_search(line, m, re_dest)) {
            std::string p = m[1];
            size_t sl = p.find_last_of("/\\");
            impl_->current_title = (sl == std::string::npos) ? p : p.substr(sl + 1);
            impl_->current_pct = 0.0;
            return;
        }
        if (std::regex_search(line, m, re_pct)) {
            impl_->current_pct = std::stod(m[1]);
            std::smatch m2;
            if (std::regex_search(line, m2, re_speed_eta)) {
                impl_->current_speed = m2[1].str();
                impl_->current_eta   = m2[2].str();
            }
            if (std::regex_search(line, m2, re_of_size))
                impl_->current_size = m2[1].str();
            return;
        }
        if (std::regex_search(line, re_err)) {
            impl_->failed = true;



            if (line.find("rate-limited") != std::string::npos ||
                line.find("HTTP Error 429") != std::string::npos ||
                line.find("try again later") != std::string::npos) {
                impl_->rate_limited = true;
                cancel_.store(true);
                impl_->push_log("!! YouTube rate-limited — aborting");
            }
            return;
        }
    };

    while (!eof) {
        if (cancel_.load()) { eof = true; break; }
        DWORD want = sizeof(tmp);
        if (!ReadFile(rOut, tmp, want, &got, nullptr)) { eof = true; break; }
        if (got == 0) { eof = true; break; }
        buf.append(tmp, got);
        size_t start = 0;
        for (size_t i = 0; i < buf.size(); ++i) {
            if (buf[i] == '\n' || buf[i] == '\r') {
                if (i > start) flush_line(buf.substr(start, i - start));
                start = i + 1;
            }
        }
        if (start > 0) buf.erase(0, start);
    }
    if (!buf.empty()) flush_line(buf);

    DWORD exit_code = 0;
    GetExitCodeProcess(pi.hProcess, &exit_code);

    bool cancelled = cancel_.load();
    if (!cancelled) {
        WaitForSingleObject(pi.hProcess, 1500);
        GetExitCodeProcess(pi.hProcess, &exit_code);
    }


    if (cancelled && pi.hProcess) {
        TerminateProcess(pi.hProcess, 1);
    }

    CloseHandle(pi.hProcess);
    CloseHandle(rOut);
    process_handle_.store(nullptr);

    {
        std::lock_guard<std::mutex> lk(impl_->state_mutex);
        impl_->finished = true;
        if (impl_->rate_limited) {
            impl_->status = "Rate-limited. Wait 5-10 min and retry.";
            impl_->push_log("!! session throttled by YouTube");
        } else if (cancelled) {
            impl_->status = "Cancelled";
            impl_->push_log("!! cancelled");
        } else if (exit_code == 0) {
            impl_->status = "Done - click Refresh to add";
            impl_->tracks_done = impl_->tracks_total > 0
                               ? impl_->tracks_total : impl_->tracks_done;
            impl_->push_log("== complete");
        } else {
            impl_->failed = true;
            impl_->status = "Errors - see log";
            impl_->push_log("!! exit " + std::to_string((int)exit_code));
        }
    }

    running_.store(false);
#else
    (void)url; (void)out_dir; (void)quality;
    running_.store(false);
#endif
}

void PlaylistDownloader::refresh_library() {
    if (!app_) return;
    if (running_.load()) {
        impl_->status = "Wait for download to finish first.";
        return;
    }
    merge_downloaded_into_library();
}

void PlaylistDownloader::merge_downloaded_into_library() {
    if (!app_) return;

    std::string out_dir;
    std::string playlist_name;
    {
        std::lock_guard<std::mutex> lk(impl_->state_mutex);
        out_dir       = impl_->out_dir;
        playlist_name = impl_->last_playlist_name;
    }
    if (out_dir.empty() || !fs::exists(out_dir)) {
        impl_->push_log("!! output folder not found");
        return;
    }
    impl_->push_log("== scanning library...");

    auto found = app_->library.scan_directory(out_dir);

    std::set<std::string> existing;
    for (auto& a : app_->library.artists)
        for (auto& t : a.tracks)
            existing.insert(t.path);

    std::map<std::string, std::vector<Track>> by_folder;
    size_t new_count = 0;
    for (auto& t : found) {
        if (existing.count(t.path)) continue;
        std::string folder = parent_folder_name_(t.path);
        t.artist = folder;
        by_folder[folder].push_back(std::move(t));
        ++new_count;
    }
    if (new_count == 0) {
        impl_->push_log("== nothing new");
        impl_->toast = "No new files";
        impl_->toast_until = now_seconds() + 3.0;
        return;
    }

    for (auto& [folder, tracks] : by_folder) {
        auto it = std::find_if(app_->library.artists.begin(),
                               app_->library.artists.end(),
                               [&](const Artist& a){ return a.name == folder; });
        if (it == app_->library.artists.end()) {
            Artist a;
            a.name   = folder;
            a.tracks = std::move(tracks);
            app_->library.artists.push_back(std::move(a));
        } else {
            it->tracks.insert(it->tracks.end(),
                              std::make_move_iterator(tracks.begin()),
                              std::make_move_iterator(tracks.end()));
        }
    }

    std::string selected_name;
    if (app_->selected_artist_idx >= 0 &&
        app_->selected_artist_idx < (int)app_->library.artists.size()) {
        selected_name = app_->library.artists[app_->selected_artist_idx].name;
    }

    std::sort(app_->library.artists.begin(), app_->library.artists.end(),
              [](const Artist& x, const Artist& y) {
                  return to_lower(x.name) < to_lower(y.name);
              });

    if (!selected_name.empty()) {
        for (size_t i = 0; i < app_->library.artists.size(); ++i) {
            if (app_->library.artists[i].name == selected_name) {
                app_->selected_artist_idx = (int)i;
                break;
            }
        }
    }

    app_->library.total_tracks = 0;
    for (auto& a : app_->library.artists)
        app_->library.total_tracks += (int)a.tracks.size();

    app_->library.track_cache_.clear();
    app_->invalidate_current_files();
    app_->library.save_cache();
    app_->start_metadata_prefetch();

    if (!playlist_name.empty()) {
        for (size_t i = 0; i < app_->library.artists.size(); ++i) {
            if (app_->library.artists[i].name == playlist_name) {
                app_->selected_artist_idx = (int)i;
                app_->return_to_library = true;
                app_->show_search = false;
                break;
            }
        }
    }

    app_->needs_redraw = true;

    {
        std::lock_guard<std::mutex> lk(impl_->state_mutex);
        impl_->push_log("== added " + std::to_string(new_count) + " file(s)");
    }
    impl_->toast = "+" + std::to_string(new_count) + " added";
    impl_->toast_until = now_seconds() + 4.0;
}

void PlaylistDownloader::update() {
    if (worker_.joinable() && !running_.load()) worker_.join();
    if (track_worker_.joinable() && !track_worker_active_.load()) track_worker_.join();
}

void PlaylistDownloader::draw(SDL_Renderer* r, int w, int h) {
    if (!open_) return;

    const int PW = 780;
    const int PH = 620;
    SDL_Rect panel = { (w - PW) / 2, (h - PH) / 2, PW, PH };

    draw_fill_rect(r, panel, {16, 16, 22, 250});
    draw_outline_rect(r, panel, THEME.accent, 1);

    SDL_Rect accent_bar = { panel.x, panel.y, panel.w, 3 };
    draw_fill_rect(r, accent_bar, THEME.sidebar_accent);

    SDL_Rect header = { panel.x, panel.y + 3, panel.w, 40 };
    draw_fill_rect(r, header, {26, 26, 34, 255});
    g_fonts.render(r, "Downloads", panel.x + 18, panel.y + 15,
                   THEME.nowplaying, 15, true);
    g_fonts.render(r, "queue tracks and playlists  -  yt-dlp backend",
                   panel.x + 108, panel.y + 17, THEME.text_dim, 11, false);

    SDL_Rect close_btn = { panel.x + panel.w - 40, panel.y + 11, 26, 24 };
    impl_->btn_close = close_btn;
    int mx, my; SDL_GetMouseState(&mx, &my);
    bool close_hover = (mx >= close_btn.x && mx < close_btn.x + close_btn.w &&
                        my >= close_btn.y && my < close_btn.y + close_btn.h);
    draw_fill_rect(r, close_btn, close_hover ? SDL_Color{120,40,40,255}
                                             : SDL_Color{42,42,52,255});
    g_fonts.render(r, "X", close_btn.x + 9, close_btn.y + 5,
                   close_hover ? SDL_Color{255,160,160,255} : THEME.text, 13, true);

    bool busy = running_.load();
    int y = panel.y + 58;

    const int LABEL_X = panel.x + 20;
    const int FIELD_X = panel.x + 118;
    const int FIELD_W = panel.w - 200;

    g_fonts.render(r, "URL", LABEL_X, y + 8, THEME.text_dim, 12, true);
    SDL_Rect url_rect = { FIELD_X, y, FIELD_W, 32 };
    impl_->url_rect = url_rect;
    draw_fill_rect(r, url_rect, {28, 28, 38, 255});
    bool url_focused = (impl_->focus_field == 0);
    draw_outline_rect(r, url_rect,
        url_focused ? THEME.sidebar_accent : SDL_Color{60,60,72,255},
        url_focused ? 2 : 1);

    {
        std::string shown = impl_->url_input;
        std::string display;
        int max_w = url_rect.w - 16;
        int tw = 0, th = 0;
        if (shown.empty()) {
            display = "(paste a playlist or video URL - Ctrl+V)";
            g_fonts.render(r, display, url_rect.x + 8, url_rect.y + 9,
                           THEME.text_dim, 12, false);
        } else {
            g_fonts.measure(shown, 12, false, tw, th);
            if (tw > max_w) {
                while (!shown.empty()) {
                    g_fonts.measure(shown, 12, false, tw, th);
                    if (tw <= max_w - 24) break;
                    shown.erase(0, 1);
                }
                display = "..." + shown;
            } else {
                display = shown;
            }
            g_fonts.render(r, display, url_rect.x + 8, url_rect.y + 9,
                           THEME.text, 12, false);
        }
    }

    SDL_Rect clear_rect = { url_rect.x + url_rect.w - 22, url_rect.y + 5, 18, 22 };
    impl_->clear_rect = clear_rect;
    bool clear_hover = (mx >= clear_rect.x && mx < clear_rect.x + clear_rect.w &&
                        my >= clear_rect.y && my < clear_rect.y + clear_rect.h);
    if (!impl_->url_input.empty()) {
        g_fonts.render(r, "x", clear_rect.x + 6, clear_rect.y + 2,
                       clear_hover ? THEME.accent : THEME.text_dim, 13, true);
    }

    y += 44;

    g_fonts.render(r, "Save to", LABEL_X, y + 8, THEME.text_dim, 12, true);
    SDL_Rect fld = { FIELD_X, y, FIELD_W, 30 };
    draw_fill_rect(r, fld, {22, 22, 30, 255});
    draw_outline_rect(r, fld, {60,60,72,255}, 1);
    {
        std::string shown = impl_->out_dir;
        int max_w = fld.w - 16;
        int tw = 0, th = 0;
        g_fonts.measure(shown, 12, false, tw, th);
        if (tw > max_w) shown = truncate_mid_(shown, max_w / 7);
        g_fonts.render(r, shown, fld.x + 8, fld.y + 8, THEME.text, 12, false);
    }
    SDL_Rect pick_btn = { fld.x + fld.w + 8, y, 62, 30 };
    impl_->btn_pick = pick_btn;
    bool pick_hover = (mx >= pick_btn.x && mx < pick_btn.x + pick_btn.w &&
                       my >= pick_btn.y && my < pick_btn.y + pick_btn.h);
    draw_fill_rect(r, pick_btn, pick_hover ? SDL_Color{54,54,74,255}
                                           : SDL_Color{38,38,52,255});
    draw_outline_rect(r, pick_btn, SDL_Color{70,70,90,255}, 1);
    g_fonts.render(r, "...", pick_btn.x + 24, pick_btn.y + 7,
                   THEME.text, 12, true);

    y += 42;

    g_fonts.render(r, "Quality", LABEL_X, y + 6, THEME.text_dim, 12, true);
    const char* qual_labels[4] = {"Best", "Video", "1080p", "720p"};
    int qx = FIELD_X;
    for (int i = 0; i < 4; ++i) {
        int tw, th; g_fonts.measure(qual_labels[i], 12, false, tw, th);
        SDL_Rect qb = { qx, y, tw + 22, 28 };
        impl_->btn_qual[i] = qb;
        bool sel = (impl_->quality == i);
        bool hover = (mx >= qb.x && mx < qb.x + qb.w &&
                      my >= qb.y && my < qb.y + qb.h);
        SDL_Color bg = sel ? SDL_Color{70,50,110,255}
                           : (hover ? SDL_Color{42,42,54,255}
                                    : SDL_Color{28,28,38,255});
        draw_fill_rect(r, qb, bg);
        draw_outline_rect(r, qb, sel ? THEME.nowplaying : SDL_Color{60,60,72,255}, 1);
        g_fonts.render(r, qual_labels[i], qb.x + 11, qb.y + 7,
                       sel ? THEME.nowplaying : THEME.text, 12, false);
        qx += qb.w + 6;
    }
    y += 42;

    {
        int bq = (int)0;
        std::lock_guard<std::mutex> lk(impl_->state_mutex);
        bq = (int)impl_->track_queue.size();
        if (bq > 0)
            g_fonts.render(r, "+ " + std::to_string(bq) + " queued",
                           panel.x + panel.w - 130, y - 36,
                           THEME.accent_green, 11, false);
    }

    SDL_Rect start_btn = { FIELD_X, y, 150, 34 };
    impl_->btn_start = start_btn;
    bool start_hover = (mx >= start_btn.x && mx < start_btn.x + start_btn.w &&
                        my >= start_btn.y && my < start_btn.y + start_btn.h);
    SDL_Color sbg = busy ? SDL_Color{32,32,42,255}
                         : (start_hover ? SDL_Color{42,100,58,255}
                                        : SDL_Color{34,86,48,255});
    draw_fill_rect(r, start_btn, sbg);
    draw_outline_rect(r, start_btn,
                      busy ? SDL_Color{60,60,72,255} : SDL_Color{70,200,110,255}, 1);
    g_fonts.render(r, busy ? "Downloading..." : "Start Download",
                   start_btn.x + 14, start_btn.y + 9,
                   busy ? THEME.text_dim : SDL_Color{140,255,160,255},
                   12, true);

    SDL_Rect cancel_btn = { start_btn.x + start_btn.w + 10, y, 100, 34 };
    impl_->btn_cancel = cancel_btn;
    bool can_cancel = busy;
    bool cancel_hover = can_cancel && (mx >= cancel_btn.x && mx < cancel_btn.x + cancel_btn.w &&
                                       my >= cancel_btn.y && my < cancel_btn.y + cancel_btn.h);
    draw_fill_rect(r, cancel_btn,
                   can_cancel ? (cancel_hover ? SDL_Color{110,40,40,255}
                                              : SDL_Color{82,32,32,255})
                              : SDL_Color{30,30,40,255});
    draw_outline_rect(r, cancel_btn,
                      can_cancel ? SDL_Color{210,90,90,255} : SDL_Color{60,60,72,255}, 1);
    g_fonts.render(r, "Cancel", cancel_btn.x + 30, cancel_btn.y + 9,
                   can_cancel ? SDL_Color{255,150,150,255} : THEME.text_dim,
                   12, false);

    SDL_Rect refresh_btn = { cancel_btn.x + cancel_btn.w + 10, y, 130, 34 };
    impl_->btn_refresh = refresh_btn;
    bool refresh_hover = !busy && (mx >= refresh_btn.x && mx < refresh_btn.x + refresh_btn.w &&
                                   my >= refresh_btn.y && my < refresh_btn.y + refresh_btn.h);
    draw_fill_rect(r, refresh_btn,
                   busy ? SDL_Color{30,30,40,255}
                        : (refresh_hover ? SDL_Color{44,60,88,255}
                                         : SDL_Color{32,44,68,255}));
    draw_outline_rect(r, refresh_btn,
                      busy ? SDL_Color{60,60,72,255} : SDL_Color{90,140,210,255}, 1);
    g_fonts.render(r, "Refresh Library", refresh_btn.x + 12, refresh_btn.y + 9,
                   busy ? THEME.text_dim : SDL_Color{140,200,255,255}, 12, false);

    y += 44;

    SDL_Rect bar = { panel.x + 20, y, panel.w - 40, 16 };
    draw_fill_rect(r, bar, {26, 26, 34, 255});
    draw_outline_rect(r, bar, {50,50,64,255}, 1);

    double overall_pct = 0.0;
    std::string title_line;
    std::string status_line;
    std::string speed_line;
    int done = 0, total = 0;
    bool failed = false;
    {
        std::lock_guard<std::mutex> lk(impl_->state_mutex);
        done   = impl_->tracks_done;
        total  = impl_->tracks_total;
        failed = impl_->failed;
        if (total > 0) overall_pct = (done + impl_->current_pct / 100.0) / (double)total;
        else           overall_pct = impl_->current_pct / 100.0;
        title_line = impl_->current_title;
        status_line = impl_->status;
        if (!impl_->current_speed.empty()) {
            speed_line = impl_->current_speed;
            if (!impl_->current_eta.empty()) speed_line += "  ETA " + impl_->current_eta;
            if (!impl_->current_size.empty()) speed_line += "  of " + impl_->current_size;
        }
    }
    overall_pct = std::clamp(overall_pct, 0.0, 1.0);

    if (overall_pct > 0.0) {
        SDL_Rect fill = { bar.x + 1, bar.y + 1,
                          (int)((bar.w - 2) * overall_pct), bar.h - 2 };
        draw_fill_rect(r, fill, THEME.sidebar_accent);
    }
    {
        char pctbuf[32];
        std::snprintf(pctbuf, sizeof(pctbuf), "%d%%", (int)(overall_pct * 100));
        int tw, th;
        g_fonts.measure(pctbuf, 12, true, tw, th);
        g_fonts.render(r, pctbuf, bar.x + bar.w - tw - 8,
                       bar.y + (bar.h - th) / 2 - 1,
                       overall_pct > 0.5 ? SDL_Color{20,20,30,255} : THEME.text,
                       12, true);
    }

    y += 22;

    if (total > 0) {
        std::string counter = "Track " + std::to_string(done + 1) +
                             " of " + std::to_string(total);
        g_fonts.render(r, counter, panel.x + 20, y, THEME.text_dim, 11, false);
    }

    g_fonts.render(r, failed ? "Failed" : status_line,
                   panel.x + 20, y + 18,
                   failed ? SDL_Color{255,130,130,255} : THEME.text, 12, true,
                   panel.w - 220);

    if (!speed_line.empty()) {
        int tw, th;
        g_fonts.measure(speed_line, 11, false, tw, th);
        g_fonts.render(r, speed_line,
                       panel.x + panel.w - tw - 20, y + 18,
                       THEME.text_dim, 11, false);
    }

    if (!title_line.empty()) {
        std::string shown = title_line;
        int max_w = panel.w - 40;
        int tw, th;
        g_fonts.measure(shown, 11, false, tw, th);
        if (tw > max_w) shown = truncate_mid_(shown, max_w / 7);
        g_fonts.render(r, shown, panel.x + 20, y + 38, THEME.text_dim, 11, false);
    }

    y += 60;

    SDL_Rect log = { panel.x + 20, y, panel.w - 40, panel.y + panel.h - y - 34 };
    draw_fill_rect(r, log, {8, 8, 12, 255});
    draw_outline_rect(r, log, {50,50,64,255}, 1);
    {
        std::lock_guard<std::mutex> lk(impl_->state_mutex);
        int ly = log.y + 8;
        for (auto& l : impl_->log_lines) {
            if (ly > log.y + log.h - 16) break;
            SDL_Color c = THEME.text_dim;
            if (l.rfind("!!", 0) == 0 || l.rfind("ERROR", 0) == 0)
                c = SDL_Color{255,120,120,255};
            else if (l.rfind("==", 0) == 0)
                c = SDL_Color{140,220,140,255};
            else if (l.rfind(">", 0) == 0)
                c = SDL_Color{160,180,255,255};
            g_fonts.render(r, l, log.x + 10, ly, c, 11, false, log.w - 20);
            ly += 15;
        }
        if (impl_->log_lines.empty()) {
            g_fonts.render(r, "Waiting for action...",
                           log.x + 10, log.y + 8, THEME.text_dim, 11, false);
        }
    }

    g_fonts.render(r, "ESC close   Enter start   Ctrl+V paste URL   click Refresh to add files",
                   panel.x + 20, panel.y + panel.h - 22,
                   THEME.text_dim, 10, false);

    if (now_seconds() < impl_->toast_until && !impl_->toast.empty()) {
        int tw, th;
        g_fonts.measure(impl_->toast, 12, true, tw, th);
        SDL_Rect tb = { panel.x + panel.w - tw - 40, panel.y + 50, tw + 24, 28 };
        draw_fill_rect(r, tb, {24, 60, 40, 230});
        draw_outline_rect(r, tb, {80,220,120,255}, 1);
        g_fonts.render(r, impl_->toast, tb.x + 12, tb.y + 7,
                       {120,255,150,255}, 12, true);
    }
}

bool PlaylistDownloader::handle_event(const SDL_Event& e, int w, int h) {
    if (!open_) return false;

    const int PW = 780;
    const int PH = 620;
    SDL_Rect panel = { (w - PW) / 2, (h - PH) / 2, PW, PH };

    if (e.type == SDL_TEXTINPUT) {
        if (impl_->focus_field == 0) impl_->url_input += e.text.text;
        return true;
    }
    if (e.type == SDL_KEYDOWN) {
        SDL_Keycode k = e.key.keysym.sym;
        Uint16 mod = e.key.keysym.mod;
        if (k == SDLK_ESCAPE) { close(); return true; }
        if (k == SDLK_r && !(mod & KMOD_CTRL) && impl_->focus_field != 0) {
            refresh_library();
            return true;
        }
        if (impl_->focus_field == 0) {
            if (k == SDLK_BACKSPACE) {
                if (!impl_->url_input.empty()) impl_->url_input.pop_back();
                return true;
            }
            if (k == SDLK_v && (mod & KMOD_CTRL)) {
                std::string txt = FileDialog::clipboard_text();
                std::string cleaned;
                for (char c : txt)
                    if (c != '\r' && c != '\n' && c != '\t') cleaned += c;
                while (!cleaned.empty() && cleaned.back() == ' ') cleaned.pop_back();
                impl_->url_input += cleaned;
                return true;
            }
            if (k == SDLK_RETURN) { start_download(); return true; }
        }
        return true;
    }

    if (e.type == SDL_MOUSEBUTTONDOWN && e.button.button == 1) {
        int mx = e.button.x, my = e.button.y;
        if (mx < panel.x || mx >= panel.x + panel.w ||
            my < panel.y || my >= panel.y + panel.h) {
            close();
            return true;
        }
        auto hit = [&](SDL_Rect r) {
            return mx >= r.x && mx < r.x + r.w && my >= r.y && my < r.y + r.h;
        };
        if (hit(impl_->btn_close))   { close(); return true; }
        if (hit(impl_->btn_refresh) && !running_.load()) { refresh_library(); return true; }
        if (hit(impl_->url_rect)) {
            impl_->focus_field = 0;
            SDL_StartTextInput();
            return true;
        }
        if (hit(impl_->clear_rect)) {
            impl_->url_input.clear();
            return true;
        }
        if (hit(impl_->btn_pick) && !running_.load()) {
            std::string picked = FileDialog::pick_folder("Choose download folder");
            if (!picked.empty()) impl_->out_dir = picked;
            return true;
        }
        for (int i = 0; i < 4; ++i) {
            if (hit(impl_->btn_qual[i]) && !running_.load()) {
                impl_->quality = i;
                return true;
            }
        }
        if (hit(impl_->btn_start) && !running_.load()) { start_download(); return true; }
        if (hit(impl_->btn_cancel) && running_.load()) { cancel_download(); return true; }
        return true;
    }
    if (e.type == SDL_MOUSEWHEEL) return true;
    if (e.type == SDL_MOUSEBUTTONUP) return true;
    return true;
}