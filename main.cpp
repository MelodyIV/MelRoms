#include "melroms.h"
#include <nlohmann/json.hpp>
#include <ctime>

using json = nlohmann::json;

#ifdef _WIN32
  #ifndef WIN32_LEAN_AND_MEAN
    #define WIN32_LEAN_AND_MEAN
  #endif
  #include <windows.h>
  #include <SDL2/SDL_syswm.h>
#endif

namespace {

std::shared_ptr<DSPProcessor> make_dsp_processor(const std::string& name) {
    if (name == "Graphic EQ (31-band)") return std::make_shared<EQ31>();
    if (name == "Resampler (PPHS)") return std::make_shared<ResamplerPPHS>();
    if (name == "Resampler (SSRC)") return std::make_shared<ResamplerSSRC>();
    if (name == "Skip Silence") return std::make_shared<SkipSilence>();
    if (name == "Advanced Limiter") return std::make_shared<AdvancedLimiter>();
    if (name == "Meier Crossfeed") return std::make_shared<MeierCrossfeed>();
    if (name == "Move Stereo to Rear") return std::make_shared<MoveStereoToRear>();
    if (name == "Balance") return std::make_shared<Balance>();
    if (name == "Convert 5.1 to Stereo") return std::make_shared<Convert5_1ToStereo>();
    if (name == "Convert Mono to Stereo") return std::make_shared<ConvertMonoToStereo>();
    if (name == "Convert Stereo to 4 Channels") return std::make_shared<ConvertStereoTo4Ch>();
    if (name == "Downmix 7.1 to 5.1") return std::make_shared<Downmix7_1To5_1>();
    if (name == "Reverse Channels") return std::make_shared<ReverseChannels>();
    if (name == "Rotate Channels") return std::make_shared<RotateChannels>();
    if (name == "ReplayGain") return std::make_shared<ReplayGainProcessor>();
    if (name == "Compressor") return std::make_shared<Compressor>();
    if (name == "Noise Gate") return std::make_shared<NoiseGate>();
    if (name == "Tone Control (Bass/Treble)") return std::make_shared<ToneControl>();
    if (name == "Stereo Widener") return std::make_shared<StereoWidener>();
    if (name == "Vocal Remover") return std::make_shared<VocalRemover>();
    if (name == "DC Blocker") return std::make_shared<DCBlocker>();
    if (name == "Peak Normalizer") return std::make_shared<PeakNormalizer>();
    if (name == "Echo / Delay") return std::make_shared<EchoDelay>();
    if (name == "Reverb") return std::make_shared<Reverb>();
    if (name == "Soft Clip / Drive") return std::make_shared<SoftClip>();
    if (name == "Bit Crusher") return std::make_shared<BitCrusher>();
    return nullptr;
}

std::vector<int> compute_col_x(const std::vector<ListColumn>& cols, int start_x) {
    std::vector<int> out(cols.size(), -1);
    int x = start_x;
    for (size_t i = 0; i < cols.size(); ++i) {
        if (!cols[i].visible) continue;
        out[i] = x;
        x += cols[i].width;
    }
    return out;
}

std::string column_value(const Track& f, const std::string& id) {
    if (id == "track")    return f.track_number > 0 ? std::to_string(f.track_number) : "";
    if (id == "name")     return !f.title.empty() ? f.title : f.name;
    if (id == "artist")   return f.artist;
    if (id == "album")    return f.album;
    if (id == "duration") return f.raw_duration > 0 ? format_time(f.raw_duration) : f.duration_str;
    if (id == "size")     return f.is_youtube() ? "YouTube" : format_size(f.size);
    if (id == "path")     return f.path;
    return "";
}

std::string player_exe_dir() {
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

bool path_is_video(const std::string& path) {
    if (path.empty()) return false;
    auto dot = path.find_last_of('.');
    if (dot == std::string::npos) return false;
    return is_video_ext(path.substr(dot));
}

std::string resolve_artist(const std::string& tag_artist,
                           const std::string& uploader,
                           const std::string& file_path,
                           bool is_youtube) {
    if (is_youtube) {
        if (!tag_artist.empty() && tag_artist != "Unknown Artist" && tag_artist != "Unknown")
            return tag_artist;
        if (!uploader.empty() && uploader != "Unknown")
            return uploader;
        return "YouTube";
    }
    if (!tag_artist.empty() && tag_artist != "Unknown Artist" && tag_artist != "Unknown")
        return tag_artist;
    if (!file_path.empty() && file_path.find("::") == std::string::npos) {
        std::string dir = dirname_of(file_path);
        if (!dir.empty()) {
            auto slash = dir.find_last_of("/\\");
            std::string folder = (slash == std::string::npos) ? dir : dir.substr(slash + 1);
            if (!folder.empty() && folder != "." && folder != "..")
                return folder;
        }
    }
    return "Unknown Artist";
}

std::string find_ffmpeg_path() {
    std::string dir = player_exe_dir();
    std::vector<std::string> candidates;
    candidates.push_back(join_path(dir, "ffmpeg.exe"));
    candidates.push_back(join_path(join_path(dir, "bin"), "ffmpeg.exe"));
    std::string parent = dirname_of(dir);
    candidates.push_back(join_path(join_path(parent, "melroms_bin"), "ffmpeg.exe"));
    {
        std::string grandparent = dirname_of(parent);
        candidates.push_back(join_path(join_path(grandparent, "melroms_bin"), "ffmpeg.exe"));
        candidates.push_back(join_path(parent, "ffmpeg.exe"));
    }
#ifdef _WIN32
    {
        std::string path = get_env("PATH");
        std::istringstream ss(path);
        std::string entry;
        while (std::getline(ss, entry, ';')) {
            if (entry.empty()) continue;
            candidates.push_back(join_path(entry, "ffmpeg.exe"));
        }
    }
#endif
    for (auto& p : candidates) {
        std::error_code ec;
        fs::path candidate = fs::u8path(p);
        if (!fs::exists(candidate, ec) || ec) continue;
        std::error_code ec2;
        fs::path resolved = fs::canonical(candidate, ec2);
        if (!ec2 && fs::exists(resolved)) {
            std::cerr << "[Video] using ffmpeg: " << resolved.string()
                      << "  (from " << p << ")\n";
            return resolved.string();
        }
        std::cerr << "[Video] using ffmpeg: " << p << "\n";
        return p;
    }
    std::cerr << "[Video] ffmpeg not found; tried:\n";
    for (auto& p : candidates) std::cerr << "    " << p << "\n";
    return "ffmpeg.exe";
}

#ifdef _WIN32
enum : int {
    HK_PLAY_PAUSE = 1001,
    HK_NEXT       = 1002,
    HK_PREV       = 1003,
    HK_STOP       = 1004,
};

static void SDLCALL app_win_msg_hook(void* userdata, void*,
                                     unsigned int message,
                                     Uint64 wParam, Sint64) {
    App* app = static_cast<App*>(userdata);
    if (!app) return;
    if (message == WM_HOTKEY) {
        int id = (int)wParam;
        switch (id) {
            case HK_PLAY_PAUSE: app->toggle_play_pause();    break;
            case HK_NEXT:       app->play_next_track();      break;
            case HK_PREV:       app->play_previous_track();  break;
            case HK_STOP:       app->stop_playback();        break;
        }
        app->needs_redraw = true;
    }
}
#endif

}

void App::register_global_hotkeys() {
#ifdef _WIN32
    if (hotkeys_registered) return;
    SDL_SetWindowsMessageHook(app_win_msg_hook, this);
    HWND hwnd = nullptr;
    SDL_SysWMinfo wmInfo;
    SDL_VERSION(&wmInfo.version);
    if (SDL_GetWindowWMInfo(window, &wmInfo))
        hwnd = wmInfo.info.win.window;
    RegisterHotKey(hwnd, HK_PLAY_PAUSE, 0, VK_MEDIA_PLAY_PAUSE);
    RegisterHotKey(hwnd, HK_NEXT,       0, VK_MEDIA_NEXT_TRACK);
    RegisterHotKey(hwnd, HK_PREV,       0, VK_MEDIA_PREV_TRACK);
    RegisterHotKey(hwnd, HK_STOP,       0, VK_MEDIA_STOP);
    hotkeys_registered = true;
#endif
}

void App::unregister_global_hotkeys() {
#ifdef _WIN32
    if (!hotkeys_registered) return;
    HWND hwnd = nullptr;
    if (window) {
        SDL_SysWMinfo wmInfo;
        SDL_VERSION(&wmInfo.version);
        if (SDL_GetWindowWMInfo(window, &wmInfo))
            hwnd = wmInfo.info.win.window;
    }
    UnregisterHotKey(hwnd, HK_PLAY_PAUSE);
    UnregisterHotKey(hwnd, HK_NEXT);
    UnregisterHotKey(hwnd, HK_PREV);
    UnregisterHotKey(hwnd, HK_STOP);
    SDL_SetWindowsMessageHook(nullptr, nullptr);
    hotkeys_registered = false;
#endif
}

void App::start_metadata_prefetch() {
    if (selected_artist_idx < 0 ||
        selected_artist_idx >= (int)library.artists.size()) return;
    metadata_prefetch_artist_ = selected_artist_idx;

    std::vector<std::string> paths;
    auto& tracks = library.artists[selected_artist_idx].tracks;
    paths.reserve(tracks.size());
    for (auto& tr : tracks) {
        if (tr.is_youtube()) continue;
        if (tr.path.empty()) continue;
        if (tr.raw_duration > 0 && !tr.duration_str.empty() &&
            tr.duration_str != "??:??") continue;
        paths.push_back(tr.path);
    }

    uint64_t my_gen = ++metadata_prefetch_gen_;
    metadata_prefetch_done_.store(false);
    if (paths.empty()) { metadata_prefetch_done_.store(true); return; }

    metadata_prefetch_threads_.emplace_back([this, my_gen, paths = std::move(paths)]() {
        for (auto& p : paths) {
            if (metadata_prefetch_gen_.load() != my_gen) return;
            library.get_file_metadata(p);
        }
        if (metadata_prefetch_gen_.load() != my_gen) return;
        metadata_prefetch_done_.store(true);
    });
}

App::App() {
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_TIMER) != 0) {
        std::cerr << "SDL_Init: " << SDL_GetError() << "\n";
        std::exit(1);
    }
    int img_flags = IMG_Init(IMG_INIT_PNG | IMG_INIT_JPG);
    if (img_flags == 0) std::cerr << "[IMG] SDL_image init FAILED: " << IMG_GetError() << "\n";
    TTF_Init();
    audio.init();
    dsp.init(44100);
    setup_default_dsp_chain();

    window = SDL_CreateWindow("[MelRoms Player]",
                              SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                              win_w, win_h, SDL_WINDOW_RESIZABLE | SDL_WINDOW_SHOWN);
    g_window = window;
    renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    if (!renderer) renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_SOFTWARE);
    g_renderer = renderer;

    SDL_StartTextInput();

    if (fs::exists("icon.ico")) {
        SDL_Surface* ic = IMG_Load("icon.ico");
        if (ic) { SDL_SetWindowIcon(window, ic); SDL_FreeSurface(ic); }
    }

    visualizer = new WatchdogsVisualizer(win_w - 350, 200);
    loader = new BootScreen(renderer, win_w, win_h);
    loader->set_duration(3.0);
    lyrics = new LyricsEditor(this);
    playlist_dl = new PlaylistDownloader(this);

    try {
        discord = new DiscordRPC("1472951903636947150");
        discord->lyric_mode = true;
        if (!discord->connect()) std::cerr << "Discord not available\n";
    } catch (...) { delete discord; discord = nullptr; }

    prefs.load_config();
    visualizer->set_fps_limit(prefs.visualizer_fps);
    if (!prefs.library_path.empty()) library.base_path = prefs.library_path;
    if (!prefs.yt_folder.empty()) {
        std::cerr << "[App] yt_folder pref = " << prefs.yt_folder << "\n";
        youtube.set_download_folder(prefs.yt_folder);
        library.exclude_root_ = fs::path(prefs.yt_folder);
    } else {
        std::cerr << "[App] yt_folder pref is EMPTY - nothing will be pruned\n";
    }
    if (!prefs.cookies_path.empty() && fs::exists(prefs.cookies_path))
        youtube.set_cookies_path(prefs.cookies_path);

    if (!prefs.keybinds.count("toggle_video_display")) {
        Preferences::Keybind kb;
        kb.key  = SDLK_m;
        kb.mods = KMOD_CTRL;
        kb.used = true;
        prefs.keybinds["toggle_video_display"] = kb;
        prefs.save_config();
    }

    initialize_columns();
    load_columns();

    sort_column  = "album";
    sort_reverse = false;

    context_menu_options = {
        {"Add to Queue",       "queue"},
        {"Play Next",          "next"},
        {"Download & Queue",   "dl_queue"},
        {"Open File Location", "open"},
        {"Edit Properties",    "edit_props"},
        {"Send to Downloads",  "send_dl"},
        {"Search Lyrics",      "search_lyrics"}
    };
    lyrics_context_menu_options = {
        {"Edit Lyrics",    "edit_lyrics"},
        {"Toggle Overlay", "toggle_overlay"},
        {"Search Lyrics",  "search_lyrics"}
    };
    menus = {
        {"File",      [this]() { show_preferences = !show_preferences; prefs.visible = show_preferences; }},
        {"DSP",       [this]() { show_dsp_panel = !show_dsp_panel; dsp_drag_slider = -1; }},
        {"Library",   [this]() { toggle_search(); }},
        {"Downloads", [this]() { if (playlist_dl) playlist_dl->toggle(); }},
    };
    sidebar_sparkle = std::make_unique<ASCIISparkle>(0, 0, 350, 600);
    title_sparkle   = std::make_unique<ASCIISparkle>(400, 30, 400, 50);
    click_sound = generate_click_sound();
    youtube.set_app(this);
    g_fonts.font(10, false); g_fonts.font(11, false); g_fonts.font(12, false);
    g_fonts.font(13, false); g_fonts.font(14, true);
    library.total_tracks = 0;
    for (auto& a : library.artists) library.total_tracks += (int)a.tracks.size();
    last_particle_update = last_sparkle_update = last_seek_time = last_click_time = now_seconds();

    library.prune_excluded();
    invalidate_current_files();

    register_global_hotkeys();
    start_metadata_prefetch();
}

App::~App() {
    metadata_prefetch_gen_.fetch_add(1);
    for (auto& worker : metadata_prefetch_threads_)
        if (worker.joinable()) worker.join();
    if (recommendations_worker_.joinable()) recommendations_worker_.join();
    try { stop_playback(); } catch (...) {}
    unregister_global_hotkeys();
    if (click_sound) { Mix_FreeChunk(click_sound); click_sound = nullptr; }
    {
        std::lock_guard<std::mutex> lk(youtube_thumb_mutex_);
        youtube_thumb_pending_.clear();
    }
    for (auto& [_, t] : youtube_thumb_cache) if (t) SDL_DestroyTexture(t);
    youtube_thumb_cache.clear();
    for (auto& [_, t] : library.album_art_cache_) if (t) SDL_DestroyTexture(t);
    library.album_art_cache_.clear();
    video.stop();
    delete playlist_dl; playlist_dl = nullptr;
    delete visualizer; visualizer = nullptr;
    delete loader;     loader     = nullptr;
    delete lyrics;     lyrics     = nullptr;
    if (discord) { discord->close(); delete discord; discord = nullptr; }
    g_fonts.shutdown();
    save_columns();
    library.save_cache();
    dsp.shutdown();
    audio.shutdown();
    if (renderer) SDL_DestroyRenderer(renderer);
    if (window)   SDL_DestroyWindow(window);
    TTF_Quit(); IMG_Quit(); SDL_Quit();
}

void App::setup_default_dsp_chain() {
    dsp.clear_chain();
    dsp_selected_proc_ = -1;
}

void App::initialize_columns() {
    list_columns = {
        {"track",    "#",           40,  true},
        {"name",     "Track Title", 300, true},
        {"artist",   "Artist",      180, true},
        {"album",    "Album",       180, true},
        {"duration", "Duration",     80, true},
        {"size",     "Size",         80, true},
        {"path",     "Path",        400, false},
    };
}

void App::load_columns() {
    std::string home = get_env("USERPROFILE");
    if (home.empty()) home = get_env("HOME");
    if (home.empty()) home = ".";
    std::string path = join_path(home, ".melroms_columns.json");
    try {
        if (!fs::exists(path)) return;
        std::ifstream f(path);
        if (!f) return;
        nlohmann::json j; f >> j;
        if (!j.contains("columns") || !j["columns"].is_array()) return;
        std::vector<ListColumn> loaded;
        for (auto& jc : j["columns"]) {
            ListColumn c;
            c.id      = jc.value("id", "");
            c.label   = jc.value("label", c.id);
            c.width   = jc.value("width", 100);
            c.visible = jc.value("visible", true);
            if (c.id.empty()) continue;
            if (c.width < 30)  c.width = 30;
            if (c.width > 900) c.width = 900;
            loaded.push_back(c);
        }
        if (loaded.empty()) return;
        list_columns = loaded;
    } catch (...) {}
}

void App::save_columns() {
    std::string home = get_env("USERPROFILE");
    if (home.empty()) home = get_env("HOME");
    if (home.empty()) home = ".";
    std::string path = join_path(home, ".melroms_columns.json");
    try {
        nlohmann::json j;
        j["columns"] = nlohmann::json::array();
        for (auto& c : list_columns) {
            nlohmann::json jc;
            jc["id"]      = c.id;
            jc["label"]   = c.label;
            jc["width"]   = c.width;
            jc["visible"] = c.visible;
            j["columns"].push_back(jc);
        }
        std::ofstream f(path);
        f << j.dump(2);
    } catch (...) {}
}

void App::draw_text(const std::string& text, int x, int y,
                    SDL_Color color, bool bold, int max_width) {
    g_fonts.render(renderer, text, x, y, color, 13, bold, max_width);
}
void App::spawn_click_effect(int x, int y, SDL_Color color) {
    for (int i = 0; i < 8; ++i) particles.emplace_back((float)x, (float)y, color);
    for (int i = 0; i < 3; ++i) ascii_particles.emplace_back((float)x, (float)y);
    needs_redraw = true;
}
void App::show_download_error(const std::string& msg) {
    std::lock_guard<std::mutex> lk(error_mutex);
    error_queue.push(msg);
}
void App::process_error_queue() {
    std::lock_guard<std::mutex> lk(error_mutex);
    while (!error_queue.empty()) {
        std::string m = error_queue.front(); error_queue.pop();
        FileDialog::message_box("Download Error", m, true);
    }
}
bool App::lyrics_have_timestamps(const std::vector<LyricsLine>& l) const {
    for (auto& x : l) if (x.has_timestamp) return true;
    return false;
}

void App::draw_preferences() {
    if (!show_preferences) return;
    int panel_w = std::min(520, std::max(1, win_w - 32));
    int panel_h = std::min(680, std::max(1, win_h - 32));
    SDL_Rect pr = { (win_w - panel_w) / 2, (win_h - panel_h) / 2, panel_w, panel_h };
    prefs_rect = pr;
    prefs.click_rects.clear();
    draw_fill_rect(renderer, pr, THEME.menu_bg);
    draw_outline_rect(renderer, pr, THEME.accent, 1);
    int mx, my; SDL_GetMouseState(&mx, &my);
    SDL_Rect title_bar = {pr.x, pr.y, pr.w, 48};
    draw_fill_rect(renderer, title_bar, THEME.header_bg);
    g_fonts.render(renderer, "PREFERENCES", pr.x + 18, pr.y + 14,
                   THEME.accent, 17, true);
    SDL_Rect close_rect = {pr.x + pr.w - 38, pr.y + 10, 28, 28};
    prefs.click_rects["close"] = close_rect;
    bool hover = mx >= close_rect.x && mx < close_rect.x + close_rect.w &&
                 my >= close_rect.y && my < close_rect.y + close_rect.h;
    draw_fill_rect(renderer, close_rect, hover ? THEME.accent : THEME.list_bg);
    g_fonts.render(renderer, "X", close_rect.x + 9, close_rect.y + 7,
                   hover ? THEME.bg : THEME.text, 12, true);
    int y = pr.y + 58;
    draw_text("MUSIC LIBRARY", pr.x + 18, y, THEME.sidebar_accent, true);
    y += 20;

    std::string path_lbl = "LIBRARY_PATH: " +
        (library.base_path.empty() ? std::string("NOT_SET") : library.base_path);
    SDL_Rect path_rect = { pr.x + 18, y, pr.w - 36, 28 };
    prefs.click_rects["path"] = path_rect;
    hover = (mx >= path_rect.x && mx < path_rect.x + path_rect.w &&
             my >= path_rect.y && my < path_rect.y + path_rect.h);
    draw_fill_rect(renderer, path_rect, THEME.list_bg);
    if (hover) draw_outline_rect(renderer, path_rect, THEME.blurple, 1);
    draw_text(path_lbl, path_rect.x + 8, path_rect.y + 5,
              hover ? THEME.search_accent : THEME.text, false, path_rect.w - 10);
    y += 36;

    draw_text("DOWNLOADS", pr.x + 18, y, THEME.sidebar_accent, true);
    y += 20;

    std::string yt_lbl = "YouTube Download Folder: " +
        (youtube.download_folder().empty() ? std::string("NOT SET")
                                           : youtube.download_folder().string());
    SDL_Rect yt_rect = { pr.x + 18, y, pr.w - 36, 28 };
    prefs.click_rects["yt_folder"] = yt_rect;
    hover = (mx >= yt_rect.x && mx < yt_rect.x + yt_rect.w &&
             my >= yt_rect.y && my < yt_rect.y + yt_rect.h);
    draw_fill_rect(renderer, yt_rect, THEME.list_bg);
    if (hover) draw_outline_rect(renderer, yt_rect, THEME.blurple, 1);
    draw_text(yt_lbl, yt_rect.x + 8, yt_rect.y + 5,
              hover ? THEME.search_accent : THEME.text, false, yt_rect.w - 10);
    y += 32;

    std::string ck_lbl;
    bool ck_ok = false;
    if (prefs.cookies_path.empty()) {
        ck_lbl = "YouTube Cookies File: NOT SET  (click to pick cookies.txt)";
    } else if (!fs::exists(prefs.cookies_path)) {
        ck_lbl = "YouTube Cookies File: MISSING  " + prefs.cookies_path + "  (click to fix)";
    } else {
        ck_lbl = "YouTube Cookies File: " + prefs.cookies_path;
        ck_ok = true;
    }
    SDL_Rect ck_rect = { pr.x + 18, y, pr.w - 36, 28 };
    prefs.cookies_btn_rect = ck_rect;
    hover = (mx >= ck_rect.x && mx < ck_rect.x + ck_rect.w &&
             my >= ck_rect.y && my < ck_rect.y + ck_rect.h);
    draw_fill_rect(renderer, ck_rect, THEME.list_bg);
    if (hover) draw_outline_rect(renderer, ck_rect, THEME.blurple, 1);
    SDL_Color ck_col = hover ? THEME.search_accent
                      : (ck_ok ? SDL_Color{140, 220, 140, 255} : THEME.text);
    draw_text(ck_lbl, ck_rect.x + 8, ck_rect.y + 5, ck_col, false, ck_rect.w - 10);
    y += 36;

    draw_text("VISUALIZER", pr.x + 18, y, THEME.sidebar_accent, true);
    y += 20;

    std::string fps_lbl = "VISUALIZER FPS LIMIT: " +
        (prefs.visualizer_fps == 0 ? std::string("UNLIMITED")
                                   : std::to_string(prefs.visualizer_fps));
    SDL_Rect fps_rect = { pr.x + 18, y, pr.w - 36, 28 };
    prefs.click_rects["visualizer_fps"] = fps_rect;
    hover = (mx >= fps_rect.x && mx < fps_rect.x + fps_rect.w &&
             my >= fps_rect.y && my < fps_rect.y + fps_rect.h);
    draw_fill_rect(renderer, fps_rect, THEME.list_bg);
    if (hover) draw_outline_rect(renderer, fps_rect, THEME.blurple, 1);
    draw_text(fps_lbl, fps_rect.x + 8, fps_rect.y + 5,
              hover ? THEME.search_accent : THEME.text, false, fps_rect.w - 10);
    y += 36;

    draw_text("KEYBOARD SHORTCUTS", pr.x + 18, y, THEME.sidebar_accent, true);
    y += 21;

    const char* actions[][2] = {
        {"Play / Pause",       "play_pause"},
        {"Next Track",         "next_track"},
        {"Previous Track",     "prev_track"},
        {"Volume Up",          "volume_up"},
        {"Volume Down",        "volume_down"},
        {"Skip Forward (5s)",  "skip_forward"},
        {"Skip Backward (5s)", "skip_backward"},
        {"Toggle Visualizer",  "toggle_visualizer"},
        {"Toggle Search",      "toggle_search"},
        {"Add Timestamp",      "add_timestamp"},
        {"Toggle Video Display","toggle_video_display"}
    };
    int footer_y = pr.y + pr.h - 34;
    int row_step = std::min(25, std::max(18, (footer_y - y) / 11));
    int row_h = row_step - 2;
    for (auto& a : actions) {
        SDL_Rect rr = { pr.x + 24, y, pr.w - 48, row_h };
        std::string kn = "?";
        auto it = prefs.keybinds.find(a[1]);
        if (it != prefs.keybinds.end()) kn = prefs.key_name(it->second);
        SDL_Color bg = (prefs.awaiting_action == a[1]) ? THEME.accent : THEME.list_bg;
        SDL_Color fg = (prefs.awaiting_action == a[1]) ? THEME.bg : THEME.text;
        draw_fill_rect(renderer, rr, bg);
        bool h = (mx >= rr.x && mx < rr.x + rr.w && my >= rr.y && my < rr.y + rr.h);
        if (h && prefs.awaiting_action.empty())
            draw_outline_rect(renderer, rr, THEME.blurple, 2);
        draw_text(std::string(a[0]) + ": " + kn, rr.x + 10, rr.y + 4, fg);
        prefs.click_rects[a[1]] = rr;
        y += row_step;
    }
    if (prefs.restart_required)
        draw_text("Restart suggested for keybind changes",
                  pr.x + 18, pr.y + pr.h - 24, THEME.accent_light, true);
}

void App::draw_dsp_add_menu() {
    std::vector<std::string> items = {
        "Graphic EQ (31-band)",
        "Resampler (PPHS)",
        "Resampler (SSRC)",
        "Skip Silence",
        "Advanced Limiter",
        "Meier Crossfeed",
        "Move Stereo to Rear",
        "Balance",
        "Convert 5.1 to Stereo",
        "Convert Mono to Stereo",
        "Convert Stereo to 4 Channels",
        "Downmix 7.1 to 5.1",
        "Reverse Channels",
        "Rotate Channels",
        "ReplayGain",
        "Compressor",
        "Noise Gate",
        "Tone Control (Bass/Treble)",
        "Stereo Widener",
        "Vocal Remover",
        "DC Blocker",
        "Peak Normalizer",
        "Echo / Delay",
        "Reverb",
        "Soft Clip / Drive",
        "Bit Crusher"
    };
    int rows_per_column = ((int)items.size() + 1) / 2;
    int mw = 420, row_h = 24;
    int mh = rows_per_column * row_h + 8;
    int x = dsp_add_menu_x_, y = dsp_add_menu_y_;
    if (x + mw > win_w) x = win_w - mw;
    if (y + mh > win_h) y = win_h - mh;

    draw_fill_rect(renderer, {x, y, mw, mh}, THEME.menu_bg);
    draw_outline_rect(renderer, {x, y, mw, mh}, THEME.border, 1);

    int mx, my; SDL_GetMouseState(&mx, &my);
    for (size_t i = 0; i < items.size(); ++i) {
        int col = (int)i / rows_per_column;
        int row_index = (int)i % rows_per_column;
        int col_w = (mw - 12) / 2;
        SDL_Rect row = { x + 4 + col * col_w, y + 4 + row_index * row_h,
                         col_w - 4, row_h - 2 };
        bool hover = mx >= row.x && mx < row.x + row.w &&
                     my >= row.y && my < row.y + row.h;
        if (hover) draw_fill_rect(renderer, row, THEME.menu_hover);
        g_fonts.render(renderer, items[i], row.x + 8, row.y + 4,
                       hover ? THEME.nowplaying : THEME.text, 12, false);
    }
}

void App::draw_dsp_panel() {
    if (!show_dsp_panel) return;

    int pw = std::min(820, std::max(1, win_w - 24));
    int ph = std::min(560, std::max(1, win_h - 24));
    int px = (win_w - pw) / 2;
    int py = (win_h - ph) / 2;
    SDL_Rect panel = { px, py, pw, ph };
    dsp_panel_rect = panel;

    int mx, my; SDL_GetMouseState(&mx, &my);

    draw_fill_rect(renderer, panel, {16, 16, 24, 250});
    draw_outline_rect(renderer, panel, THEME.accent, 1);

    SDL_Rect header = { px, py, pw, 40 };
    draw_fill_rect(renderer, header, {26, 26, 36, 255});
    g_fonts.render(renderer, "DSP Chain", px + 16, py + 12,
                   THEME.nowplaying, 14, true);

    SDL_Rect close_btn = { px + pw - 40, py + 10, 26, 24 };
    bool close_hover = mx >= close_btn.x && mx < close_btn.x + close_btn.w &&
                       my >= close_btn.y && my < close_btn.y + close_btn.h;
    draw_fill_rect(renderer, close_btn,
                   close_hover ? SDL_Color{120,40,40,255} : SDL_Color{42,42,52,255});
    g_fonts.render(renderer, "X", close_btn.x + 9, close_btn.y + 5,
                   close_hover ? SDL_Color{255,160,160,255} : THEME.text, 13, true);

    SDL_Rect bypass_btn = {px + pw - 402, py + 10, 68, 24};
    SDL_Rect save_btn = { px + pw - 326, py + 10, 64, 24 };
    SDL_Rect load_btn = { px + pw - 256, py + 10, 64, 24 };
    SDL_Rect import_btn = { px + pw - 186, py + 10, 136, 24 };
    const char* bypass_label = dsp.bypassed() ? "DSP OFF" : "DSP ON";
    for (auto [button, label] : {std::pair{bypass_btn, bypass_label},
                                 std::pair{save_btn, "Save"},
                                 std::pair{load_btn, "Load"},
                                 std::pair{import_btn, "Import FxSound"}}) {
        bool hover = mx >= button.x && mx < button.x + button.w &&
                     my >= button.y && my < button.y + button.h;
        draw_fill_rect(renderer, button,
                       hover ? SDL_Color{49, 88, 78, 255} : THEME.list_bg);
        draw_outline_rect(renderer, button, THEME.blurple, 1);
        g_fonts.render(renderer, label, button.x + 8, button.y + 5,
                       hover ? THEME.accent_green : THEME.text, 11, true);
    }

    SDL_Rect chain_rc  = { px + 12, py + 50, 260, ph - 62 };
    SDL_Rect params_rc = { px + 284, py + 50, pw - 296, ph - 62 };

    draw_fill_rect(renderer, chain_rc, THEME.list_bg);
    draw_outline_rect(renderer, chain_rc, THEME.border, 1);
    g_fonts.render(renderer, "Active chain",
                   chain_rc.x + 8, chain_rc.y + 6, THEME.text_dim, 11, true);

    auto snapshot = dsp.chain_snapshot();

    int row_h = 26;
    int visible_rows = std::max(1, (chain_rc.h - 70) / row_h);
    dsp_chain_scroll_ = std::clamp(dsp_chain_scroll_, 0,
                                   std::max(0, (int)snapshot.size() - visible_rows));
    for (size_t i = (size_t)dsp_chain_scroll_;
         i < snapshot.size() && i < (size_t)(dsp_chain_scroll_ + visible_rows); ++i) {
        int list_y = chain_rc.y + 26 + ((int)i - dsp_chain_scroll_) * row_h;
        SDL_Rect row = { chain_rc.x + 4, list_y, chain_rc.w - 8, row_h - 2 };
        bool selected = ((int)i == dsp_selected_proc_);
        bool hover = mx >= row.x && mx < row.x + row.w &&
                     my >= row.y && my < row.y + row.h;
        if (selected) draw_fill_rect(renderer, row, THEME.search_accent);
        else if (hover) draw_fill_rect(renderer, row, THEME.header_bg);

        SDL_Rect cb = { row.x + 4, row.y + 5, 14, 14 };
        draw_outline_rect(renderer, cb,
                          snapshot[i]->active() ? THEME.accent_green : THEME.border, 1);
        if (snapshot[i]->active())
            draw_fill_rect(renderer, { cb.x + 3, cb.y + 3, 8, 8 }, THEME.accent_green);

        std::string label = snapshot[i]->name();
        g_fonts.render(renderer, label, row.x + 24, row.y + 5,
                       selected ? THEME.nowplaying : THEME.text, 12, false,
                       row.w - 60);

        int bx = row.x + row.w - 56;
        SDL_Rect up  = { bx,      row.y + 4, 16, 18 };
        SDL_Rect dn  = { bx + 18, row.y + 4, 16, 18 };
        SDL_Rect del = { bx + 36, row.y + 4, 16, 18 };
        draw_fill_rect(renderer, up, THEME.header_bg);
        draw_fill_rect(renderer, dn, THEME.header_bg);
        draw_fill_rect(renderer, del, {92, 48, 42, 255});
        g_fonts.render(renderer, "^", up.x + 5, up.y + 2, THEME.text, 12, false);
        g_fonts.render(renderer, "v", dn.x + 5, dn.y + 2, THEME.text, 12, false);
        g_fonts.render(renderer, "x", del.x + 5, del.y + 2,
                       {255, 150, 150, 255}, 12, false);
    }

    SDL_Rect add_btn = { chain_rc.x + 4, chain_rc.y + chain_rc.h - 32,
                         chain_rc.w - 8, 26 };
    bool add_hover = mx >= add_btn.x && mx < add_btn.x + add_btn.w &&
                     my >= add_btn.y && my < add_btn.y + add_btn.h;
    draw_fill_rect(renderer, add_btn, add_hover ? THEME.menu_hover : THEME.header_bg);
    draw_outline_rect(renderer, add_btn, THEME.blurple, 1);
    g_fonts.render(renderer, "+ Add processor",
                   add_btn.x + 60, add_btn.y + 6, THEME.text, 12, false);

    draw_fill_rect(renderer, params_rc, THEME.list_bg);
    draw_outline_rect(renderer, params_rc, THEME.border, 1);

    if (dsp_selected_proc_ < 0 ||
        dsp_selected_proc_ >= (int)snapshot.size()) {
        g_fonts.render(renderer, "Select a processor on the left, or click Add.",
                       params_rc.x + 16, params_rc.y + 16,
                       THEME.text_dim, 12, false, params_rc.w - 32);
    } else {
        auto& proc = snapshot[dsp_selected_proc_];
        g_fonts.render(renderer, proc->name(),
                       params_rc.x + 16, params_rc.y + 10,
                       THEME.nowplaying, 13, true);
        auto parameters = proc->params();

        if (auto* eq = dynamic_cast<EQ31*>(proc.get())) {
            int band_x0 = params_rc.x + 24;
            int band_w  = (params_rc.w - 48) / EQ31::NUM_BANDS;
            if (band_w < 6) band_w = 6;
            int eq_top  = params_rc.y + 128;
            int eq_h    = std::max(40, params_rc.h - 174);
            int zero_y  = eq_top + eq_h / 2;
            draw_line_c(renderer, band_x0, zero_y,
                        band_x0 + EQ31::NUM_BANDS * band_w, zero_y,
                        {70, 70, 90, 160});
            for (int i = 0; i < EQ31::NUM_BANDS; ++i) {
                int bx = band_x0 + i * band_w;
                SDL_Rect track = { bx + band_w / 2 - 4, eq_top, 8, eq_h };
                draw_fill_rect(renderer, track, {30, 30, 42, 255});
                float g = eq->get_gain(i);
                float norm = (g + 12.0f) / 24.0f;
                if (norm < 0) norm = 0; if (norm > 1) norm = 1;
                int ty = eq_top + eq_h - (int)(norm * eq_h);
                SDL_Rect thumb = { bx + band_w / 2 - 6, ty - 3, 12, 6 };
                draw_fill_rect(renderer, thumb, THEME.sidebar_accent);
            }
            g_fonts.render(renderer, "20 Hz",
                           band_x0, eq_top + eq_h + 4, THEME.text_dim, 10, false);
            g_fonts.render(renderer, "20 kHz",
                           band_x0 + EQ31::NUM_BANDS * band_w - 40,
                           eq_top + eq_h + 4, THEME.text_dim, 10, false);
        }
        if (parameters.empty()) {
            g_fonts.render(renderer, "(no editable parameters)",
                           params_rc.x + 20, params_rc.y + 40,
                           THEME.text_dim, 12, false);
        }
        int row_h = 54;
        for (size_t i = 0; i < parameters.size(); ++i) {
            int row_y = params_rc.y + 40 + (int)i * row_h;
            if (row_y + row_h > params_rc.y + params_rc.h - 8) break;
            auto& param = parameters[i];
            float value;
            {
                std::lock_guard<std::mutex> lk(proc->process_mutex_);
                value = param.get ? param.get() : 0.0f;
            }
            char value_text[48];
            if (param.is_int)
                std::snprintf(value_text, sizeof(value_text), "%d%s",
                              (int)std::lround(value), param.suffix.c_str());
            else
                std::snprintf(value_text, sizeof(value_text), "%.2f%s",
                              value, param.suffix.c_str());
            g_fonts.render(renderer, param.name + ": " + value_text,
                           params_rc.x + 16, row_y + 2, THEME.text, 11, false,
                           params_rc.w - 32);
            SDL_Rect track = {params_rc.x + 18, row_y + 29, params_rc.w - 36, 7};
            draw_fill_rect(renderer, track, THEME.header_bg);
            float range = param.max_val - param.min_val;
            float normalized = range > 0.0f
                ? std::clamp((value - param.min_val) / range, 0.0f, 1.0f) : 0.0f;
            SDL_Rect filled = track;
            filled.w = (int)(track.w * normalized);
            if (filled.w > 0) draw_fill_rect(renderer, filled, THEME.nowplaying);
            draw_filled_circle(renderer, track.x + (int)(track.w * normalized),
                               track.y + track.h / 2, 5, THEME.accent_green);
        }
    }

    if (!dsp_loaded_preset_name_.empty() &&
        now_seconds() < dsp_preset_toast_until_) {
        std::string msg = "Loaded preset '" + dsp_loaded_preset_name_ + "'";
        if (dsp_preset_mapped_count_ > 0)
            msg += " (" + std::to_string(dsp_preset_mapped_count_) + " params)";
        if (!dsp_preset_note_.empty())
            msg += "  -  " + dsp_preset_note_;
        g_fonts.render(renderer, msg, px + 20, py + ph - 24,
                       THEME.accent_green, 11, false, pw - 40);
    }

    if (show_dsp_add_menu_) draw_dsp_add_menu();
}

void App::update(double dt) {
    (void)dt;
    double t = now_seconds();
    process_error_queue();

    if (playlist_dl) playlist_dl->update();
    if (recommendations_worker_done_.load() && recommendations_worker_.joinable())
        recommendations_worker_.join();
    if (recommendations_pending_ready_.exchange(false)) {
        std::string result_for;
        {
            std::lock_guard<std::mutex> lk(recommendations_mutex_);
            result_for = recommendations_pending_for_;
            if (result_for == current_video_id) {
                recommended_videos = std::move(recommendations_pending_);
                recommendations_loaded = recommendations_pending_loaded_;
            }
            recommendations_pending_.clear();
        }
        needs_redraw = true;
        if (result_for != current_video_id && current_track_type == "youtube" &&
            !current_video_id.empty())
            start_recommendations_fetch(current_video_id);
    }

    if (audio_pause_for_video_) {
        bool ready     = video.is_running() && video.first_frame_ready();
        bool failed    = !video.is_running();
        bool timed_out = (now_seconds() - audio_pause_started_) > 2.5;

        if (ready || failed || timed_out) {
            if (timed_out && !ready && !failed) {
                std::cerr << "[Video] first-frame timeout - starting audio anyway\n";
            }
            audio.play(0.0);
            audio_start_time = now_seconds();
            audio_paused_pos = 0;
            if (video.is_running()) video.begin_streaming();
            audio_pause_for_video_ = false;
            audio_pause_started_ = 0.0;
            needs_redraw = true;
        }
    }

    {
        std::vector<std::pair<std::string, std::vector<uint8_t>>> ready;
        {
            std::lock_guard<std::mutex> lk(youtube_thumb_mutex_);
            if (!youtube_thumb_pending_.empty()) {
                for (auto& kv : youtube_thumb_pending_)
                    ready.emplace_back(kv.first, std::move(kv.second));
                youtube_thumb_pending_.clear();
            }
        }
        for (auto& [vid, bytes] : ready) {
            if (bytes.empty()) continue;
            SDL_RWops* rw = SDL_RWFromConstMem(bytes.data(), (int)bytes.size());
            if (!rw) continue;
            SDL_Surface* s = IMG_Load_RW(rw, 1);
            if (!s) continue;
            SDL_Surface* sc = SDL_CreateRGBSurfaceWithFormat(
                0, 350, 350, 32, SDL_PIXELFORMAT_RGBA8888);
            if (sc) { SDL_BlitScaled(s, nullptr, sc, nullptr);
                      SDL_FreeSurface(s); s = sc; }
            SDL_Texture* tex = SDL_CreateTextureFromSurface(renderer, s);
            SDL_FreeSurface(s);
            if (!tex) continue;
            if (youtube_thumb_cache.size() > 64) {
                for (auto& [_, tt] : youtube_thumb_cache) if (tt) SDL_DestroyTexture(tt);
                youtube_thumb_cache.clear();
            }
            youtube_thumb_cache[vid] = tex;
            if (vid == current_video_id && current_track_type == "youtube")
                current_album_art = tex;
            needs_redraw = true;
        }
    }

    {
        std::vector<Track> ready;
        {
            std::lock_guard<std::mutex> lk(dl_queue_mutex_);
            if (!dl_queue_ready_.empty()) ready.swap(dl_queue_ready_);
        }
        for (auto& tr : ready) {
            bool play_immediately = tr.play_after_download;
            tr.play_after_download = false;
            add_downloaded_to_library(tr);
            if (play_immediately) {
                std::cerr << "[DLQ] play after download: " << tr.title << "\n";
                play_file(tr, -1, false);
            } else if (current_track.empty()) {
                std::cerr << "[DLQ] autoplay: " << tr.title << "\n";
                play_file(tr, -1, false);
            } else {
                int insert_at = (current_queue_index >= 0)
                              ? current_queue_index + 1
                              : 0;
                if (insert_at > (int)play_queue.size())
                    insert_at = (int)play_queue.size();
                play_queue.insert(play_queue.begin() + insert_at, tr);
                needs_redraw = true;
            }
        }
    }

    if (metadata_prefetch_done_.exchange(false)) {
        invalidate_current_files();
        if (!current_track.empty()) {
            auto& files = get_current_files();
            for (size_t i = 0; i < files.size(); ++i) {
                if (files[i].path == current_track) {
                    current_track_index = (int)i;
                    break;
                }
            }
        }
        needs_redraw = true;
    }

    {
        std::vector<Track> done;
        std::string done_q;
        {
            std::lock_guard<std::mutex> lk(yt_search_mutex_);
            if (!yt_search_query_.empty()) {
                done   = std::move(yt_search_new_results_);
                done_q = std::move(yt_search_query_);
                yt_search_new_results_.clear();
                yt_search_query_.clear();
            }
        }
        if (!done_q.empty()) {
            auto it = search_cache.find(done_q);
            if (it == search_cache.end()) {
                search_cache[done_q] = done;
            } else {
                auto& cached = it->second;
                std::unordered_set<std::string> existing_ids;
                for (auto& t : cached) if (!t.id.empty()) existing_ids.insert(t.id);
                for (auto& t : done) {
                    if (!t.id.empty() && existing_ids.count(t.id)) continue;
                    cached.push_back(t);
                    if (!t.id.empty()) existing_ids.insert(t.id);
                }
            }
            if (search_query == done_q) {
                search_results_cache = search_cache[done_q];
                invalidate_current_files();
            }
            needs_redraw = true;
        }
    }

    if (current_track_type == "audio") {
        bool video_playing = path_is_video(current_track) && video.is_running();
        bool now_playing = audio.is_playing() || video_playing;
        if (!is_paused && now_playing && !is_skipping && t - last_seek_time > 0.2) {
            if (audio.is_playing()) {
                double np = std::max(0.0, audio.get_position());
                current_track_position = np;
                if (track_length > 0 && np >= track_length - 0.5) play_next_track();
            } else {
                current_track_position = std::max(0.0, t - audio_start_time);
            }
        }
        else if (!is_paused && !is_skipping && !current_track.empty() &&
                 audio_was_playing_ && !now_playing &&
                 t - last_track_end_time_ > 0.5 && !audio_pause_for_video_) {
            last_track_end_time_ = t;
            std::string before = current_track;
            play_next_track();
            if (current_track == before) {
                is_paused = true;
                if (discord && discord->is_connected())
                    update_discord(nullptr, current_track_position);
            }
        }
        if (is_skipping && t - last_seek_time > 0.2) is_skipping = false;
        audio_was_playing_ = audio.is_playing() || video.is_running();
    }
    if (current_track_type == "youtube") {
        if (youtube.track_ended.load()) {
            youtube.track_ended.store(false);
            play_next_track();
        } else if (!is_paused && youtube.is_playing()) {
            current_track_position = youtube.get_position();
            if (track_length > 0 && current_track_position >= track_length - 0.5)
                play_next_track();
        }
        if (is_skipping && t - last_seek_time > 0.2) is_skipping = false;
    }

    if (lyrics) lyrics->update();

    if (discord && discord->is_connected() && !current_track.empty()) {
        auto& lyr = lyrics->get_lyrics_for_display();
        int cl = lyrics->current_line();
        std::string lt;
        if (cl >= 0 && cl < (int)lyr.size()) lt = lyr[cl].text;
        if (lt != last_rpc_lyric) {
            last_rpc_lyric = lt;
            discord->set_lyric_line(lt);
        }
        if (t - last_discord_update > 8.0) {
            if (current_track_type == "youtube")
                update_discord_for_youtube();
            else
                update_discord(nullptr, -1);
        }
    }

    if (t - last_particle_update >= particle_update_interval) {
        last_particle_update = t;
        if (!particles.empty()) {
            std::vector<ClickParticle> k;
            for (auto& p : particles) if (p.update()) k.push_back(p);
            particles.swap(k);
            needs_redraw = true;
        }
        if (!ascii_particles.empty()) {
            std::vector<ASCIIClickParticle> k;
            for (auto& p : ascii_particles) if (p.update()) k.push_back(p);
            ascii_particles.swap(k);
            needs_redraw = true;
        }
    }
    if (t - last_sparkle_update >= sparkle_update_interval) {
        float sparkle_dt = (float)std::min(t - last_sparkle_update, 0.1);
        last_sparkle_update = t;
        if (sidebar_sparkle) sidebar_sparkle->update(sparkle_dt);
        if (title_sparkle)   title_sparkle->update(sparkle_dt);
        needs_redraw = true;
    }
    check_pending_search();
    if (visualizer_enabled && visualizer) {
        bool playing = !is_paused && (audio.is_playing() || youtube.is_playing());
        visualizer->set_audio_level(
            playing ? dsp.output_level() : 0.0f,
            playing ? dsp.bass_level() : 0.0f);
        visualizer->update_auto_cycle();
    }
}

void App::add_downloaded_to_library(const Track& t) {
    if (t.path.empty()) return;

    std::string artist_name = t.artist.empty() ? "YouTube" : t.artist;
    auto it = std::find_if(library.artists.begin(), library.artists.end(),
                           [&](const Artist& a){ return a.name == artist_name; });
    if (it == library.artists.end()) {
        Artist a;
        a.name = artist_name;
        Track copy = t;
        copy.artist = artist_name;
        a.tracks.push_back(std::move(copy));
        library.artists.push_back(std::move(a));
        std::sort(library.artists.begin(), library.artists.end(),
                  [](const Artist& x, const Artist& y){
                      return to_lower(x.name) < to_lower(y.name);
                  });
    } else {
        for (auto& existing : it->tracks) {
            if (existing.path == t.path) return;
        }
        Track copy = t;
        copy.artist = artist_name;
        it->tracks.push_back(std::move(copy));
    }

    library.total_tracks = 0;
    for (auto& a : library.artists) library.total_tracks += (int)a.tracks.size();

    library.track_cache_.clear();
    invalidate_current_files();
    library.save_cache();
    needs_redraw = true;
}

void App::draw() {
    SDL_GetWindowSize(window, &win_w, &win_h);
    int w = win_w, h = win_h;
    int menu_h = std::min(28, std::max(0, h));
    int body_h = std::max(0, h - menu_h);
    int sidebar_w = std::min(350, std::max(1, w / 3));
    int v_h = std::min(200, body_h / 3);
    int art_h = std::min(350, body_h / 2);
    int list_gap = std::min(30, body_h / 10);
    int list_h = std::max(0, body_h - v_h - list_gap);
    recommendations_width = show_recommendations
        ? std::min(350, std::max(0, w - sidebar_w - 250)) : 0;
    sidebar_width_ = sidebar_w;
    visualizer_height_ = v_h;
    menu_height_ = menu_h;
    album_art_rect_ = {0, h - art_h, sidebar_w, art_h};
    SDL_SetRenderDrawColor(renderer, THEME.bg.r, THEME.bg.g, THEME.bg.b, 255);
    SDL_RenderClear(renderer);

    if (title_sparkle) {
        title_sparkle->x = 400; title_sparkle->y = 30;
        title_sparkle->width = 400; title_sparkle->height = 50;
    }

    draw_menu_bar();
    draw_artist_sidebar({0, menu_h, sidebar_w, std::max(0, body_h - art_h)});
    draw_main_file_list({sidebar_w, menu_h, w - sidebar_w - recommendations_width,
                         list_h});

    if (show_recommendations && recommendations_width > 0)
        draw_recommendations_panel({w - recommendations_width, menu_h,
                                    recommendations_width, list_h});

    if (visualizer_enabled && visualizer) {
        visualizer->draw(renderer, {sidebar_w, h - v_h,
                                    w - sidebar_w - recommendations_width, v_h});
    } else {
        SDL_Rect vr = {sidebar_w, h - v_h, w - sidebar_w - recommendations_width, v_h};
        draw_fill_rect(renderer, vr, {0,0,0,255});
        draw_outline_rect(renderer, vr, THEME.border, 1);
        draw_text("VISUALIZER DISABLED [CTRL+V TO TOGGLE]",
                  vr.x + vr.w/2 - 180, vr.y + vr.h/2 - 10, THEME.text_dim, true);
    }

    if (show_search) {
        SDL_Rect sr = {sidebar_w, menu_h, w - sidebar_w - recommendations_width, 40};
        draw_fill_rect(renderer, sr, THEME.menu_bg);
        draw_line_c(renderer, sidebar_w, menu_h + 39,
                    w - recommendations_width, menu_h + 39, THEME.blurple);
        std::string q = search_query.empty() ? "_" : search_query;
        draw_text(" SEARCH_NODES: " + q + "_",
                  sidebar_w + 15, menu_h + 12, THEME.search_accent, true);
    }

    SDL_Rect art_rect = album_art_rect_;
    draw_fill_rect(renderer, art_rect, {5,5,10,255});
    draw_outline_rect(renderer, art_rect, THEME.border, 1);

    bool is_video_track = (!current_track.empty()
                           && current_track_type == "audio"
                           && path_is_video(current_track));

    bool rendered_video = false;
    if (is_video_track && show_video_in_art_ && video.is_running()) {
        SDL_Texture* vt = video.get_texture(renderer);
        if (vt) {
            SDL_Rect dst = { art_rect.x, art_rect.y, art_rect.w, art_rect.h };
            SDL_RenderCopy(renderer, vt, nullptr, &dst);
            rendered_video = true;
        }
    }

    if (!rendered_video) {
        SDL_Texture* scaled_art = nullptr;
        if (!current_track.empty()) {
            if (current_track_type == "youtube") {
                scaled_art = current_album_art;
            } else {
                scaled_art = library.get_album_art(renderer, current_track);
                if (!scaled_art && current_album_art)
                    scaled_art = current_album_art;
            }
        }
        if (scaled_art) {
            int aw, ah;
            SDL_QueryTexture(scaled_art, nullptr, nullptr, &aw, &ah);
            double r = std::min(sidebar_w / (double)aw, art_h / (double)ah);
            int nw = (int)(aw * r), nh = (int)(ah * r);
            SDL_Rect dst = {art_rect.x + (sidebar_w - nw)/2,
                            art_rect.y + (art_h - nh)/2, nw, nh};
            SDL_RenderCopy(renderer, scaled_art, nullptr, &dst);
        } else {
            SDL_Rect box = {art_rect.x + 10, art_rect.y + 10, art_rect.w - 20, art_rect.h - 20};
            draw_fill_rect(renderer, box, THEME.purple_dark);
            draw_outline_rect(renderer, box, THEME.blurple, 2);
            draw_text("NO ART", art_rect.x + art_rect.w/2 - 30,
                      art_rect.y + art_rect.h/2 - 10, THEME.text_dim, true);
        }
    }

    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
    draw_fill_rect(renderer, art_rect, {0, 0, 0, 38});

    if (show_lyrics_overlay && lyrics) {
        const auto& lyr_lines = lyrics->get_lyrics_for_display();
        if (!lyr_lines.empty()) {
            SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
            draw_fill_rect(renderer, art_rect, {0, 0, 0, 60});
        }
    }

    if (lyrics && show_lyrics_overlay) {
        lyrics->draw_overlay(renderer, art_rect, current_album_art);
    }

    if (show_preferences) draw_preferences();
    draw_context_menu();
    draw_lyrics_context_menu();
    draw_column_menu();

    if (lyrics) {
        lyrics->draw_editor(renderer, w, h);
        lyrics->draw_search(renderer, w, h);
        lyrics->draw_options(renderer, w, h);
    }
    if (properties.is_open()) properties.draw(renderer, w, h);
    if (playlist_dl) playlist_dl->draw(renderer, w, h);

    if (show_dsp_panel) draw_dsp_panel();

    if (title_sparkle) title_sparkle->draw(renderer);
    for (auto& p : particles) p.draw(renderer);
    for (auto& p : ascii_particles) p.draw(renderer);
}

void App::run() {
    running = true;
    double prev = now_seconds();
    while (running) {
        double now = now_seconds();
        double dt = now - prev; prev = now;
        if (dt > 0.1) dt = 0.1;
        handle_events();
        update(dt);

        bool focused = (SDL_GetWindowFlags(window) & SDL_WINDOW_INPUT_FOCUS) != 0;
        bool drew = false;
        if (is_loading) {
            is_loading = loader->draw();
            SDL_RenderPresent(renderer);
            drew = true;
            if (!is_loading) needs_redraw = true;
        } else {
            if (visualizer_enabled && visualizer && focused) needs_redraw = true;
            if (current_track_type == "audio" && path_is_video(current_track)
                && show_video_in_art_ && video.is_running()) needs_redraw = true;
            if (needs_redraw) {
                draw();
                SDL_RenderPresent(renderer);
                needs_redraw = false;
                drew = true;
            }
        }
        SDL_Delay(drew ? 1 : 8);
    }
}

void App::draw_menu_bar() {
    int w = win_w;
    draw_fill_rect(renderer, {0, 0, w, 28}, THEME.header_bg);
    int x = 10, mx, my; SDL_GetMouseState(&mx, &my);
    for (auto& [label, fn] : menus) {
        int tw, th; g_fonts.measure(label, 13, false, tw, th);
        SDL_Rect r = { x, 0, tw + 15, 28 };
        if (mx >= r.x && mx < r.x + r.w && my >= r.y && my < r.y + r.h)
            draw_fill_rect(renderer, r, THEME.sidebar);
        draw_text(label, x + 7, 5, THEME.text);
        x += r.w;
    }
    std::string rec_label = show_recommendations ? "Hide" : "Rec.";
    int tw, th; g_fonts.measure(rec_label, 13, false, tw, th);
    SDL_Rect rr = { x, 0, tw + 20, 28 };
    if (mx >= rr.x && mx < rr.x + rr.w && my >= rr.y && my < rr.y + rr.h)
        draw_fill_rect(renderer, rr, THEME.sidebar);
    draw_text(rec_label, rr.x + 5, 5, THEME.text);
    recommendations_button_rect = rr;

    int seek_x = sidebar_width_, seek_w = std::min(400, std::max(0, w - sidebar_width_ - 300));
    SDL_Rect seek = { seek_x, 10, seek_w, 8 };
    seek_bar_rect = seek;
    draw_rounded_rect(renderer, seek, 4, THEME.border);
    if (track_length > 0) {
        double prog = std::min(1.0, current_track_position / track_length);
        draw_rounded_rect(renderer, {seek_x, 10, (int)(seek_w * prog), 8}, 4, THEME.sidebar_accent);
    }
    g_fonts.render(renderer,
                   format_time(current_track_position) + " / " + format_time(track_length),
                   seek_x + seek_w + 5, 6, THEME.text_dim, 10, false);

    int vol_x = w - 130, vol_w = 100, yc = 14;
    SDL_Rect vol = { vol_x, yc - 4, vol_w, 8 };
    draw_rounded_rect(renderer, vol, 4, THEME.border);
    if (!is_muted)
        draw_rounded_rect(renderer, {vol_x, yc - 4, (int)(vol_w * volume), 8}, 4, THEME.sidebar_accent);

    int br = 10, bsx = vol_x - 150;
    const char* pic = is_paused ? ">" : "||";
    const char* keys[] = {"prev", "play", "next"};
    const char* labs[] = {"<<", pic, ">>"};
    int xs[] = {bsx, bsx + 40, bsx + 80};
    ctrl_rects.clear();
    for (int i = 0; i < 3; ++i) {
        SDL_Rect r = { xs[i] - br, yc - br, br * 2, br * 2 };
        ctrl_rects[keys[i]] = r;
        bool hov = (mx >= r.x && mx < r.x + r.w && my >= r.y && my < r.y + r.h);
        if (hov) draw_filled_circle(renderer, xs[i], yc, br + 5, THEME.glow);
        for (int k = 0; k < br; ++k) {
            float tt = (float)k / br;
            SDL_Color c = {
                (Uint8)(THEME.button_gradient_start.r + (THEME.button_gradient_end.r - THEME.button_gradient_start.r)*tt),
                (Uint8)(THEME.button_gradient_start.g + (THEME.button_gradient_end.g - THEME.button_gradient_start.g)*tt),
                (Uint8)(THEME.button_gradient_start.b + (THEME.button_gradient_end.b - THEME.button_gradient_start.b)*tt),
                255
            };
            draw_filled_circle(renderer, xs[i], yc, br - k, c);
        }
        draw_circle_ring(renderer, xs[i], yc, br, 1, hov ? THEME.purple_dark : THEME.blurple);
        SDL_Color lc = hov ? THEME.accent : THEME.text;
        int lw, lh; g_fonts.measure(labs[i], 14, true, lw, lh);
        g_fonts.render(renderer, labs[i], xs[i] - lw/2, yc - lh/2, lc, 14, true);
    }
    ctrl_rects["vol"] = vol;
}

void App::draw_artist_sidebar(SDL_Rect rc) {
    draw_fill_rect(renderer, rc, THEME.sidebar);
    draw_fill_rect(renderer, {rc.x, rc.y, rc.w, 22}, THEME.header_bg);
    draw_text("Artist / Album", rc.x + 5, rc.y + 3, THEME.sidebar_accent, true);
    if (sidebar_sparkle) {
        sidebar_sparkle->x = (float)rc.x;
        sidebar_sparkle->y = (float)(rc.y + 25);
        sidebar_sparkle->width  = (float)rc.w;
        sidebar_sparkle->height = (float)(rc.h - 25);
    }
    int row_h = 18, content_h = rc.h - 25;
    max_visible_artists = content_h / row_h;
    int max_scroll = std::max(0, (int)library.artists.size() - max_visible_artists);
    artist_scroll_offset = std::clamp(artist_scroll_offset, 0, max_scroll);

    for (int i = 0; i < max_visible_artists; ++i) {
        int idx = i + artist_scroll_offset;
        if (idx >= (int)library.artists.size()) break;
        int ry = rc.y + 25 + i * row_h;
        bool selected = (idx == selected_artist_idx);
        SDL_Color col = selected ? THEME.accent : THEME.text;

        auto& artist = library.artists[idx];

        int64_t total_size = 0;
        for (auto& t : artist.tracks) total_size += t.size;

        char meta[64];
        std::snprintf(meta, sizeof(meta), "%d  -  %s",
                      (int)artist.tracks.size(),
                      format_size(total_size).c_str());

        int meta_w = 0, meta_h = 0;
        g_fonts.measure(meta, 11, false, meta_w, meta_h);
        int meta_x = rc.x + rc.w - meta_w - 10;

        int name_x = rc.x + 10;
        int name_max = meta_x - name_x - 6;
        if (name_max < 40) name_max = 40;

        draw_text(artist.name, name_x, ry, col, false, name_max);

        SDL_Color meta_col = selected ? THEME.accent_light : THEME.text_dim;
        g_fonts.render(renderer, meta, meta_x, ry + 1, meta_col, 11, false);
    }

    if ((int)library.artists.size() > max_visible_artists) {
        double pct = artist_scroll_offset /
                     (double)std::max(1, (int)library.artists.size() - max_visible_artists);
        int sb_h = std::max(20, (int)(max_visible_artists * row_h *
                             ((double)max_visible_artists / library.artists.size())));
        int sb_y = rc.y + 25 + (int)((content_h - sb_h) * pct);
        draw_fill_rect(renderer, {rc.x + rc.w - 4, rc.y + 25, 3, content_h}, THEME.border);
        draw_fill_rect(renderer, {rc.x + rc.w - 4, sb_y, 3, sb_h}, THEME.sidebar_accent);
    }
    if (sidebar_sparkle) sidebar_sparkle->draw(renderer);
}

void App::draw_main_file_list(SDL_Rect rc) {
    SDL_Rect ar = rc;
    if (show_search) { ar.y += 40; ar.h -= 40; }
    draw_fill_rect(renderer, ar, THEME.list_bg);
    draw_fill_rect(renderer, {ar.x, ar.y, ar.w, 22}, THEME.header_bg);

    const int prefix_x = ar.x + 5;
    const int start_x  = ar.x + 40;
    auto col_x = compute_col_x(list_columns, start_x);

    int mx, my; SDL_GetMouseState(&mx, &my);
    bool header_hover = (my >= ar.y && my < ar.y + 22);
    int hover_border = -1;
    if (header_hover) {
        for (size_t i = 0; i < list_columns.size(); ++i) {
            if (!list_columns[i].visible) continue;
            int right = col_x[i] + list_columns[i].width;
            if (std::abs(mx - right) <= 4) { hover_border = (int)i; break; }
        }
    }
    for (size_t i = 0; i < list_columns.size(); ++i) {
        if (!list_columns[i].visible) continue;
        int cx = col_x[i];
        int cw = list_columns[i].width;
        SDL_Color c = THEME.text_dim;
        if (sort_column == list_columns[i].id) c = THEME.accent;
        else if (header_hover && mx >= cx && mx < cx + cw) c = THEME.search_accent;
        std::string lbl = list_columns[i].label;
        if (sort_column == list_columns[i].id) lbl += sort_reverse ? " v" : " ^";
        draw_text(lbl, cx + 4, ar.y + 3, c, true, cw - 8);
        if (hover_border == (int)i || column_drag_idx == (int)i) {
            draw_fill_rect(renderer, {cx + cw - 1, ar.y + 1, 2, 20}, THEME.accent);
        }
    }

    auto& files = get_current_files();
    int vs = scroll_offset;
    int ve = std::min((int)files.size(), vs + (ar.h - 47) / 18);
    for (int i = vs; i < ve; ++i) {
        int ry = ar.y + 25 + (i - vs) * 18;
        Track& f = files[i];
        if (!f.is_youtube()) {
            bool need_dur = f.raw_duration <= 0 || f.duration_str.empty() ||
                            f.duration_str == "??:??";
            if (f.title.empty() || need_dur)
                f = library.lazy_load_metadata(f);
        }
        bool active = (f.path == current_track) ||
                      (f.is_youtube() && f.url == current_track);
        bool queued = false;
        for (auto& q : play_queue) if (q.path == f.path) { queued = true; break; }
        SDL_Color col = active ? THEME.nowplaying
                      : (queued ? THEME.search_accent : THEME.text);
        std::string prefix;
        if (f.is_youtube()) {
            prefix = active ? ">" : (queued ? "Q" : "YT");
        } else {
            char pb[8]; std::snprintf(pb, sizeof(pb), "%02d", i + 1);
            prefix = active ? ">" : (queued ? "Q" : pb);
        }
        draw_text(prefix, prefix_x, ry, col);
        for (size_t c = 0; c < list_columns.size(); ++c) {
            if (!list_columns[c].visible) continue;
            std::string val = column_value(f, list_columns[c].id);
            draw_text(val, col_x[c] + 4, ry, col, false, list_columns[c].width - 8);
        }
    }

    draw_fill_rect(renderer, {ar.x, ar.y + ar.h - 22, ar.w, 22}, THEME.header_bg);
    std::string footer = "Total Items: " + std::to_string(files.size());
    if (!play_queue.empty()) footer += " [Q:" + std::to_string(play_queue.size()) + "]";
    footer += "  -  right-click a column header to add/remove columns";
    draw_text(footer, ar.x + 10, ar.y + ar.h - 18, THEME.text_dim);
}

void App::draw_recommendations_panel(SDL_Rect rc) {
    if (!show_recommendations) return;
    draw_fill_rect(renderer, rc, THEME.sidebar);
    draw_outline_rect(renderer, rc, THEME.border, 1);
    draw_text("Up Next", rc.x + 5, rc.y + 3, THEME.sidebar_accent, true);
    int mx, my;
    SDL_GetMouseState(&mx, &my);
    SDL_Rect auto_btn = { rc.x + 68, rc.y + 2, 68, 20 };
    autoplay_button_rect = auto_btn;
    bool auto_hover = (mx >= auto_btn.x && mx < auto_btn.x + auto_btn.w &&
                       my >= auto_btn.y && my < auto_btn.y + auto_btn.h);
    draw_fill_rect(renderer, auto_btn, auto_hover ? THEME.menu_hover : THEME.header_bg);
    draw_outline_rect(renderer, auto_btn,
                      autoplay ? THEME.accent_green : THEME.border, 1);
    g_fonts.render(renderer, autoplay ? "Auto On" : "Auto Off",
                   auto_btn.x + 5, auto_btn.y + 3,
                   autoplay ? THEME.accent_green : THEME.text_dim, 11, false);

    SDL_Rect refresh = {rc.x + rc.w - 25, rc.y + 2, 20, 20};
    refresh_button_rect = refresh;
    bool active = !current_video_id.empty() && recommendations_loaded;
    bool hov = (mx >= refresh.x && mx < refresh.x + refresh.w &&
                my >= refresh.y && my < refresh.y + refresh.h) && active;
    SDL_Color col = active ? (hov ? THEME.accent : THEME.text) : THEME.text_dim;
    draw_fill_rect(renderer, refresh, hov ? THEME.purple_dark : THEME.sidebar);
    g_fonts.render(renderer, "[O]", refresh.x + 2, refresh.y - 1, col, 14, true);
    if (hov && active) draw_outline_rect(renderer, refresh, THEME.accent, 1);

    int y = rc.y + 25;
    if (!recommendations_loaded) { draw_text("Loading...", rc.x + 10, y + 2, THEME.text_dim); return; }
    if (recommended_videos.empty()) { draw_text("No recommendations found", rc.x + 10, y + 2, THEME.text_dim); return; }
    for (size_t i = 0; i < recommended_videos.size(); ++i) {
        if (y > rc.y + rc.h - 20) break;
        SDL_Rect item = {rc.x + 2, y, rc.w - 4, 20};
        if (mx >= item.x && mx < item.x + item.w && my >= item.y && my < item.y + item.h)
            draw_fill_rect(renderer, item, THEME.menu_hover);
        std::string t = recommended_videos[i].title;
        if (t.size() > 25) t = t.substr(0, 25) + "...";
        draw_text(std::to_string(i + 1) + ". " + t, rc.x + 5, y + 2,
                  THEME.text, false, rc.w - 10);
        y += 22;
    }
}

void App::draw_context_menu() {
    if (!show_context_menu || !has_context_track) return;
    int mw = 200, mh = (int)context_menu_options.size() * 30 + 10;
    int x = context_menu_pos.first, y = context_menu_pos.second;
    if (x + mw > win_w) x = win_w - mw;
    if (y + mh > win_h) y = win_h - mh;
    draw_fill_rect(renderer, {x, y, mw, mh}, THEME.menu_bg);
    draw_outline_rect(renderer, {x, y, mw, mh}, THEME.accent, 1);
    int mx, my; SDL_GetMouseState(&mx, &my);
    for (size_t i = 0; i < context_menu_options.size(); ++i) {
        SDL_Rect opt = {x + 5, y + 5 + (int)i * 30, mw - 10, 25};
        if (mx >= opt.x && mx < opt.x + opt.w && my >= opt.y && my < opt.y + opt.h)
            draw_fill_rect(renderer, opt, THEME.menu_hover);
        draw_text(context_menu_options[i].first, x + 10, y + 10 + (int)i * 30, THEME.text);
    }
}
void App::draw_lyrics_context_menu() {
    if (!show_lyrics_context_menu) return;
    int mw = 200, mh = (int)lyrics_context_menu_options.size() * 30 + 10;
    int x = lyrics_context_menu_pos.first, y = lyrics_context_menu_pos.second;
    if (x + mw > win_w) x = win_w - mw;
    if (y + mh > win_h) y = win_h - mh;
    draw_fill_rect(renderer, {x, y, mw, mh}, THEME.menu_bg);
    draw_outline_rect(renderer, {x, y, mw, mh}, THEME.accent, 1);
    int mx, my; SDL_GetMouseState(&mx, &my);
    for (size_t i = 0; i < lyrics_context_menu_options.size(); ++i) {
        SDL_Rect opt = {x + 5, y + 5 + (int)i * 30, mw - 10, 25};
        if (mx >= opt.x && mx < opt.x + opt.w && my >= opt.y && my < opt.y + opt.h)
            draw_fill_rect(renderer, opt, THEME.menu_hover);
        draw_text(lyrics_context_menu_options[i].first,
                  x + 10, y + 10 + (int)i * 30, THEME.text);
    }
}

void App::draw_column_menu() {
    if (!show_column_menu) return;
    int mw = 220;
    int mh = (int)list_columns.size() * 26 + 12;
    int x = column_menu_pos.first, y = column_menu_pos.second;
    if (x + mw > win_w) x = win_w - mw;
    if (y + mh > win_h) y = win_h - mh;
    draw_fill_rect(renderer, {x, y, mw, mh}, THEME.menu_bg);
    draw_outline_rect(renderer, {x, y, mw, mh}, THEME.accent, 1);
    int mx, my; SDL_GetMouseState(&mx, &my);
    for (size_t i = 0; i < list_columns.size(); ++i) {
        SDL_Rect row = {x + 4, y + 6 + (int)i * 26, mw - 8, 22};
        if (mx >= row.x && mx < row.x + row.w && my >= row.y && my < row.y + row.h)
            draw_fill_rect(renderer, row, THEME.menu_hover);
        std::string mark = list_columns[i].visible ? "[X] " : "[  ] ";
        draw_text(mark + list_columns[i].label, row.x + 6, row.y + 4, THEME.text);
    }
}

void App::invalidate_current_files() {
    current_files_cache_valid_ = false;
    current_files_cache_ptr_   = nullptr;
}

std::vector<Track>& App::get_current_files() {
    if (current_files_cache_valid_ && current_files_cache_ptr_) {
        return *current_files_cache_ptr_;
    }
    current_files_cache_.clear();
    current_files_cache_ptr_ = nullptr;

    if (!search_results_cache.empty() && !return_to_library) {
        current_files_cache_       = search_results_cache;
        current_files_cache_ptr_   = &current_files_cache_;
        current_files_cache_valid_ = true;
        return *current_files_cache_ptr_;
    }
    if (show_search) {
        auto it = search_cache.find(search_query);
        if (it != search_cache.end()) {
            current_files_cache_       = it->second;
            current_files_cache_ptr_   = &current_files_cache_;
            current_files_cache_valid_ = true;
            return *current_files_cache_ptr_;
        }
    }
    if (!library.artists.empty() &&
        selected_artist_idx >= 0 &&
        selected_artist_idx < (int)library.artists.size()) {
        auto& v = library.artists[selected_artist_idx].tracks;
        if (!sort_column.empty() && !v.empty())
            sort_files_inplace(v, sort_column, sort_reverse);
        current_files_cache_ptr_   = &v;
        current_files_cache_valid_ = true;
        return *current_files_cache_ptr_;
    }
    current_files_cache_ptr_   = &current_files_cache_;
    current_files_cache_valid_ = true;
    return current_files_cache_;
}

void App::sort_files_inplace(std::vector<Track>& v,
                             const std::string& col, bool rev) {
    if (v.empty()) return;

    bool need_meta = (col == "name" || col == "artist" ||
                      col == "album" || col == "track" ||
                      col == "duration");
    if (need_meta) {
        for (auto& t : v) {
            if (t.is_youtube()) continue;
            bool need_dur = t.raw_duration <= 0 || t.duration_str.empty() ||
                            t.duration_str == "??:??";
            if (t.title.empty() || need_dur)
                t = library.lazy_load_metadata(t);
        }
    }

    struct K {
        std::string album;
        std::string artist;
        std::string title;
        std::string path;
        int         track = 9999;
        double      dur   = 0;
        int64_t     sz    = 0;
        int         idx   = 0;
    };
    std::vector<K> keys;
    keys.reserve(v.size());
    for (size_t i = 0; i < v.size(); ++i) {
        Track& t = v[i];
        K k;
        k.idx   = (int)i;
        k.album = to_lower(!t.album.empty() ? t.album : "~");
        k.artist= to_lower(!t.artist.empty() ? t.artist : "~");
        k.title = to_lower(!t.title.empty() ? t.title : t.name);
        k.path  = to_lower(t.path);
        k.track = t.track_number > 0 ? t.track_number : 9999;
        k.dur   = t.raw_duration;
        k.sz    = t.size;
        keys.push_back(std::move(k));
    }

    auto less = [&](const K& x, const K& y) {
        if (col == "name") {
            if (x.title != y.title) return x.title < y.title;
            return x.path < y.path;
        }
        if (col == "artist") {
            if (x.artist != y.artist) return x.artist < y.artist;
            if (x.album  != y.album)  return x.album  < y.album;
            if (x.track  != y.track)  return x.track  < y.track;
            if (x.title  != y.title)  return x.title  < y.title;
            return x.path < y.path;
        }
        if (col == "album" || col == "track") {
            if (x.album != y.album) return x.album < y.album;
            if (x.track != y.track) return x.track < y.track;
            if (x.title != y.title) return x.title < y.title;
            return x.path < y.path;
        }
        if (col == "duration") {
            if (x.dur != y.dur) return x.dur < y.dur;
            return x.title < y.title;
        }
        if (col == "size") {
            if (x.sz != y.sz) return x.sz < y.sz;
            return x.title < y.title;
        }
        if (col == "path") {
            return x.path < y.path;
        }
        return false;
    };

    std::stable_sort(keys.begin(), keys.end(), less);
    if (rev) std::reverse(keys.begin(), keys.end());

    std::vector<Track> out;
    out.reserve(v.size());
    for (auto& k : keys) out.push_back(std::move(v[k.idx]));
    v.swap(out);
}

void App::play_file(Track f, int index, bool fetch_recs) {
    if (lyrics) lyrics->flush_now();
    video.stop();
    audio_pause_for_video_ = false;
    audio_pause_started_ = 0.0;
    current_extracted_audio_.clear();

    if (f.is_youtube()) {
        stop_playback();
        current_video_id = f.id;
        current_track_title = f.title.empty() ? "YouTube" : f.title;
        current_track_uploader = f.uploader;
        youtube.play(f.url, f.raw_duration, current_track_title, current_track_uploader);
        current_track = f.url;
        current_track_type = "youtube";
        is_paused = false;
        track_length = f.raw_duration;
        current_track_position = 0;
        current_track_index = index;
        youtube.track_ended.store(false);
        update_discord_for_youtube(current_track_title, current_track_uploader);
        if (fetch_recs && autoplay && !f.id.empty()) {
            start_recommendations_fetch(f.id);
        }
        current_album_art = nullptr;
        if (!f.id.empty()) {
            auto it = youtube_thumb_cache.find(f.id);
            if (it != youtube_thumb_cache.end()) {
                current_album_art = it->second;
            } else {
                fetch_youtube_thumb_async(f.id, f.thumbnail);
            }
        }
        needs_redraw = true;
        return;
    }

    try {
        std::string path = f.path;
        bool is_vid = path_is_video(path);

        for (auto it = play_queue.begin(); it != play_queue.end(); ++it) {
            if (it->path == f.path) {
                if (current_queue_index >= (int)(it - play_queue.begin()))
                    current_queue_index = std::max(-1, current_queue_index - 1);
                play_queue.erase(it);
                break;
            }
        }
        if (f.title.empty()) f = library.lazy_load_metadata(f);

        bool audio_loaded = false;
        if (path.find("::") != std::string::npos) {
            std::string zp = path.substr(0, path.find("::"));
            std::string inner = path.substr(path.find("::") + 2);
            int err = 0;
            zip_t* z = zip_open(zp.c_str(), ZIP_RDONLY, &err);
            if (z) {
                zip_stat_t st;
                zip_stat(z, inner.c_str(), 0, &st);
                std::vector<uint8_t> buf(st.size);
                zip_file_t* zf = zip_fopen(z, inner.c_str(), 0);
                if (zf) { zip_fread(zf, buf.data(), st.size); zip_fclose(zf); }
                zip_close(z);
                audio_loaded = audio.load_memory(buf);
            }
        } else if (!is_vid) {
            audio_loaded = audio.load_file(path);
        }
        if (audio_loaded && !is_vid) {
            audio.set_volume(is_muted ? 0.0f : volume);
            audio.play(0.0);
        }

        bool video_started = false;
        bool video_audio_ready = false;
        if (is_vid) {
            std::string ffmpeg = find_ffmpeg_path();

            audio.stop();
            audio.unload();

            uint64_t h = fnv1a_hash(path);
            char namebuf[80];
            std::snprintf(namebuf, sizeof(namebuf),
                          "melroms_video_audio_%016llx.mp3",
                          (unsigned long long)h);
            fs::path tmp_mp3 = fs::temp_directory_path() / namebuf;
            std::string tmp_path = tmp_mp3.string();

            bool audio_ready = false;
            if (VideoPlayer::extract_audio(ffmpeg, path, tmp_path)) {
                if (audio.load_file(tmp_path)) {
                    audio_ready = true;
                    current_extracted_audio_ = tmp_path;
                }
            }
            if (!audio_ready) {
                if (audio.load_file(path)) audio_ready = true;
            }
            video_audio_ready = audio_ready;
            if (audio_ready) {
                audio.set_volume(is_muted ? 0.0f : volume);
                audio_pause_for_video_ = true;
                audio_pause_started_ = now_seconds();
            }

            video_started = video.start(ffmpeg, path, 350, 350, 30, 0.0,
                        [this]() -> double {
                            return audio.is_playing() ? audio.get_position() : -1.0;
                        });

            if (video_started && !audio_ready) video.begin_streaming();
            if (audio_ready && !video_started) {
                audio.play(0.0);
                audio_start_time = now_seconds();
                audio_paused_pos = 0;
                audio_pause_for_video_ = false;
                audio_pause_started_ = 0.0;
            }
        }

        audio_start_time = now_seconds();
        audio_paused_pos = 0;
        current_track_position = 0;
        current_track = path;
        current_track_index = index;
        current_track_type = "audio";
        is_paused = false;
        track_length = audio.get_duration();
        if (track_length <= 0) track_length = f.raw_duration;
        if (track_length <= 0) track_length = is_vid ? 300 : 180;
        last_rpc_lyric.clear();
        if (lyrics) lyrics->load_current_lyrics();
        current_album_art = nullptr;
        update_discord(&f, -1);
        if (show_search || !search_results_cache.empty()) {
            show_search = false;
            search_query.clear();
            pending_search.clear();
            search_results_cache.clear();
            return_to_library = true;
            for (size_t i = 0; i < library.artists.size(); ++i)
                for (size_t j = 0; j < library.artists[i].tracks.size(); ++j)
                    if (library.artists[i].tracks[j].path == path) {
                        selected_artist_idx = (int)i;
                        current_track_index = (int)j;
                        invalidate_current_files();
                        find_and_scroll_to_track(path);
                        goto done;
                    }
        }
        done:
        audio_was_playing_ = audio.is_playing() || video.is_running();
        if (is_vid && !video_started && !video_audio_ready)
            show_download_error("Unable to start video playback. Check the video file and FFmpeg.");
        needs_redraw = true;
    } catch (const std::exception& e) {
        std::cerr << "Playback error: " << e.what() << "\n";
        track_length = 180;
        play_next_track();
    }
}

void App::play_next_track() {
    if (autoplay && current_track_type == "youtube" && !recommended_videos.empty()) {
        Track rec = recommended_videos.front();
        recommended_videos.erase(recommended_videos.begin());
        play_file(rec, -1, false);
        return;
    }
    if (!play_queue.empty() && current_queue_index < (int)play_queue.size() - 1) {
        current_queue_index++;
        play_file(play_queue[current_queue_index], -2, false);
        return;
    }
    if (!play_queue.empty() && current_queue_index == (int)play_queue.size() - 1) {
        play_queue.clear();
        current_queue_index = -1;
    }
    auto& files = get_current_files();
    if (files.empty()) return;
    int here = -1;
    for (size_t i = 0; i < files.size(); ++i) {
        if (files[i].path == current_track) { here = (int)i; break; }
    }
    int next = (here >= 0) ? (here + 1) % files.size() : 0;
    play_file(files[next], next, false);
}
void App::play_previous_track() {
    auto& files = get_current_files();
    if (files.empty()) return;
    int here = -1;
    for (size_t i = 0; i < files.size(); ++i) {
        if (files[i].path == current_track) { here = (int)i; break; }
    }
    int prev = (here >= 0)
             ? (here - 1 + files.size()) % files.size()
             : (int)files.size() - 1;
    play_file(files[prev], prev, false);
}
void App::stop_playback() {
    youtube.stop();
    youtube.track_ended.store(false);
    audio.stop();
    audio.unload();
    video.stop();
    audio_pause_for_video_ = false;
    audio_pause_started_ = 0.0;
    current_track.clear();
    is_paused = false;
    current_track_position = 0;
    current_album_art = nullptr;
    current_extracted_audio_.clear();
    last_rpc_lyric.clear();
    current_video_id.clear();
    audio_was_playing_ = false;
    if (discord && discord->is_connected()) {
        discord->set_lyric_line("");
        discord->set_idle();
    }
}

void App::set_track_position(double seconds) {
    if (current_track_type == "youtube") {
        youtube.set_position(seconds);
        current_track_position = seconds;
        update_discord_for_youtube();
        return;
    }
    is_skipping = true;
    last_seek_time = now_seconds();
    current_track_position = seconds;
    audio_pause_for_video_ = false;
    try {
        if (seconds < 0) seconds = 0;
        if (seconds > track_length) seconds = track_length;
        Track* fp = nullptr;
        auto& files = get_current_files();
        for (size_t i = 0; i < files.size(); ++i) {
            if (files[i].path == current_track) {
                fp = &files[i];
                current_track_index = (int)i;
                break;
            }
        }
        if (!fp) {
            for (auto& a : library.artists) {
                for (size_t j = 0; j < a.tracks.size(); ++j) {
                    if (a.tracks[j].path == current_track) {
                        fp = &a.tracks[j];
                        break;
                    }
                }
                if (fp) break;
            }
        }
        if (fp) {
            std::string path = fp->path;
            bool is_vid = path_is_video(path);

            std::string audio_src = path;
            if (is_vid && !current_extracted_audio_.empty() &&
                fs::exists(current_extracted_audio_)) {
                audio_src = current_extracted_audio_;
            }

            audio.stop();
            audio.unload();
            if (audio_src.find("::") != std::string::npos) {
                std::string zp = audio_src.substr(0, audio_src.find("::"));
                std::string inner = audio_src.substr(audio_src.find("::") + 2);
                int err = 0;
                zip_t* z = zip_open(zp.c_str(), ZIP_RDONLY, &err);
                if (z) {
                    zip_stat_t st;
                    zip_stat(z, inner.c_str(), 0, &st);
                    std::vector<uint8_t> buf(st.size);
                    zip_file_t* zf = zip_fopen(z, inner.c_str(), 0);
                    if (zf) { zip_fread(zf, buf.data(), st.size); zip_fclose(zf); }
                    zip_close(z);
                    audio.load_memory(buf);
                }
            } else {
                audio.load_file(audio_src);
            }
            audio.set_volume(is_muted ? 0.0f : volume);
            audio.play(seconds);
            audio_start_time = now_seconds() - seconds;
            audio_paused_pos = 0;
            current_track_position = seconds;
            last_rpc_lyric.clear();
            update_discord(fp, seconds);

            if (is_vid) {
                std::string ffmpeg = find_ffmpeg_path();
                video.stop();
                video.start(ffmpeg, path, 350, 350, 30, seconds,
                            [this]() -> double {
                                return audio.is_playing() ? audio.get_position() : -1.0;
                            });
                video.begin_streaming();
            }
        }
    } catch (...) {}
    audio_was_playing_ = false;
    needs_redraw = true;
}
void App::skip_seconds(double seconds) {
    double np = current_track_position + seconds;
    if (track_length > 0) np = std::clamp(np, 0.0, track_length);
    else                  np = std::max(0.0, np);
    set_track_position(np);
    if (click_sound) Mix_PlayChannel(-1, click_sound, 0);
    int mx, my; SDL_GetMouseState(&mx, &my);
    spawn_click_effect(mx, my, THEME.sidebar_accent);
    needs_redraw = true;
}

void App::toggle_play_pause() {
    if (current_track_type == "youtube") {
        if (youtube.is_playing() || is_paused) {
            if (is_paused) { youtube.resume(); is_paused = false; }
            else           { youtube.pause();  is_paused = true; }
            update_discord_for_youtube();
        }
    } else if (current_track_type == "audio") {
        if (audio.is_playing() || is_paused) {
            if (is_paused) {
                audio.resume();
                is_paused = false;
                audio_start_time = now_seconds() - audio_paused_pos;
            } else {
                audio_paused_pos = current_track_position;
                audio.pause();
                is_paused = true;
            }
            auto& files = get_current_files();
            for (size_t i = 0; i < files.size(); ++i) {
                if (files[i].path == current_track) {
                    current_track_index = (int)i;
                    update_discord(&files[i], current_track_position);
                    break;
                }
            }
        }
        if (video.is_running()) video.set_paused(is_paused);
    }
    if (click_sound) Mix_PlayChannel(-1, click_sound, 0);
    needs_redraw = true;
}

void App::add_to_queue(const Track& t) { play_queue.push_back(t); }
void App::play_next_in_queue() { play_queue.insert(play_queue.begin(), context_menu_track); }

void App::toggle_search() {
    show_search = !show_search;
    if (show_search) {
        SDL_StartTextInput();
    }
    if (!show_search) {
        if (!search_results_cache.empty() && !return_to_library) {
            show_search = true;
            search_query = pending_search.empty() ? search_query : pending_search;
            SDL_StartTextInput();
        } else {
            search_query.clear();
            search_cache.clear();
            pending_search.clear();
            search_results_cache.clear();
            return_to_library = false;
            scroll_offset = 0;
        }
    } else {
        return_to_library = false;
        if (!search_results_cache.empty())
            find_and_scroll_to_track(current_track);
    }
    invalidate_current_files();
    needs_redraw = true;
}

void App::download_and_queue(Track t) {
    if (playlist_dl) playlist_dl->queue_track(t);
    if (click_sound) Mix_PlayChannel(-1, click_sound, 0);
}
void App::load_more_youtube_results() {
    if (search_query.empty()) return;
    if (url_is_youtube(search_query)) return;

    int current = 25;
    auto it = yt_result_limits_.find(search_query);
    if (it != yt_result_limits_.end()) current = it->second;
    int new_limit = current + 25;
    yt_result_limits_[search_query] = new_limit;

    uint64_t gen = ++yt_search_gen_;
    std::string q = search_query;
    std::thread([this, q, gen, new_limit]() {
        auto yt = search_youtube(q, new_limit);
        if (yt_search_gen_.load() != gen) return;
        std::lock_guard<std::mutex> lk(yt_search_mutex_);
        yt_search_new_results_ = std::move(yt);
        yt_search_query_ = q;
    }).detach();

    needs_redraw = true;
}
void App::perform_search() {
    if (search_query.size() < 2) {
        search_cache[search_query] = {};
        search_results_cache.clear();
        invalidate_current_files();
        needs_redraw = true;
        return;
    }
    auto c = search_cache.find(search_query);
    if (c != search_cache.end()) {
        search_results_cache = c->second;
        invalidate_current_files();
        needs_redraw = true;
        return;
    }
    if (url_is_youtube(search_query)) {
        auto yt = search_youtube(search_query, 50);
        search_results_cache = yt;
        search_cache[search_query] = yt;
        scroll_offset = 0;
        return_to_library = false;
        invalidate_current_files();
        needs_redraw = true;
        return;
    }
    auto local = library.search(search_query);
    search_cache[search_query] = local;
    search_results_cache = local;
    scroll_offset = 0;
    return_to_library = false;
    invalidate_current_files();
    needs_redraw = true;

    uint64_t gen = ++yt_search_gen_;
    std::string q = search_query;
    yt_result_limits_[q] = 25;
    std::thread([this, q, gen]() {
        auto yt = search_youtube(q, 25);
        if (yt_search_gen_.load() != gen) return;
        std::lock_guard<std::mutex> lk(yt_search_mutex_);
        yt_search_new_results_ = std::move(yt);
        yt_search_query_ = q;
    }).detach();
}

void App::handle_search_input(const SDL_Event& e) {
    if (e.type == SDL_TEXTINPUT) {
        search_query += e.text.text;
        pending_search = search_query;
        last_search_time = now_seconds();
        needs_redraw = true;
        return;
    }
    if (e.type != SDL_KEYDOWN) return;
    SDL_Keycode k = e.key.keysym.sym;
    if (k == SDLK_BACKSPACE) {
        if (!search_query.empty()) search_query.pop_back();
        pending_search = search_query;
        last_search_time = now_seconds();
    } else if (k == SDLK_RETURN) {
        pending_search.clear();
        perform_search();
    }
    scroll_offset = 0;
    needs_redraw = true;
}

void App::check_pending_search() {
    if (pending_search.empty()) return;
    if (now_seconds() - last_search_time > search_delay) {
        search_query = pending_search;
        perform_search();
        pending_search.clear();
    }
}

void App::paste_from_clipboard() {
    std::string t = FileDialog::clipboard_text();
    if (!t.empty()) {
        search_query += t;
        pending_search = search_query;
        last_search_time = now_seconds();
        needs_redraw = true;
    }
}

void App::clear_search() {
    search_query.clear();
    pending_search.clear();
    search_results_cache.clear();
    search_cache.erase(search_query);
    invalidate_current_files();
    needs_redraw = true;
}

void App::fetch_recommendations(const std::string& video_id,
                                const std::string& uploader,
                                const std::string& title) {
    std::vector<Track> recs;
    if (!video_id.empty()) {
        std::string mix = "https://www.youtube.com/watch?v=" + video_id + "&list=RD" + video_id;
        auto r = search_youtube(mix, 20);
        for (auto& t : r) if (t.id != video_id) recs.push_back(t);
    }
    if (recs.empty() && (!uploader.empty() || !title.empty())) {
        std::string q = (uploader.empty() ? "" : uploader + " ") + title + " music";
        auto r = search_youtube(q, 20);
        for (auto& t : r) if (t.id != video_id) recs.push_back(t);
    }
    if (recs.size() > 20) recs.resize(20);
    {
        std::lock_guard<std::mutex> lk(recommendations_mutex_);
        recommendations_pending_for_ = video_id;
        recommendations_pending_ = std::move(recs);
        recommendations_pending_loaded_ = true;
    }
    recommendations_pending_ready_.store(true);
}

void App::start_recommendations_fetch(const std::string& video_id) {
    if (recommendations_worker_.joinable()) {
        if (!recommendations_worker_done_.load()) return;
        recommendations_worker_.join();
    }
    recommendations_loaded = false;
    recommendations_pending_ready_.store(false);
    recommendations_worker_done_.store(false);
    std::string uploader = current_track_uploader;
    std::string title = current_track_title;
    recommendations_worker_ = std::thread([this, video_id, uploader, title]() {
        fetch_recommendations(video_id, uploader, title);
        recommendations_worker_done_.store(true);
    });
}

void App::toggle_recommendations() {
    show_recommendations = !show_recommendations;
    recommendations_width = show_recommendations ? 350 : 0;
    if (!show_recommendations) autoplay_button_rect = {};
    else if (!current_video_id.empty() &&
             (!recommendations_loaded || recommended_videos.empty()))
        start_recommendations_fetch(current_video_id);
    needs_redraw = true;
}

void App::toggle_autoplay() {
    autoplay = !autoplay;
    if (autoplay && current_track_type == "youtube" && !current_video_id.empty() &&
        (!recommendations_loaded || recommended_videos.empty())) {
        start_recommendations_fetch(current_video_id);
    }
}

void App::select_cookies() {
    std::string path = FileDialog::open_file(
        "Select cookies.txt exported from your browser",
        "Cookies\0*.txt\0All Files\0*.*\0");
    if (path.empty()) return;
    if (!fs::exists(path)) {
        FileDialog::message_box("Invalid file", "That file doesn't exist.");
        return;
    }
    prefs.cookies_path = path;
    prefs.save_config();
    youtube.set_cookies_path(path);
    std::cout << "[YT] cookies set to: " << path << "\n";
    FileDialog::message_box("Cookies file set",
        "YouTube authentication will now use:\n\n" + path);
}

void App::fetch_youtube_thumb_async(const std::string& video_id,
                                    const std::string& thumb_url) {
    if (video_id.empty()) return;
    {
        std::lock_guard<std::mutex> lk(youtube_thumb_mutex_);
        if (youtube_thumb_cache.count(video_id)) return;
        if (youtube_thumb_pending_.count(video_id)) return;
    }
    std::string effective_url = thumb_url;
    if (effective_url.empty())
        effective_url = "https://i.ytimg.com/vi/" + video_id + "/hqdefault.jpg";

    std::thread([this, video_id, effective_url]() {
        std::vector<uint8_t> b;
        if (!HttpClient::get_bytes(effective_url, b) || b.empty()) return;
        std::lock_guard<std::mutex> lk(youtube_thumb_mutex_);
        youtube_thumb_pending_[video_id] = std::move(b);
    }).detach();
}

SDL_Texture* App::get_youtube_thumb(const std::string& video_id,
                                    const std::string& thumb_url) {
    (void)thumb_url;
    if (video_id.empty()) return nullptr;
    auto it = youtube_thumb_cache.find(video_id);
    if (it != youtube_thumb_cache.end()) return it->second;
    return nullptr;
}

void App::update_discord(Track* f, double pos) {
    if (!discord || !discord->is_connected()) return;
    if (!f && current_track.empty()) return;
    Track temp;
    if (!f) {
        auto& files = get_current_files();
        for (auto& x : files)
            if (x.path == current_track || x.url == current_track) {
                temp = x; f = &temp; break;
            }
    }
    if (!f) return;
    if (!f->is_youtube() && f->title.empty()) *f = library.lazy_load_metadata(*f);
    if (pos < 0) pos = current_track_position;
    std::string title  = !f->title.empty() ? f->title : f->name;
    std::string artist = !f->artist.empty() ? f->artist : f->uploader;
    artist = resolve_artist(artist, f->uploader, f->path, f->is_youtube());
    discord->update(title, artist, is_paused, pos, track_length, volume,
                    library.total_tracks, "");
    last_discord_update = now_seconds();
}

void App::update_discord_for_youtube(const std::string& s_in, const std::string& a_in) {
    if (!discord || !discord->is_connected()) return;
    std::string s = s_in.empty() ? current_track_title : s_in;
    std::string a = a_in.empty() ? current_track_uploader : a_in;
    a = resolve_artist("", a, current_track, true);
    discord->update(s, a, is_paused, youtube.get_position(),
                    youtube.get_duration(), volume, -1, "");
    last_discord_update = now_seconds();
}

bool App::find_and_scroll_to_track(const std::string& path) {
    auto& files = get_current_files();
    for (size_t i = 0; i < files.size(); ++i)
        if (files[i].path == path || files[i].url == path) {
            int vr = (win_h - visualizer_height_ - menu_height_ - 30 - 47) / 18;
            scroll_offset = std::max(0, (int)i - vr / 2);
            needs_redraw = true;
            return true;
        }
    return false;
}

void App::handle_events() {
    SDL_StartTextInput();
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
        if (e.type == SDL_QUIT) { running = false; continue; }

        if (e.type == SDL_WINDOWEVENT) {
            if (e.window.event == SDL_WINDOWEVENT_EXPOSED ||
                e.window.event == SDL_WINDOWEVENT_SHOWN ||
                e.window.event == SDL_WINDOWEVENT_FOCUS_GAINED ||
                e.window.event == SDL_WINDOWEVENT_RESIZED ||
                e.window.event == SDL_WINDOWEVENT_SIZE_CHANGED) {
                needs_redraw = true;
            }
            continue;
        }

        if (is_loading) {
            if (e.type == SDL_MOUSEBUTTONDOWN) {
                spawn_click_effect(e.button.x, e.button.y, THEME.accent_sidebar);
                if (click_sound) Mix_PlayChannel(-1, click_sound, 0);
            }
            continue;
        }
        if (playlist_dl && playlist_dl->handle_event(e, win_w, win_h)) continue;
        if (lyrics && lyrics->handle_event(e, win_w, win_h)) {
            needs_redraw = true;
            continue;
        }
        if (properties.is_open() && properties.handle_event(e, win_w, win_h)) continue;

        if (show_preferences && !prefs.awaiting_action.empty() && e.type == SDL_KEYDOWN) {
            int k = e.key.keysym.sym;
            int mods = e.key.keysym.mod & (KMOD_CTRL | KMOD_SHIFT | KMOD_ALT);
            prefs.keybinds[prefs.awaiting_action] = { k, mods, true };
            prefs.save_config();
            prefs.awaiting_action.clear();
            prefs.restart_required = true;
            if (click_sound) Mix_PlayChannel(-1, click_sound, 0);
            needs_redraw = true;
            continue;
        }

        if (e.type == SDL_TEXTINPUT && show_search) { handle_search_input(e); continue; }

        if (e.type == SDL_KEYDOWN) {
            SDL_Keycode k = e.key.keysym.sym;
            Uint16 mod = e.key.keysym.mod;

            if (k == SDLK_v && (mod & KMOD_CTRL)) {
                if (show_search) paste_from_clipboard();
                else { visualizer_enabled = !visualizer_enabled; needs_redraw = true; }
                continue;
            }
            if (!show_search && prefs.matches("toggle_video_display", k, mod)) {
                bool was_on = show_video_in_art_;
                show_video_in_art_ = !show_video_in_art_;

                if (show_video_in_art_ && !was_on &&
                    current_track_type == "audio" &&
                    !current_track.empty() &&
                    path_is_video(current_track)) {
                    double pos = current_track_position;
                    if (audio.is_playing()) pos = audio.get_position();
                    std::string ffmpeg = find_ffmpeg_path();
                    video.stop();
                    video.start(ffmpeg, current_track, 350, 350, 30, pos,
                                [this]() -> double {
                                    return audio.is_playing() ? audio.get_position() : -1.0;
                                });
                    video.begin_streaming();
                } else if (!show_video_in_art_ && was_on) {
                    video.stop();
                }
                if (click_sound) Mix_PlayChannel(-1, click_sound, 0);
                needs_redraw = true;
                continue;
            }
            if (!show_search) {
                if (prefs.matches("play_pause", k, mod)) { toggle_play_pause(); continue; }
                if (prefs.matches("next_track", k, mod)) {
                    play_next_track();
                    if (click_sound) Mix_PlayChannel(-1, click_sound, 0);
                    continue;
                }
                if (prefs.matches("prev_track", k, mod)) {
                    play_previous_track();
                    if (click_sound) Mix_PlayChannel(-1, click_sound, 0);
                    continue;
                }
                if (prefs.matches("skip_forward", k, mod))  { skip_seconds(5); continue; }
                if (prefs.matches("skip_backward", k, mod)) { skip_seconds(-5); continue; }
                if (prefs.matches("volume_up", k, mod)) {
                    volume = std::min(1.0f, volume + 0.05f);
                    audio.set_volume(is_muted?0.0f:volume);
                    youtube.set_volume(is_muted?0.0f:volume);
                    needs_redraw = true;
                    continue;
                }
                if (prefs.matches("volume_down", k, mod)) {
                    volume = std::max(0.0f, volume - 0.05f);
                    audio.set_volume(is_muted?0.0f:volume);
                    youtube.set_volume(is_muted?0.0f:volume);
                    needs_redraw = true;
                    continue;
                }
                if (prefs.matches("toggle_visualizer", k, mod)) {
                    visualizer_enabled = !visualizer_enabled;
                    needs_redraw = true;
                    continue;
                }
                if (prefs.matches("toggle_search", k, mod)) { toggle_search(); continue; }
                if (k == SDLK_l && (mod & KMOD_CTRL)) {
                    if (lyrics) lyrics->toggle();
                    if (click_sound) Mix_PlayChannel(-1, click_sound, 0);
                    needs_redraw = true;
                    continue;
                }
                if (k == SDLK_l && !(mod & KMOD_CTRL)) {
                    show_lyrics_overlay = !show_lyrics_overlay;
                    if (click_sound) Mix_PlayChannel(-1, click_sound, 0);
                    needs_redraw = true;
                    continue;
                }
                if (prefs.matches("add_timestamp", k, mod)) {
                    if (lyrics) {
                        if (!lyrics->running()) lyrics->toggle();
                        lyrics->add_timestamp();
                    }
                    if (click_sound) Mix_PlayChannel(-1, click_sound, 0);
                    needs_redraw = true;
                    continue;
                }
            }
            if (show_search) {
                if (k == SDLK_f && (mod & KMOD_CTRL)) { toggle_search(); continue; }
                if (k == SDLK_ESCAPE) {
                    return_to_library = true;
                    show_search = false;
                    search_query.clear();
                    pending_search.clear();
                    if (click_sound) Mix_PlayChannel(-1, click_sound, 0);
                    needs_redraw = true;
                    continue;
                }
                handle_search_input(e);
                continue;
            }
            if (k == SDLK_f && (mod & KMOD_CTRL)) { toggle_search(); continue; }
            if (k == SDLK_ESCAPE) {
                if (show_dsp_panel) {
                    if (show_dsp_add_menu_) { show_dsp_add_menu_ = false; }
                    else { show_dsp_panel = false; dsp_drag_slider = -1; }
                }
                else if (show_column_menu) { show_column_menu = false; }
                else if (show_preferences) {
                    show_preferences = false;
                    prefs.visible = false;
                    prefs.awaiting_action.clear();
                } else if (show_context_menu) show_context_menu = false;
                else if (show_lyrics_context_menu) show_lyrics_context_menu = false;
                if (click_sound) Mix_PlayChannel(-1, click_sound, 0);
                needs_redraw = true;
                continue;
            }
        }

        if (e.type == SDL_MOUSEMOTION) {
            needs_redraw = true;
            if (show_dsp_panel && dsp_drag_slider >= 0) {
                SDL_Rect& p = dsp_panel_rect;
                int px = p.x, py = p.y, pw = p.w, ph = p.h;
                SDL_Rect params_rc = { px + 284, py + 50, pw - 296, ph - 62 };
                auto snapshot = dsp.chain_snapshot();
                if (dsp_selected_proc_ >= 0 &&
                    dsp_selected_proc_ < (int)snapshot.size()) {
                    auto proc = snapshot[dsp_selected_proc_];
                    if (dsp_drag_slider >= 100) {
                        int band = dsp_drag_slider - 100;
                        if (auto* eq = dynamic_cast<EQ31*>(proc.get())) {
                            int eq_top = params_rc.y + 128;
                            int eq_h = std::max(40, params_rc.h - 174);
                            float norm = 1.0f - std::clamp(
                                (e.motion.y - eq_top) / (float)eq_h, 0.0f, 1.0f);
                            std::lock_guard<std::mutex> lk(proc->process_mutex_);
                            eq->set_gain(band, -12.0f + 24.0f * norm);
                        }
                    } else {
                        auto params = proc->params();
                        int index = dsp_drag_slider;
                        int row_y = params_rc.y + 40 + index * 54;
                        SDL_Rect track = {params_rc.x + 18, row_y + 29,
                                          params_rc.w - 36, 7};
                        if (index >= 0 && index < (int)params.size() &&
                            params[index].set && track.w > 0) {
                            float norm = std::clamp(
                                (e.motion.x - track.x) / (float)track.w, 0.0f, 1.0f);
                            auto& param = params[index];
                            float value = param.min_val + norm * (param.max_val - param.min_val);
                            if (param.is_int) value = std::round(value);
                            std::lock_guard<std::mutex> lk(proc->process_mutex_);
                            param.set(value);
                        }
                    }
                }
                continue;
            }
            if (column_drag_idx >= 0 && column_drag_idx < (int)list_columns.size()) {
                int dx = e.motion.x - column_drag_start_mx;
                int nw = std::clamp(column_drag_start_w + dx, 40, 900);
                list_columns[column_drag_idx].width = nw;
            }
            else if (seek_dragging && seek_bar_rect.w > 0) {
                double prog = std::clamp((e.motion.x - seek_bar_rect.x) /
                                         (double)seek_bar_rect.w, 0.0, 1.0);
                set_track_position(prog * track_length);
            }
            continue;
        }
        if (e.type == SDL_MOUSEBUTTONUP && e.button.button == 1) {
            seek_dragging = false;
            if (column_drag_idx >= 0) {
                column_drag_idx = -1;
                save_columns();
                invalidate_current_files();
            }
            if (dsp_drag_slider >= 0) dsp_drag_slider = -1;
            continue;
        }

        if (e.type == SDL_MOUSEWHEEL) {
            if (show_dsp_panel) {
                SDL_Rect chain = {dsp_panel_rect.x + 12, dsp_panel_rect.y + 50,
                                  260, dsp_panel_rect.h - 62};
                int mx, my; SDL_GetMouseState(&mx, &my);
                if (mx >= chain.x && mx < chain.x + chain.w &&
                    my >= chain.y && my < chain.y + chain.h) {
                    auto snapshot = dsp.chain_snapshot();
                    int visible_rows = std::max(1, (chain.h - 70) / 26);
                    int max_scroll = std::max(0, (int)snapshot.size() - visible_rows);
                    dsp_chain_scroll_ = std::clamp(dsp_chain_scroll_ - e.wheel.y * 2,
                                                   0, max_scroll);
                    needs_redraw = true;
                }
                continue;
            }
            int mx, my; SDL_GetMouseState(&mx, &my);
            SDL_Rect art_rect = album_art_rect_;
            if (lyrics) {
                art_rect.x = std::clamp(art_rect.x + lyrics->config.x, 0, std::max(0, win_w - 1));
                art_rect.y = std::clamp(art_rect.y + lyrics->config.y, 0, std::max(0, win_h - 1));
                art_rect.w = std::clamp(lyrics->config.width, 1, std::max(1, win_w - art_rect.x));
                art_rect.h = std::clamp(lyrics->config.height, 1, std::max(1, win_h - art_rect.y));
            }
            if (mx >= art_rect.x && mx < art_rect.x + art_rect.w &&
                my >= art_rect.y && my < art_rect.y + art_rect.h &&
                lyrics && (!lyrics->has_timestamps() || !lyrics->config.auto_scroll)) {
                lyrics->scroll_manual(e.wheel.y > 0 ? -1 : 1);
                needs_redraw = true;
                continue;
            }
            if (mx < album_art_rect_.w && my > 28 && my < album_art_rect_.y) {
                int ms = std::max(0, (int)library.artists.size() - max_visible_artists);
                artist_scroll_offset = std::clamp(artist_scroll_offset - e.wheel.y * 3, 0, ms);
            } else {
                scroll_offset = std::max(0, scroll_offset - e.wheel.y * 3);
            }
            needs_redraw = true;
            continue;
        }

        if (e.type == SDL_MOUSEBUTTONDOWN) {
            int mx = e.button.x, my = e.button.y, w = win_w, h = win_h;

            if (show_dsp_panel && e.button.button == 1) {
                SDL_Rect& p = dsp_panel_rect;
                int px = p.x, py = p.y, pw = p.w, ph = p.h;

                if (show_dsp_add_menu_) {
                    std::vector<std::string> items = {
                        "Graphic EQ (31-band)",
                        "Resampler (PPHS)",
                        "Resampler (SSRC)",
                        "Skip Silence",
                        "Advanced Limiter",
                        "Meier Crossfeed",
                        "Move Stereo to Rear",
                        "Balance",
                        "Convert 5.1 to Stereo",
                        "Convert Mono to Stereo",
                        "Convert Stereo to 4 Channels",
                        "Downmix 7.1 to 5.1",
                        "Reverse Channels",
                        "Rotate Channels",
                        "ReplayGain",
                        "Compressor",
                        "Noise Gate",
                        "Tone Control (Bass/Treble)",
                        "Stereo Widener",
                        "Vocal Remover",
                        "DC Blocker",
                        "Peak Normalizer",
                        "Echo / Delay",
                        "Reverb",
                        "Soft Clip / Drive",
                        "Bit Crusher"
                    };
                    int rows_per_column = ((int)items.size() + 1) / 2;
                    int mw = 420, row_h = 24;
                    int mh = rows_per_column * row_h + 8;
                    int ax = dsp_add_menu_x_, ay = dsp_add_menu_y_;
                    if (ax + mw > win_w) ax = win_w - mw;
                    if (ay + mh > win_h) ay = win_h - mh;
                    if (mx >= ax && mx < ax + mw && my >= ay && my < ay + mh) {
                        int col_w = (mw - 12) / 2;
                        int col = std::clamp((mx - ax - 4) / col_w, 0, 1);
                        int row = (my - ay - 4) / row_h;
                        int idx = col * rows_per_column + row;
                        if (idx >= 0 && idx < (int)items.size()) {
                            switch (idx) {
                                case 0:  dsp.add_processor(std::make_shared<EQ31>()); break;
                                case 1:  dsp.add_processor(std::make_shared<ResamplerPPHS>()); break;
                                case 2:  dsp.add_processor(std::make_shared<ResamplerSSRC>()); break;
                                case 3:  dsp.add_processor(std::make_shared<SkipSilence>()); break;
                                case 4:  dsp.add_processor(std::make_shared<AdvancedLimiter>()); break;
                                case 5:  dsp.add_processor(std::make_shared<MeierCrossfeed>()); break;
                                case 6:  dsp.add_processor(std::make_shared<MoveStereoToRear>()); break;
                                case 7:  dsp.add_processor(std::make_shared<Balance>()); break;
                                case 8:  dsp.add_processor(std::make_shared<Convert5_1ToStereo>()); break;
                                case 9:  dsp.add_processor(std::make_shared<ConvertMonoToStereo>()); break;
                                case 10: dsp.add_processor(std::make_shared<ConvertStereoTo4Ch>()); break;
                                case 11: dsp.add_processor(std::make_shared<Downmix7_1To5_1>()); break;
                                case 12: dsp.add_processor(std::make_shared<ReverseChannels>()); break;
                                case 13: dsp.add_processor(std::make_shared<RotateChannels>()); break;
                                case 14: dsp.add_processor(std::make_shared<ReplayGainProcessor>()); break;
                                case 15: dsp.add_processor(std::make_shared<Compressor>()); break;
                                case 16: dsp.add_processor(std::make_shared<NoiseGate>()); break;
                                case 17: dsp.add_processor(std::make_shared<ToneControl>()); break;
                                case 18: dsp.add_processor(std::make_shared<StereoWidener>()); break;
                                case 19: dsp.add_processor(std::make_shared<VocalRemover>()); break;
                                case 20: dsp.add_processor(std::make_shared<DCBlocker>()); break;
                                case 21: dsp.add_processor(std::make_shared<PeakNormalizer>()); break;
                                case 22: dsp.add_processor(std::make_shared<EchoDelay>()); break;
                                case 23: dsp.add_processor(std::make_shared<Reverb>()); break;
                                case 24: dsp.add_processor(std::make_shared<SoftClip>()); break;
                                case 25: dsp.add_processor(std::make_shared<BitCrusher>()); break;
                            }
                        }
                        show_dsp_add_menu_ = false;
                        needs_redraw = true;
                        continue;
                    } else {
                        show_dsp_add_menu_ = false;
                    }
                }

                SDL_Rect close_btn = { px + pw - 40, py + 10, 26, 24 };
                if (mx >= close_btn.x && mx < close_btn.x + close_btn.w &&
                    my >= close_btn.y && my < close_btn.y + close_btn.h) {
                    show_dsp_panel = false;
                    dsp_drag_slider = -1;
                    continue;
                }

                SDL_Rect bypass_btn = {px + pw - 402, py + 10, 68, 24};
                if (mx >= bypass_btn.x && mx < bypass_btn.x + bypass_btn.w &&
                    my >= bypass_btn.y && my < bypass_btn.y + bypass_btn.h) {
                    dsp.set_bypassed(!dsp.bypassed());
                    needs_redraw = true;
                    continue;
                }

                SDL_Rect save_btn = { px + pw - 326, py + 10, 64, 24 };
                SDL_Rect load_btn = { px + pw - 256, py + 10, 64, 24 };
                SDL_Rect import_btn = { px + pw - 186, py + 10, 136, 24 };
                if (mx >= save_btn.x && mx < save_btn.x + save_btn.w &&
                    my >= save_btn.y && my < save_btn.y + save_btn.h) {
                    std::string path = FileDialog::save_file(
                        "Save DSP preset", "MelRoms DSP Preset\0*.json\0All Files\0*.*\0",
                        "MelRoms DSP Preset.json");
                    if (!path.empty()) {
                        json preset;
                        preset["version"] = 1;
                        preset["bypassed"] = dsp.bypassed();
                        preset["processors"] = json::array();
                        for (auto& proc : dsp.chain_snapshot()) {
                            json entry;
                            entry["name"] = proc->name();
                            entry["enabled"] = proc->active();
                            entry["parameters"] = json::object();
                            {
                                std::lock_guard<std::mutex> lk(proc->process_mutex_);
                                for (auto& param : proc->params())
                                    if (param.get) entry["parameters"][param.name] = param.get();
                                if (auto* eq = dynamic_cast<EQ31*>(proc.get())) {
                                    entry["eq_bands"] = json::array();
                                    for (int band = 0; band < EQ31::NUM_BANDS; ++band)
                                        entry["eq_bands"].push_back(eq->get_gain(band));
                                }
                            }
                            preset["processors"].push_back(std::move(entry));
                        }
                        try {
                            std::ofstream out(path, std::ios::binary);
                            out << preset.dump(2);
                            if (!out) throw std::runtime_error("write failed");
                            dsp_loaded_preset_name_ = basename_no_ext(path);
                            dsp_preset_note_ = "Saved";
                            dsp_preset_mapped_count_ = 0;
                            dsp_preset_toast_until_ = now_seconds() + 3.0;
                        } catch (...) {
                            FileDialog::message_box("Save failed", "Could not write the DSP preset.", true);
                        }
                    }
                    needs_redraw = true;
                    continue;
                }
                if (mx >= load_btn.x && mx < load_btn.x + load_btn.w &&
                    my >= load_btn.y && my < load_btn.y + load_btn.h) {
                    std::string path = FileDialog::open_file(
                        "Load DSP preset", "MelRoms DSP Preset\0*.json\0All Files\0*.*\0");
                    if (!path.empty()) {
                        try {
                            std::ifstream in(path, std::ios::binary);
                            json preset; in >> preset;
                            if (!preset.contains("processors") || !preset["processors"].is_array())
                                throw std::runtime_error("invalid DSP preset");
                            std::vector<std::shared_ptr<DSPProcessor>> loaded;
                            for (auto& entry : preset["processors"]) {
                                auto proc = make_dsp_processor(entry.value("name", std::string()));
                                if (!proc) throw std::runtime_error("unknown processor in preset");
                                proc->set_active(entry.value("enabled", true));
                                std::lock_guard<std::mutex> lk(proc->process_mutex_);
                                auto values = entry.value("parameters", json::object());
                                for (auto& param : proc->params()) {
                                    if (!param.set || !values.contains(param.name) ||
                                        !values[param.name].is_number()) continue;
                                    float value = values[param.name].get<float>();
                                    param.set(std::clamp(value, param.min_val, param.max_val));
                                }
                                if (auto* eq = dynamic_cast<EQ31*>(proc.get())) {
                                    if (entry.contains("eq_bands") && entry["eq_bands"].is_array()) {
                                        auto& bands = entry["eq_bands"];
                                        for (int i = 0; i < EQ31::NUM_BANDS && i < (int)bands.size(); ++i)
                                            if (bands[i].is_number()) eq->set_gain(i, std::clamp(bands[i].get<float>(), -12.0f, 12.0f));
                                    }
                                }
                                loaded.push_back(std::move(proc));
                            }
                            dsp.clear_chain();
                            for (auto& proc : loaded) dsp.add_processor(std::move(proc));
                            dsp.set_bypassed(preset.value("bypassed", false));
                            dsp_selected_proc_ = loaded.empty() ? -1 : 0;
                            dsp_loaded_preset_name_ = basename_no_ext(path);
                            dsp_preset_note_ = "Loaded";
                            dsp_preset_mapped_count_ = (int)loaded.size();
                            dsp_preset_toast_until_ = now_seconds() + 3.0;
                        } catch (...) {
                            FileDialog::message_box("Load failed", "The DSP preset is invalid or contains unsupported effects.", true);
                        }
                    }
                    needs_redraw = true;
                    continue;
                }
                if (mx >= import_btn.x && mx < import_btn.x + import_btn.w &&
                    my >= import_btn.y && my < import_btn.y + import_btn.h) {
                    std::string path = FileDialog::open_file(
                        "Import FxSound preset",
                        "FxSound Presets\0*.fac\0All Files\0*.*\0");
                    if (!path.empty()) {
                        FxSoundPreset fx = parse_fxsound_fac(path);
                        if (!fx.valid) {
                            FileDialog::message_box("Import failed",
                                "That file didn't parse as an FxSound preset.");
                        } else {
                            int n = dsp.load_fxsound_preset(fx);
                            std::string note;
                            std::vector<std::string> unmapped;
                            if (fx.fidelity > 0.0f && !fx.fidelity_bypass)
                                unmapped.push_back("Fidelity");
                            if (fx.ambience > 0.0f && !fx.ambience_bypass)
                                unmapped.push_back("Ambience");
                            if (!unmapped.empty()) {
                                note = "not mapped: ";
                                for (size_t i = 0; i < unmapped.size(); ++i) {
                                    if (i) note += ", ";
                                    note += unmapped[i];
                                }
                            }
                            dsp_loaded_preset_name_   = fx.name.empty()
                                                      ? basename_no_ext(path)
                                                      : fx.name;
                            dsp_preset_mapped_count_  = n;
                            dsp_preset_note_          = note;
                            dsp_preset_toast_until_   = now_seconds() + 6.0;
                        }
                    }
                    if (click_sound) Mix_PlayChannel(-1, click_sound, 0);
                    continue;
                }

                if (!(mx >= px && mx < px + pw && my >= py && my < py + ph)) {
                    show_dsp_panel = false;
                    dsp_drag_slider = -1;
                    continue;
                }

                SDL_Rect chain_rc  = { px + 12, py + 50, 260, ph - 62 };
                SDL_Rect params_rc = { px + 284, py + 50, pw - 296, ph - 62 };

                SDL_Rect add_btn = { chain_rc.x + 4, chain_rc.y + chain_rc.h - 32,
                                     chain_rc.w - 8, 26 };
                if (mx >= add_btn.x && mx < add_btn.x + add_btn.w &&
                    my >= add_btn.y && my < add_btn.y + add_btn.h) {
                    show_dsp_add_menu_ = true;
                    dsp_add_menu_x_ = add_btn.x;
                    dsp_add_menu_y_ = add_btn.y - 8 * 24 - 8;
                    if (dsp_add_menu_y_ < 0) dsp_add_menu_y_ = add_btn.y + 30;
                    needs_redraw = true;
                    continue;
                }

                if (mx >= chain_rc.x && mx < chain_rc.x + chain_rc.w &&
                    my >= chain_rc.y + 26 && my < chain_rc.y + chain_rc.h - 40) {
                    int row_h = 26;
                    int idx = dsp_chain_scroll_ + (my - (chain_rc.y + 26)) / row_h;
                    auto snapshot = dsp.chain_snapshot();
                    if (idx >= 0 && idx < (int)snapshot.size()) {
                        SDL_Rect row = { chain_rc.x + 4,
                                         chain_rc.y + 26 + idx * row_h,
                                         chain_rc.w - 8, row_h - 2 };

                        SDL_Rect cb = { row.x + 4, row.y + 5, 14, 14 };
                        int bx = row.x + row.w - 56;
                        SDL_Rect up  = { bx,      row.y + 4, 16, 18 };
                        SDL_Rect dn  = { bx + 18, row.y + 4, 16, 18 };
                        SDL_Rect del = { bx + 36, row.y + 4, 16, 18 };

                        if (mx >= cb.x && mx < cb.x + cb.w &&
                            my >= cb.y && my < cb.y + cb.h) {
                            snapshot[idx]->set_active(!snapshot[idx]->active());
                        } else if (mx >= up.x && mx < up.x + up.w &&
                                   my >= up.y && my < up.y + up.h) {
                            if (idx > 0) {
                                dsp.move_processor(idx, idx - 1);
                                if (dsp_selected_proc_ == (int)idx)
                                    dsp_selected_proc_ = idx - 1;
                            }
                        } else if (mx >= dn.x && mx < dn.x + dn.w &&
                                   my >= dn.y && my < dn.y + dn.h) {
                            if (idx < (int)snapshot.size() - 1) {
                                dsp.move_processor(idx, idx + 1);
                                if (dsp_selected_proc_ == (int)idx)
                                    dsp_selected_proc_ = idx + 1;
                            }
                        } else if (mx >= del.x && mx < del.x + del.w &&
                                   my >= del.y && my < del.y + del.h) {
                            dsp.remove_processor(idx);
                            if (dsp_selected_proc_ >= (int)snapshot.size() - 1)
                                dsp_selected_proc_ = (int)snapshot.size() - 2;
                        } else {
                            dsp_selected_proc_ = idx;
                        }
                        needs_redraw = true;
                        continue;
                    }
                }

                if (mx >= params_rc.x && mx < params_rc.x + params_rc.w &&
                    my >= params_rc.y && my < params_rc.y + params_rc.h) {
                    auto snapshot = dsp.chain_snapshot();
                    if (dsp_selected_proc_ >= 0 &&
                        dsp_selected_proc_ < (int)snapshot.size()) {
                        if (auto* eq = dynamic_cast<EQ31*>(snapshot[dsp_selected_proc_].get())) {
                            int band_x0 = params_rc.x + 24;
                            int band_w  = (params_rc.w - 48) / EQ31::NUM_BANDS;
                            if (band_w < 6) band_w = 6;
                            int eq_top  = params_rc.y + 128;
                            int eq_h    = std::max(40, params_rc.h - 174);
                            for (int i = 0; i < EQ31::NUM_BANDS; ++i) {
                                int bx = band_x0 + i * band_w;
                                if (mx >= bx && mx < bx + band_w &&
                                    my >= eq_top && my < eq_top + eq_h) {
                                    dsp_drag_slider = 100 + i;
                                    float norm = 1.0f -
                                        std::clamp((my - eq_top) / (float)eq_h, 0.0f, 1.0f);
                                    std::lock_guard<std::mutex> lk(snapshot[dsp_selected_proc_]->process_mutex_);
                                    eq->set_gain(i, -12.0f + 24.0f * norm);
                                    break;
                                }
                            }
                        } else {
                            auto proc = snapshot[dsp_selected_proc_];
                            auto params = proc->params();
                            int index = (my - (params_rc.y + 40)) / 54;
                            if (index >= 0 && index < (int)params.size() && params[index].set) {
                                int row_y = params_rc.y + 40 + index * 54;
                                SDL_Rect track = {params_rc.x + 18, row_y + 29,
                                                  params_rc.w - 36, 7};
                                if (track.w > 0 && mx >= track.x && mx <= track.x + track.w) {
                                    float norm = std::clamp(
                                        (mx - track.x) / (float)track.w, 0.0f, 1.0f);
                                    auto& param = params[index];
                                    float value = param.min_val + norm * (param.max_val - param.min_val);
                                    if (param.is_int) value = std::round(value);
                                    dsp_drag_slider = index;
                                    std::lock_guard<std::mutex> lk(proc->process_mutex_);
                                    param.set(value);
                                }
                            }
                        }
                    }
                }

                continue;
            }

            if (show_column_menu) {
                int mw = 220;
                int mh = (int)list_columns.size() * 26 + 12;
                int cx = column_menu_pos.first, cy = column_menu_pos.second;
                if (cx + mw > w) cx = w - mw;
                if (cy + mh > h) cy = h - mh;
                if (mx >= cx && mx < cx + mw && my >= cy && my < cy + mh) {
                    int idx = (my - cy - 6) / 26;
                    if (idx >= 0 && idx < (int)list_columns.size()) {
                        int vis_count = 0;
                        for (auto& c : list_columns) if (c.visible) vis_count++;
                        bool can_hide = !(list_columns[idx].visible && vis_count <= 1);
                        if (can_hide) {
                            list_columns[idx].visible = !list_columns[idx].visible;
                            save_columns();
                            invalidate_current_files();
                        }
                        needs_redraw = true;
                    }
                    continue;
                } else {
                    show_column_menu = false;
                    needs_redraw = true;
                }
            }

            if (show_preferences) {
                if (mx >= prefs_rect.x && mx < prefs_rect.x + prefs_rect.w &&
                    my >= prefs_rect.y && my < prefs_rect.y + prefs_rect.h) {
                    if (mx >= prefs.cookies_btn_rect.x &&
                        mx < prefs.cookies_btn_rect.x + prefs.cookies_btn_rect.w &&
                        my >= prefs.cookies_btn_rect.y &&
                        my < prefs.cookies_btn_rect.y + prefs.cookies_btn_rect.h) {
                        select_cookies();
                    } else {
                        for (auto& [act, rect] : prefs.click_rects) {
                            if (mx >= rect.x && mx < rect.x + rect.w &&
                                my >= rect.y && my < rect.y + rect.h) {
                                if (act == "close") {
                                    show_preferences = false;
                                    prefs.visible = false;
                                    prefs.awaiting_action.clear();
                                } else if (act == "visualizer_fps") {
                                    static constexpr int fps_options[] = {30, 60, 90, 120, 180, 0};
                                    auto it = std::find(std::begin(fps_options), std::end(fps_options),
                                                        prefs.visualizer_fps);
                                    size_t index = it == std::end(fps_options)
                                                 ? 0 : (size_t)(it - std::begin(fps_options));
                                    prefs.visualizer_fps = fps_options[(index + 1) % std::size(fps_options)];
                                    visualizer->set_fps_limit(prefs.visualizer_fps);
                                    prefs.save_config();
                                } else if (act == "path") {
                                    if (library.select_and_update_path(window)) {
                                        prefs.library_path = library.base_path;
                                        prefs.save_config();
                                        show_preferences = false;
                                        invalidate_current_files();
                                        start_metadata_prefetch();
                                    }
                                } else if (act == "yt_folder") {
                                    std::string folder = FileDialog::pick_folder("Select YouTube Download Folder");
                                    if (!folder.empty()) {
                                        youtube.set_download_folder(folder);
                                        prefs.yt_folder = folder;
                                        prefs.save_config();
                                        library.exclude_root_ = fs::path(folder);
                                        library.prune_excluded();
                                        invalidate_current_files();
                                    }
                                } else if (prefs.awaiting_action.empty()) {
                                    prefs.awaiting_action = act;
                                }
                                if (click_sound) Mix_PlayChannel(-1, click_sound, 0);
                                needs_redraw = true;
                                break;
                            }
                        }
                    }
                } else {
                    show_preferences = false;
                    prefs.visible = false;
                    prefs.awaiting_action.clear();
                    needs_redraw = true;
                }
                continue;
            }

            if (recommendations_button_rect.w > 0 &&
                mx >= recommendations_button_rect.x &&
                mx < recommendations_button_rect.x + recommendations_button_rect.w &&
                my >= recommendations_button_rect.y &&
                my < recommendations_button_rect.y + recommendations_button_rect.h) {
                toggle_recommendations();
                if (click_sound) Mix_PlayChannel(-1, click_sound, 0);
                continue;
            }
            if (autoplay_button_rect.w > 0 &&
                mx >= autoplay_button_rect.x &&
                mx < autoplay_button_rect.x + autoplay_button_rect.w &&
                my >= autoplay_button_rect.y &&
                my < autoplay_button_rect.y + autoplay_button_rect.h) {
                toggle_autoplay();
                if (click_sound) Mix_PlayChannel(-1, click_sound, 0);
                continue;
            }
            if (show_recommendations && refresh_button_rect.w > 0 &&
                mx >= refresh_button_rect.x &&
                mx < refresh_button_rect.x + refresh_button_rect.w &&
                my >= refresh_button_rect.y &&
                my < refresh_button_rect.y + refresh_button_rect.h &&
                !current_video_id.empty()) {
                recommendations_loaded = false;
                std::string vid = current_video_id;
                start_recommendations_fetch(vid);
                if (click_sound) Mix_PlayChannel(-1, click_sound, 0);
                continue;
            }
            if (seek_bar_rect.w > 0 &&
                mx >= seek_bar_rect.x && mx < seek_bar_rect.x + seek_bar_rect.w &&
                my >= seek_bar_rect.y - 4 && my < seek_bar_rect.y + seek_bar_rect.h + 4) {
                seek_dragging = true;
                is_skipping = true;
                last_seek_time = now_seconds();
                double prog = std::clamp((mx - seek_bar_rect.x) / (double)seek_bar_rect.w, 0.0, 1.0);
                set_track_position(prog * track_length);
                if (click_sound) Mix_PlayChannel(-1, click_sound, 0);
                continue;
            }

            if (e.button.button == 3) {
                int header_y = show_search ? 68 : 28;
                if (mx > sidebar_width_ && mx < w - recommendations_width &&
                    my >= header_y && my < header_y + 22) {
                    show_column_menu = true;
                    column_menu_pos = {mx, my};
                    if (click_sound) Mix_PlayChannel(-1, click_sound, 0);
                    needs_redraw = true;
                    continue;
                }
                if (show_search) {
                    SDL_Rect sr = {sidebar_width_, menu_height_,
                                   w - sidebar_width_ - recommendations_width, 40};
                    if (mx >= sr.x && mx < sr.x + sr.w &&
                        my >= sr.y && my < sr.y + sr.h) {
                        paste_from_clipboard();
                        continue;
                    }
                }
                if (show_recommendations && recommendations_width > 0) {
                    SDL_Rect rp = {w - recommendations_width, menu_height_,
                                   recommendations_width,
                                   h - menu_height_ - visualizer_height_};
                    if (mx >= rp.x && mx < rp.x + rp.w &&
                        my >= rp.y && my < rp.y + rp.h && recommendations_loaded) {
                        int idx = (my - rp.y - 25) / 22;
                        if (idx >= 0 && idx < (int)recommended_videos.size()) {
                            play_file(recommended_videos[idx], -1, false);
                            if (click_sound) Mix_PlayChannel(-1, click_sound, 0);
                        }
                        continue;
                    }
                }
                SDL_Rect ar2 = album_art_rect_;
                if (mx >= ar2.x && mx < ar2.x + ar2.w && my >= ar2.y && my < ar2.y + ar2.h) {
                    show_lyrics_context_menu = true;
                    lyrics_context_menu_pos = {mx, my};
                    if (click_sound) Mix_PlayChannel(-1, click_sound, 0);
                    continue;
                }
                auto& files = get_current_files();
                int ys = show_search ? 93 : 53;
                if (mx > sidebar_width_ && mx < w - recommendations_width &&
                    my > ys && my < h - visualizer_height_ - 30) {
                    int idx = ((my - ys) / 18) + scroll_offset;
                    if (idx >= 0 && idx < (int)files.size()) {
                        context_menu_track = files[idx];
                        context_menu_pos = {mx, my};
                        show_context_menu = true;
                        has_context_track = true;

                        context_menu_options.clear();
                        context_menu_options.push_back({"Add to Queue",       "queue"});
                        context_menu_options.push_back({"Play Next",          "next"});
                        context_menu_options.push_back({"Download & Queue",   "dl_queue"});
                        context_menu_options.push_back({"Open File Location", "open"});
                        context_menu_options.push_back({"Edit Properties",    "edit_props"});
                        context_menu_options.push_back({"Send to Downloads",  "send_dl"});
                        context_menu_options.push_back({"Search Lyrics",      "search_lyrics"});
                        if (context_menu_track.is_youtube() &&
                            !search_query.empty() &&
                            !url_is_youtube(search_query)) {
                            context_menu_options.push_back({"Load More YouTube Results", "yt_more"});
                        }

                        if (click_sound) Mix_PlayChannel(-1, click_sound, 0);
                    }
                    continue;
                }
                continue;
            }

            if (e.button.button == 1) {
                if (show_lyrics_context_menu) {
                    int mw = 200, mh = (int)lyrics_context_menu_options.size() * 30 + 10;
                    int cx = lyrics_context_menu_pos.first, cy = lyrics_context_menu_pos.second;
                    if (cx + mw > w) cx = w - mw;
                    if (cy + mh > h) cy = h - mh;
                    if (mx >= cx && mx < cx + mw && my >= cy && my < cy + mh) {
                        int idx = (my - cy - 5) / 30;
                        if (idx >= 0 && idx < (int)lyrics_context_menu_options.size()) {
                            std::string act = lyrics_context_menu_options[idx].second;
                            if (act == "edit_lyrics" && lyrics) lyrics->toggle();
                            else if (act == "toggle_overlay") show_lyrics_overlay = !show_lyrics_overlay;
                            else if (act == "search_lyrics" && lyrics) {
                                if (!lyrics->running()) lyrics->open_editor();
                                lyrics->open_search();
                            }
                        }
                        show_lyrics_context_menu = false;
                        if (click_sound) Mix_PlayChannel(-1, click_sound, 0);
                        needs_redraw = true;
                        continue;
                    } else {
                        show_lyrics_context_menu = false;
                        needs_redraw = true;
                    }
                }
                if (show_context_menu) {
                    int mw = 200, mh = (int)context_menu_options.size() * 30 + 10;
                    int cx = context_menu_pos.first, cy = context_menu_pos.second;
                    if (cx + mw > w) cx = w - mw;
                    if (cy + mh > h) cy = h - mh;
                    if (mx >= cx && mx < cx + mw && my >= cy && my < cy + mh) {
                        int idx = (my - cy - 5) / 30;
                        if (idx >= 0 && idx < (int)context_menu_options.size()) {
                            std::string act = context_menu_options[idx].second;
                            if (act == "queue") add_to_queue(context_menu_track);
                            else if (act == "next") play_next_in_queue();
                            else if (act == "open") {
                                std::string p = context_menu_track.path.empty()
                                              ? context_menu_track.url
                                              : context_menu_track.path;
                                if (p.find("::") != std::string::npos)
                                    p = p.substr(0, p.find("::"));
                                if (!p.empty()) FileDialog::open_in_explorer(p);
                            }
                            else if (act == "edit_props") properties.open(context_menu_track.path);
                            else if (act == "dl_queue") download_and_queue(context_menu_track);
                            else if (act == "search_lyrics" && lyrics)
                                lyrics->open_search(&context_menu_track);
                            else if (act == "send_dl") {
                                std::string u = context_menu_track.url;
                                if (u.empty() && !context_menu_track.id.empty())
                                    u = "https://www.youtube.com/watch?v=" + context_menu_track.id;
                                if (!u.empty() && playlist_dl)
                                    playlist_dl->open_with_url(u);
                            }
                            else if (act == "yt_more") {
                                load_more_youtube_results();
                            }
                        }
                        show_context_menu = false;
                        has_context_track = false;
                        if (click_sound) Mix_PlayChannel(-1, click_sound, 0);
                        needs_redraw = true;
                        continue;
                    } else {
                        show_context_menu = false;
                        has_context_track = false;
                        needs_redraw = true;
                    }
                }

                int header_y = show_search ? 68 : menu_height_;
                if (mx > sidebar_width_ && mx < w - recommendations_width &&
                    my >= header_y && my < header_y + 22) {
                    const int start_x = sidebar_width_ + 40;
                    auto col_x = compute_col_x(list_columns, start_x);
                    int border_idx = -1;
                    for (size_t i = 0; i < list_columns.size(); ++i) {
                        if (!list_columns[i].visible) continue;
                        int right = col_x[i] + list_columns[i].width;
                        if (std::abs(mx - right) <= 4) { border_idx = (int)i; break; }
                    }
                    if (border_idx >= 0) {
                        column_drag_idx = border_idx;
                        column_drag_start_mx = mx;
                        column_drag_start_w = list_columns[border_idx].width;
                        needs_redraw = true;
                        continue;
                    }
                    for (size_t i = 0; i < list_columns.size(); ++i) {
                        if (!list_columns[i].visible) continue;
                        int cx = col_x[i];
                        int cw = list_columns[i].width;
                        if (mx >= cx && mx < cx + cw) {
                            if (sort_column == list_columns[i].id) {
                                sort_reverse = !sort_reverse;
                            } else {
                                sort_column = list_columns[i].id;
                                sort_reverse = false;
                            }
                            invalidate_current_files();
                            if (click_sound) Mix_PlayChannel(-1, click_sound, 0);
                            needs_redraw = true;
                            break;
                        }
                    }
                    continue;
                }

                SDL_Rect vr = {sidebar_width_, h - visualizer_height_,
                               w - sidebar_width_ - recommendations_width,
                               visualizer_height_};
                if (mx >= vr.x && mx < vr.x + vr.w &&
                    my >= vr.y && my < vr.y + vr.h) {
                    if (visualizer) visualizer->cycle_variant(true);
                    spawn_click_effect(mx, my, THEME.search_accent);
                    continue;
                }
                bool consumed = false;
                if (ctrl_rects.count("play") &&
                    mx >= ctrl_rects["play"].x &&
                    mx < ctrl_rects["play"].x + ctrl_rects["play"].w &&
                    my >= ctrl_rects["play"].y &&
                    my < ctrl_rects["play"].y + ctrl_rects["play"].h) {
                    toggle_play_pause();
                    spawn_click_effect(mx, my, THEME.blurple);
                    consumed = true;
                }
                else if (ctrl_rects.count("prev") &&
                         mx >= ctrl_rects["prev"].x &&
                         mx < ctrl_rects["prev"].x + ctrl_rects["prev"].w &&
                         my >= ctrl_rects["prev"].y &&
                         my < ctrl_rects["prev"].y + ctrl_rects["prev"].h) {
                    skip_seconds(-5);
                    consumed = true;
                }
                else if (ctrl_rects.count("next") &&
                         mx >= ctrl_rects["next"].x &&
                         mx < ctrl_rects["next"].x + ctrl_rects["next"].w &&
                         my >= ctrl_rects["next"].y &&
                         my < ctrl_rects["next"].y + ctrl_rects["next"].h) {
                    skip_seconds(5);
                    consumed = true;
                }
                else if (ctrl_rects.count("vol") &&
                         mx >= ctrl_rects["vol"].x &&
                         mx < ctrl_rects["vol"].x + ctrl_rects["vol"].w &&
                         my >= ctrl_rects["vol"].y - 4 &&
                         my < ctrl_rects["vol"].y + ctrl_rects["vol"].h + 4) {
                    double pct = std::clamp((mx - ctrl_rects["vol"].x) /
                                            (double)ctrl_rects["vol"].w, 0.0, 1.0);
                    volume = (float)pct;
                    audio.set_volume(is_muted?0.0f:volume);
                    youtube.set_volume(is_muted?0.0f:volume);
                    spawn_click_effect(mx, my, THEME.sidebar_accent);
                    if (click_sound) Mix_PlayChannel(-1, click_sound, 0);
                    consumed = true;
                }
                if (consumed) { needs_redraw = true; continue; }

                SDL_Rect vi = {w - 155, 6, 20, 20};
                if (mx >= vi.x && mx < vi.x + vi.w && my >= vi.y && my < vi.y + vi.h) {
                    is_muted = !is_muted;
                    audio.set_volume(is_muted?0.0f:volume);
                    youtube.set_volume(is_muted?0.0f:volume);
                    if (click_sound) Mix_PlayChannel(-1, click_sound, 0);
                    spawn_click_effect(mx, my, THEME.sidebar_accent);
                    needs_redraw = true;
                    continue;
                }
                if (my < 28) {
                    int xo = 10;
                    for (auto& [label, fn] : menus) {
                        int tw, th; g_fonts.measure(label, 13, false, tw, th);
                        SDL_Rect r = {xo, 0, tw + 15, 28};
                        if (mx >= r.x && mx < r.x + r.w &&
                            my >= r.y && my < r.y + r.h) {
                            if (fn) fn();
                            if (click_sound) Mix_PlayChannel(-1, click_sound, 0);
                            needs_redraw = true;
                            break;
                        }
                        xo += r.w;
                    }
                    continue;
                }
                if (mx < sidebar_width_ && my > menu_height_ && my < album_art_rect_.y) {
                    int idx = ((my - 53) / 18) + artist_scroll_offset;
                    if (idx >= 0 && idx < (int)library.artists.size()) {
                        selected_artist_idx = idx;
                        scroll_offset = 0;
                        return_to_library = true;
                        invalidate_current_files();
                        start_metadata_prefetch();
                        if (click_sound) Mix_PlayChannel(-1, click_sound, 0);
                        needs_redraw = true;
                    }
                }
                else if (mx > sidebar_width_ && mx < w - recommendations_width &&
                         (show_search ? 68 : menu_height_) < my &&
                         my < h - visualizer_height_ - 30) {
                    auto& files = get_current_files();
                    int ys = show_search ? 93 : 53;
                    int idx = ((my - ys) / 18) + scroll_offset;
                    if (idx >= 0 && idx < (int)files.size()) {
                        double now = now_seconds();
                        bool dbl = (now - last_click_time < 0.4 && click_target == idx);
                        last_click_time = now;
                        click_target = idx;
                        if (dbl) {
                            Track& clicked = files[idx];
                            if (clicked.is_youtube()) {
                                std::cerr << "[UX] double-click YT row -> download and play\n";
                                if (playlist_dl) playlist_dl->queue_track(clicked, true);
                                if (click_sound) Mix_PlayChannel(-1, click_sound, 0);
                            } else {
                                play_file(clicked, idx, true);
                                if (click_sound) Mix_PlayChannel(-1, click_sound, 0);
                            }
                        }
                    }
                } else {
                    SDL_Color cc = (mx < sidebar_width_) ? THEME.accent_green : THEME.accent;
                    spawn_click_effect(mx, my, cc);
                    if (click_sound) Mix_PlayChannel(-1, click_sound, 0);
                }
                needs_redraw = true;
            }
        }
    }
}

namespace {

std::filesystem::path player_log_path() {
#ifdef _WIN32
    std::vector<wchar_t> buffer(32768, L'\0');
    DWORD length = GetModuleFileNameW(nullptr, buffer.data(),
                                      static_cast<DWORD>(buffer.size()));
    if (length == 0 || length >= buffer.size())
        throw std::runtime_error("Unable to resolve the player executable path.");
    std::filesystem::path executable(std::wstring(buffer.data(), length));
#else
    std::filesystem::path executable = std::filesystem::current_path() / "player";
#endif

    std::time_t now = std::time(nullptr);
    const std::tm* local = std::localtime(&now);
    if (!local) throw std::runtime_error("Unable to determine the local time.");
    std::tm local_time = *local;

    char timestamp[32];
    if (std::strftime(timestamp, sizeof(timestamp), "%d-%m-%y-%H-%M-%S",
                       &local_time) == 0)
        throw std::runtime_error("Unable to format the log timestamp.");

    return executable.parent_path() / (std::string(timestamp) + ".txt.log");
}

}

int main(int argc, char** argv) {
    (void)argc; (void)argv;
    std::ofstream log_file;
    try {
        log_file.open(player_log_path(), std::ios::out | std::ios::app);
        if (!log_file) throw std::runtime_error("Unable to create the player log file.");
    } catch (const std::exception& ex) {
#ifdef _WIN32
        MessageBoxA(nullptr, ex.what(), "MelRoms Player", MB_OK | MB_ICONERROR);
#endif
        return 1;
    }

    std::streambuf* old_cout = std::cout.rdbuf(log_file.rdbuf());
    std::streambuf* old_cerr = std::cerr.rdbuf(log_file.rdbuf());
    std::streambuf* old_clog = std::clog.rdbuf(log_file.rdbuf());
    int result = 0;
    try {
        App app;
        app.run();
    } catch (const std::exception& ex) {
        std::cerr << "Fatal: " << ex.what() << "\n";
        FileDialog::message_box("Fatal Error", ex.what(), true);
        result = 1;
    }
    std::cout.flush();
    std::cerr.flush();
    std::clog.flush();
    std::cout.rdbuf(old_cout);
    std::cerr.rdbuf(old_cerr);
    std::clog.rdbuf(old_clog);
    return result;
}