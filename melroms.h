#pragma once

#define _USE_MATH_DEFINES
#ifndef NOMINMAX
  #define NOMINMAX
#endif
#include <cmath>
#ifndef M_PI
  #define M_PI 3.14159265358979323846
#endif

#include <SDL2/SDL.h>
#include <SDL2/SDL_image.h>
#include <SDL2/SDL_mixer.h>
#include <SDL2/SDL_ttf.h>
#include <zip.h>
#include "dsp.h"
#include "deezer.h"
#include <string>
#include <vector>
#include <unordered_map>
#include <unordered_set>
#include <map>
#include <set>
#include <queue>
#include <deque>
#include <mutex>
#include <atomic>
#include <thread>
#include <chrono>
#include <memory>
#include <functional>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <iostream>
#include <algorithm>
#include <random>
#include <regex>
#include <cstdint>
#include <cstring>
#include <ctime>
#include <cstdio>

namespace fs = std::filesystem;

struct Theme {
    SDL_Color bg                    = {10, 10, 15, 255};
    SDL_Color sidebar               = {20, 20, 30, 255};
    SDL_Color nowplaying            = {176, 100, 250, 255};
    SDL_Color list_bg               = {15, 15, 25, 255};
    SDL_Color text                  = {200, 200, 220, 255};
    SDL_Color text_dim              = {100, 100, 120, 255};
    SDL_Color blurple               = {114, 137, 218, 255};
    SDL_Color purple_dark           = {48, 25, 52, 255};
    SDL_Color accent                = {255, 0, 0, 255};
    SDL_Color accent_green          = {10, 255, 75, 255};
    SDL_Color accent_light          = {255, 100, 100, 255};
    SDL_Color border                = {40, 40, 50, 255};
    SDL_Color header_bg             = {30, 30, 40, 255};
    SDL_Color menu_bg               = {25, 25, 35, 255};
    SDL_Color menu_hover            = {200, 0, 0, 255};
    SDL_Color cmd_bg                = {0, 0, 0, 255};
    SDL_Color skull                 = {255, 255, 255, 255};
    SDL_Color search_accent         = {80, 25, 110, 255};
    SDL_Color TRUE_search_accent    = {10, 255, 75, 255};
    SDL_Color sidebar_accent        = {100, 100, 255, 255};
    SDL_Color accent_sidebar        = {100, 100, 255, 255};
    SDL_Color button_gradient_start = {85, 57, 204, 255};
    SDL_Color button_gradient_end   = {88, 101, 242, 255};
    SDL_Color glow                  = {255, 150, 150, 100};
    // content colours
    SDL_Color col_title             = {205, 200, 245, 255};
    SDL_Color col_artist            = {140, 160, 255, 255};
    SDL_Color col_album             = {190, 130, 255, 255};
    SDL_Color col_time              = {120, 190, 240, 255};
    SDL_Color col_number            = {90, 85, 140, 255};
    SDL_Color col_tag               = {176, 100, 250, 255};
    SDL_Color col_word_tag          = {114, 137, 218, 255};
    SDL_Color row_alt               = {114, 137, 218, 10};
    SDL_Color row_line              = {88, 80, 160, 40};
    SDL_Color row_select            = {140, 90, 230, 50};
};
extern Theme THEME;

struct ThemeField { const char* key; const char* label; SDL_Color Theme::* member; };
const std::vector<ThemeField>& theme_fields();

std::string sanitize_filename(const std::string& name);
std::string format_size(int64_t bytes);
std::string format_time(double seconds);
std::string format_time_mmss_cs(double seconds);
std::string to_lower(const std::string& s);
std::string trim(const std::string& s);
std::string basename_no_ext(const std::string& path);
std::string dirname_of(const std::string& path);
std::string join_path(const std::string& a, const std::string& b);
std::string get_env(const std::string& name);
bool        url_is_youtube(const std::string& q);
bool        is_video_ext(const std::string& ext);
double      now_seconds();
int         rand_int(int lo, int hi);
float       rand_float(float lo, float hi);
double      rand_double(double lo, double hi);
SDL_Color   hsv_to_rgb(float h, float s, float v);
SDL_Color   with_alpha(SDL_Color c, uint8_t a);
SDL_Color   mix_colors(SDL_Color a, SDL_Color b, float t);
uint64_t    fnv1a_hash(const std::string& s);

void draw_fill_rect    (SDL_Renderer*, SDL_Rect, SDL_Color);
void draw_rounded_rect (SDL_Renderer*, SDL_Rect, int radius, SDL_Color fill);
void draw_outline_rect (SDL_Renderer*, SDL_Rect, SDL_Color, int thickness=1);
void draw_filled_circle(SDL_Renderer*, int cx, int cy, int r, SDL_Color);
void draw_circle_ring  (SDL_Renderer*, int cx, int cy, int r, int thickness, SDL_Color);
void draw_line_c       (SDL_Renderer*, int x1,int y1,int x2,int y2, SDL_Color);
void draw_blended_texture(SDL_Renderer* r, SDL_Texture* tex, SDL_Rect dst, uint8_t alpha);
void draw_shadow(SDL_Renderer*, SDL_Rect, int radius, int spread);
void draw_panel(SDL_Renderer*, SDL_Rect, int radius, SDL_Color fill, SDL_Color border, bool shadow = true);
void draw_gradient_v(SDL_Renderer*, SDL_Rect, SDL_Color top, SDL_Color bottom);
void draw_triangle(SDL_Renderer*, int x1,int y1,int x2,int y2,int x3,int y3, SDL_Color);

struct Track {
    std::string path;
    std::string name;
    std::string title, artist, album;
    std::string duration_str = "??:??";
    int64_t     size = 0;
    double      raw_duration = 0;
    int         track_number = 0;
    std::string url;
    std::string id;
    std::string thumbnail;
    std::string uploader;
    std::string source;
    std::string deezer_track_id;
    bool play_after_download = false;
    bool is_youtube() const { return source == "youtube"; }
    bool is_deezer() const { return source == "deezer"; }
    bool has_metadata() const { return !title.empty(); }
};

struct Artist { std::string name; std::vector<Track> tracks; };
struct MetadataResult {
    std::string title, artist, album;
    std::string duration = "??:??";
    double raw_duration = 0;
    int bitrate = 0, sample_rate = 0, track_number = 0;
};
struct ListColumn { std::string id; std::string label; int width = 100; bool visible = true; };

class HttpClient {
public:
    static bool get(const std::string& url, std::string& out_text);
    static bool get_bytes(const std::string& url, std::vector<uint8_t>& out);
    static bool get_to_file(const std::string& url, const fs::path& out_path);
};

extern float g_ui_scale;
extern int g_click_volume;
Uint32 ui_mouse_state(int* x, int* y);
#define SDL_GetMouseState(x, y) ui_mouse_state(x, y)

namespace FileDialog {
    std::string open_file(const std::string& title,
                          const char* filter = "Media\0*.mp3;*.flac;*.m4a;*.mp4;*.wav;*.ogg;*.aiff;*.aif;*.webm\0All\0*.*\0");
    std::string save_file(const std::string& title, const char* filter,
                          const std::string& default_name,
                          const std::string& default_extension = "json");
    std::string pick_folder(const std::string& title);
    void        message_box(const std::string& title, const std::string& msg, bool error=false);
    void        open_in_explorer(const std::string& path);
    std::string clipboard_text();
}

class FontManager {
public:
    TTF_Font* font(int size, bool bold=false, bool mono=false);
    void render(SDL_Renderer* r, const std::string& text, int x, int y, SDL_Color color,
                int size = 13, bool bold = false, int max_width = -1);
    void render_alpha(SDL_Renderer* r, const std::string& text, int x, int y, SDL_Color color,
                      int size = 13, bool bold = false, int max_width = -1);
    void measure(const std::string& text, int size, bool bold, int& out_w, int& out_h);
    void shutdown();
private:
    bool use_alpha_ = false;
    std::unordered_map<std::string, TTF_Font*> cache_;
    struct CachedText { SDL_Texture* tex = nullptr; int w = 0, h = 0; };
    std::unordered_map<std::string, CachedText> text_cache_;
    static constexpr size_t TEXT_CACHE_CAP = 1500;
    std::string pick_name(bool bold, bool mono);
};
extern FontManager g_fonts;

class AudioEngine {
public:
    bool init();
    void shutdown();
    bool load_file  (const std::string& path);
    bool load_memory(const std::vector<uint8_t>& data);
    void play(double start_seconds = 0.0);
    void pause();
    void resume();
    void stop();
    void unload();
    bool is_playing();
    bool is_paused() const { return paused_.load(); }
    void set_volume(float v);
    float get_volume() const { return volume_.load(); }
    double get_position() const;
    double get_duration() const { return duration_; }
    void set_position(double s);
private:
    Mix_Music* music_ = nullptr;
    std::atomic<float>  volume_{0.75f};
    std::atomic<bool>   paused_{false};
    std::atomic<bool>   playing_{false};
    double duration_ = 0.0;
    double start_offset_ = 0.0;
    mutable double current_track_position_hack_ = 0.0;
    std::chrono::steady_clock::time_point start_tp_{};
    std::mutex lock_;
};

class Metadata {
public:
    static MetadataResult read(const std::string& path);
    static bool video_size(const std::string& path, int& w, int& h);
    static std::vector<uint8_t> read_cover(const std::string& path);
    static SDL_Texture* read_cover_texture(SDL_Renderer* r, const std::string& path);
};

class MusicLibrary {
public:
    MusicLibrary();
    ~MusicLibrary();
    std::string base_path;
    std::vector<Artist> artists;
    int total_tracks = 0;
    std::unordered_map<std::string, std::vector<Track>> track_cache_;
    std::unordered_map<std::string, SDL_Texture*> album_art_cache_;
    std::unordered_map<std::string, double> album_art_retry_after_;
    std::unordered_map<std::string, MetadataResult> metadata_cache_;
    std::mutex metadata_mutex_;
    std::thread cache_save_thread_;
    fs::path cache_file_;
    fs::path exclude_root_;
    void prune_excluded();
    static const std::set<std::string> SUPPORTED_EXTS;
    bool select_and_update_path(SDL_Window* parent = nullptr);
    std::vector<Track>  scan_directory(const std::string& dir, bool recursive = true,
                                       bool* scan_ok = nullptr);
    bool rebuild(const std::vector<std::string>& folders,
                 const std::vector<std::string>& excluded_folders,
                 bool include_root, bool recursive, int grouping);
    std::vector<Artist> organize_by_artist(const std::vector<Track>& files);
    void load_cache();
    void save_cache();
    std::string   get_cache_key(const std::string& path) const;
    int           extract_track_from_filename(const std::string& name) const;
    MetadataResult get_file_metadata(const std::string& path);
    SDL_Texture*   get_album_art(SDL_Renderer* r, const std::string& path);
    SDL_Texture*   get_folder_cover(SDL_Renderer* r, const std::string& path);
    int64_t get_file_size(const std::string& path) const;
    std::vector<Track>& get_files_in_artist(int idx);
    Track&  lazy_load_metadata(Track& t);
    std::vector<Track> search(const std::string& query);
};

std::vector<Track> search_youtube(const std::string& query, int limit = 20);

class YouTubePlayer {
public:
    explicit YouTubePlayer(float volume = 0.75f);
    ~YouTubePlayer();
    void set_download_folder(const std::string& folder);
    const fs::path& download_folder() const { return download_folder_; }
    void set_cookies_path(const std::string& p) { cookies_path_ = p; }
    const std::string& cookies_path() const { return cookies_path_; }
    bool play(const std::string& url, double duration = 0,
              const std::string& title = "Unknown",
              const std::string& uploader = "Unknown");
    void pause();
    void resume();
    void stop();
    void set_volume(float v);
    bool is_playing() const { return is_playing_.load(); }
    bool is_paused()  const { return is_paused_.load(); }
    double get_position() const;
    double get_duration() const { return duration_; }
    void  set_position(double seconds);
    std::atomic<bool> track_ended{false};
    void set_app(class App* a) { app_ = a; }
    static fs::path download_audio_sync(const std::string& url,
                                        const std::string& cookies_path,
                                        const fs::path& out_no_ext);
    static fs::path download_video_sync(const std::string& url,
                                        const std::string& cookies_path,
                                        const fs::path& out_no_ext);
private:
    void download_and_play_thread();
    void cleanup_temp();
    bool download_via_ytdlp(const fs::path& out_no_ext);
    float volume_ = 0.75f;
    std::string url_, title_, uploader_;
    double duration_ = 0.0;
    fs::path temp_file_, download_folder_;
    std::string cookies_path_;
    std::atomic<bool> is_playing_{false};
    std::atomic<bool> is_paused_{false};
    std::atomic<bool> stop_requested_{false};
    std::mutex lock_;
    std::thread worker_;
    std::chrono::steady_clock::time_point start_tp_{};
    double paused_at_ = 0.0;
    class App* app_ = nullptr;
};

class VideoPlayer {
public:
    VideoPlayer();
    ~VideoPlayer();
    bool start(const std::string& ffmpeg_exe, const std::string& path,
               int out_w, int out_h, int fps = 30,
               double start_offset_seconds = 0.0,
               std::function<double()> audio_pos_fn = nullptr);
    void stop();
    bool is_running() const { return running_.load(); }
    bool is_paused()  const { return paused_.load(); }
    void set_paused(bool p) { paused_.store(p); }
    bool first_frame_ready() const { return first_frame_ready_.load(); }
    void begin_streaming() { streaming_started_.store(true); }
    SDL_Texture* get_texture(SDL_Renderer* r);
    static bool extract_audio(const std::string& ffmpeg_exe,
                              const std::string& in_video,
                              const std::string& out_mp3);
private:
    void worker();
#ifdef _WIN32
    void* proc_ = nullptr;
    void* pipe_ = nullptr;
#endif
    std::atomic<bool> running_{false};
    std::atomic<bool> stop_{false};
    std::atomic<bool> paused_{false};
    std::atomic<bool> first_frame_ready_{false};
    std::atomic<bool> streaming_started_{false};
    std::thread th_;
    int out_w_ = 350, out_h_ = 350, fps_ = 30;
    double start_offset_ = 0.0;
    std::function<double()> audio_pos_fn_;
    std::mutex frame_mutex_;
    std::vector<uint8_t> pending_frame_;
    bool frame_ready_ = false;
    SDL_Texture* tex_ = nullptr;
    int tex_w_ = 0, tex_h_ = 0;
    std::string ffmpeg_, path_;
};

class DiscordRPC {
public:
    explicit DiscordRPC(const std::string& client_id = "1472951903636947150");
    ~DiscordRPC();
    bool connect();
    void close();
    bool is_connected() const { return connected_; }
    void update(const std::string& song, const std::string& artist,
                bool is_paused, double position, double duration,
                double volume = -1, int artist_track_count = -1,
                const std::string& lyric_line = "");
    void set_lyric_line(const std::string& lyric);
    void set_editing(bool editing, const std::string& song = "",
                     const std::string& artist = "", int line = 0, int char_count = 0);
    void set_idle();
    bool lyric_mode = true;
    bool editing = false;
    std::string current_lyric;
    std::string current_song;
private:
    std::string build_playback_json();
    std::string build_editing_json();
    void send_payload(const std::string& json);
    void send_handshake();
    void pop_user_response();
    std::string client_id_;
    bool connected_ = false;
    void* pipe_ = nullptr;
    uint64_t start_time_ = 0;
    double last_update_ = 0.0;
    double cooldown_ = 8.0;
    std::string last_song_, last_artist_;
    bool   last_paused_ = false;
    double last_position_ = 0, last_duration_ = 0;
    double last_volume_ = -1;
    int    last_track_count_ = -1;
    std::string edit_song_, edit_artist_;
    int edit_line_ = 0, edit_char_count_ = 0;
};

struct ClickParticle {
    float x, y, vx, vy, life, decay;
    int size;
    SDL_Color color;
    ClickParticle(float x, float y, SDL_Color c);
    bool update();
    void draw(SDL_Renderer*);
};

struct ASCIIClickParticle {
    float x, y, vx, vy, life, decay;
    int size;
    SDL_Color color;
    char ch;
    ASCIIClickParticle(float x, float y);
    bool update();
    void draw(SDL_Renderer*);
};

struct ASCIISparkle {
    struct P {
        float x, y, vx, vy;
        float life, lifetime, phase, twinkle_speed, radius;
        SDL_Color color;
    };
    float x, y, width, height;
    std::vector<P> particles;
    int max_particles = 18;
    ASCIISparkle(float x, float y, float w, float h);
    void update(float dt);
    void draw(SDL_Renderer*);
};

Mix_Chunk* generate_click_sound();

class WatchdogsVisualizer {
public:
    WatchdogsVisualizer(int width, int height);
    ~WatchdogsVisualizer();
    void cycle_variant(bool clicked = false);
    void update_auto_cycle();
    void reset_cycle_timer();
    void set_fps_limit(int fps);
    void set_audio_level(float level, float bass_level);
    void set_audio_bands(float bass, float mid, float treble);
    void draw(SDL_Renderer* r, SDL_Rect rect);
    bool auto_cycle = true;
    double auto_cycle_speed = 10.0;
    float opacity = 1.0f;
    float sensitivity = 1.0f;
    bool scanlines = true;
    bool show_logo = true;
    struct Impl;
private:
    std::unique_ptr<Impl> impl_;
};

class BootScreen {
public:
    BootScreen(SDL_Renderer* r, int w, int h);
    ~BootScreen();
    bool draw();
    void set_duration(double s) { duration_ = s; }
    struct Impl;
private:
    std::unique_ptr<Impl> impl_;
    SDL_Renderer* r_;
    int w_, h_;
    double duration_ = 3.0;
};

struct LyricsWord { double t = 0.0; int start = 0; int len = 0; };
struct LyricsLine {
    bool has_timestamp = false; double timestamp = 0.0; std::string text;
    std::vector<LyricsWord> words;
};
struct LyricsConfig {
    // legacy geometry, kept so old config files still load
    int x = 10, y = 11, width = 300, height = 300;
    std::string font_family = "Arial";

    // layout
    std::string alignment = "center";
    int anchor = 50;            // vertical position of the current line, percent
    int panel_inset = 0;
    int pad_x = 16, pad_y = 12;
    int line_gap = 8;
    int blank_height = 60;      // percent of a normal line

    // typography
    int font_size = 18;
    int current_scale = 125;    // percent
    int letter_spacing = 0;
    int text_case = 0;          // 0 normal, 1 UPPER, 2 lower
    bool bold_all = false;
    bool bold_current = true;

    // colors
    SDL_Color current_line_color  = {0xb0,0x64,0xfa,255};
    SDL_Color upcoming_line_color = {0xdc,0xdc,0xe8,255};
    SDL_Color past_line_color     = {0x96,0x96,0xaa,255};
    SDL_Color background_color    = {0x16,0x16,0x22,255};
    SDL_Color gradient_color      = {0x00,0x00,0x00,255};
    SDL_Color shadow_color        = {0,0,0,255};
    SDL_Color outline_color       = {0,0,0,255};
    SDL_Color glow_color          = {0xb0,0x64,0xfa,255};
    SDL_Color border_color        = {0xb0,0x64,0xfa,255};

    // opacity and fade
    int text_opacity = 100;
    int past_opacity = 55;
    int fade_per_line = 18;
    int min_opacity = 25;
    int edge_fade = 48;

    // background panel
    int  background_opacity = 140;   // 0..255
    bool bg_gradient = false;
    int  corner_radius = 10;
    int  border_width = 0;
    int  media_dim = 24;             // percent of black over the cover/video

    // effects
    bool show_shadow = true;
    int  shadow_offset = 2;
    int  shadow_opacity = 80;
    int  outline_width = 0;
    int  glow_radius = 0;
    int  glow_opacity = 60;
    bool glow_match = true;
    int  highlight_mode = 1;         // 0 off, 1 sweep, 2 letters, 3 words
    bool rainbow = false;
    int  rainbow_speed = 30;
    bool dynamic_color = false;      // flashes brighter on the beat
    int  pulse = 0;
    int  wave = 0;
    int  focus_shift = 0;
    int  inactive_scale = 100;       // percent size of non-active lines
    int  active_spread = 0;          // px pushed away from the active line
    bool current_pill = false;       // rounded highlight behind the active line
    int  pill_opacity = 22;
    int  pill_pad = 8;

    // animation and behaviour
    bool smooth_scroll = true;
    int  scroll_speed = 10;
    int  anim_speed = 12;
    bool auto_scroll = true;
    bool show_hint = true;
    bool dynamic_shadow = true;      // legacy

    void reset() { *this = LyricsConfig(); }
    void load(const std::string& path);
    void save(const std::string& path);
};

struct LyricsRenderState {
    std::vector<float> act;
    std::vector<std::vector<std::string>> wrapped;
    std::vector<int> ypos, heights;
    int total_h = 0;
    uint64_t key = 0;
    float scroll_y = 0;
    bool scroll_init = false;
    float bass = 0;
    double last_t = 0;
};

class LyricsEditor {
public:
    explicit LyricsEditor(class App* app);
    ~LyricsEditor();
    struct Impl;
    struct SearchHit {
        std::string source, title, content;
        bool synced = false;
        bool is_local = false;
        std::string local_path;
    };
    bool editor_open = false;
    bool search_open = false;
    bool options_open = false;
    LyricsConfig config;
    void toggle();
    void open_editor();
    void close_editor();
    void open_search(const Track* track = nullptr);
    void close_search();
    void open_options();
    void add_timestamp();
    void add_word_timestamp();
    void wrap_melroms();
    void dedupe_lyrics();
    void load_current_lyrics();
    void update();
    bool running() const { return editor_open; }
    void draw_overlay(SDL_Renderer*, SDL_Rect overlay_rect, SDL_Texture* album_art);
    void draw_preview(SDL_Renderer*, SDL_Rect rc);
    void save_config() { config.save(config_path_); }
    bool animating() const { return !lyrics_.empty(); }
    void draw_editor(SDL_Renderer*, int win_w, int win_h);
    void draw_search(SDL_Renderer*, int win_w, int win_h);
    void draw_options(SDL_Renderer*, int win_w, int win_h);
    const std::vector<LyricsLine>& get_lyrics_for_display() const { return lyrics_; }
    int current_line() const { return current_line_; }
    bool handle_event(const SDL_Event& e, int win_w, int win_h);
    void on_text_input(const std::string& utf8);
    void scroll_manual(int delta);
    bool has_timestamps() const;
    void flush_now();
    void perform_search(const std::string& artist, const std::string& song);
    void load_search_hit(int idx);
private:
    std::unique_ptr<Impl> impl_;
    class App* app_;
    std::vector<LyricsLine> lyrics_;
    int current_line_ = -1;
    LyricsRenderState state_, preview_state_;
    void render_lyrics(SDL_Renderer*, SDL_Rect rc, const std::vector<LyricsLine>& lines,
                       int cur, double pos, bool timed, LyricsRenderState& S, bool interactive);
    std::string config_path_;
    std::string last_track_;
    void parse_content(const std::string& content);
    void parse_lrc_file(const std::string& path);
    void parse_txt_file(const std::string& path);
    bool load_lyrics_for_track(const std::string& path);
    void save_lyrics(bool silent = false);
    void auto_save();
    void sync_lyrics_from_text();
    fs::path lyrics_folder();
    void update_current_line(double pos);
    void push_rpc_editing(bool editing);
    std::vector<SearchHit> search_local_files(const std::string& query);
    std::string track_hash_for_path(const std::string& path);
    bool file_belongs_to_track(const std::string& lyric_path, const std::string& track_path);
};

class PropertiesEditor {
public:
    PropertiesEditor();
    ~PropertiesEditor();
    struct Impl;
    struct Field { std::string label, key, value; };
    void open(const std::string& file_path);
    void close();
    bool is_open() const { return open_; }
    const std::string& current_file() const { return file_path_; }
    void draw(SDL_Renderer*, int win_w, int win_h);
    bool handle_event(const SDL_Event& e, int win_w, int win_h);
    void on_text_input(const std::string& utf8);
private:
    std::unique_ptr<Impl> impl_;
    bool open_ = false;
    std::string file_path_;
};

class PlaylistDownloader {
public:
    explicit PlaylistDownloader(class App* app);
    ~PlaylistDownloader();
    bool is_open() const { return open_; }
    void open();
    void open_with_url(const std::string& url);
    void close();
    void toggle() { if (open_) close(); else open(); }
    void update();
    void draw(SDL_Renderer* r, int win_w, int win_h);
    bool handle_event(const SDL_Event& e, int win_w, int win_h);
    bool running() const;
    void refresh_library();
    void queue_track(Track t, bool play_immediately = false);
    struct Impl;
private:
    std::unique_ptr<Impl> impl_;
    class App* app_ = nullptr;
    bool open_ = false;
    std::thread worker_;
    std::atomic<bool> running_{false};
    std::atomic<bool> cancel_{false};
#ifdef _WIN32
    std::atomic<void*> process_handle_{nullptr};
#endif
    std::thread track_worker_;
    std::atomic<bool> track_worker_active_{false};
    void start_download();
    void cancel_download();
    void download_thread_main(std::string url, std::string out_dir, int quality);
    void track_worker_loop();
    void download_one_track(Track t);
    void merge_downloaded_into_library();
};

enum PanelId { PN_ARTISTS = 0, PN_FILES, PN_MEDIA, PN_VIS, PN_RECS, PN_LYRICS, PN_COUNT };

class Preferences {
public:
    struct Keybind { int key = 0; int mods = 0; bool used = false; };
    // Panel layout: rects are fractions of the area below the menu bar
    bool layout_custom = false;
    bool layout_snap = true;
    bool lyrics_detached = false;
    float panel_rect[PN_COUNT][4] = {};
    bool panel_hidden[PN_COUNT] = {};
    bool visible = false;
    bool restart_required = false;
    std::string awaiting_action;
    std::unordered_map<std::string, Keybind> keybinds;
    std::string config_path;
    std::string library_path;
    std::vector<std::string> library_folders;
    std::vector<std::string> library_excluded_folders;
    bool library_include_root = true;
    bool library_recursive = true;
    int library_grouping = 0;
    std::string yt_folder;
    std::string cookies_path;
    int visualizer_fps = 60;
    int art_opacity = 100;
    int video_opacity = 100;
    int art_dim = 15;
    int vis_opacity = 100;
    int vis_sensitivity = 100;
    bool vis_scanlines = true;
    bool vis_logo = true;
    bool vis_auto_cycle = true;
    int vis_cycle_seconds = 10;   // 0 = never auto-cycle
    int click_volume = 100;
    bool ui_auto_scale = true;
    int ui_scale = 100;
    bool vis_background = false;  // visualizer drawn behind the file list
    int vis_bg_opacity = 60;
    int seek_style = 0;           // 0 wave, 1 plain bar
    int seek_amp = 60, seek_speed = 50, seek_height = 16;
    bool seek_react = true;
    bool seek_custom_colors = false;
    int seek_rgb_a = 0x7289DA, seek_rgb_b = 0xB064FA;
    int vol_style = 0;            // 0 wave, 1 plain bar
    int vol_width = 100;
    bool show_timer = true, show_volume = true, show_skip = true;
    int timer_size = 12;
    int btn_scale = 100;
    bool ui_anim = true;
    int ui_anim_speed = 50;
    void load_config();
    void save_config();
    void set_defaults();
    std::string key_name(const Keybind&) const;
    bool matches(const std::string& action, int key, int mods) const;
    std::unordered_map<std::string, SDL_Rect> click_rects;
    SDL_Rect rect{};
    SDL_Rect cookies_btn_rect{};
};

struct SettingsInput {
    int  tab = 0;
    float scroll[8] = {0, 0, 0, 0, 0, 0, 0, 0};
    bool down = false, pressed = false;
    float wheel = 0;
    int  active_id = -1;
    int  open_color_id = -1;
    float hsv[3] = {0, 0, 0};
    bool save_prefs = false, save_lyrics = false;
    std::string pending;
    std::string library_status;
};

class App {
public:
    struct RecJob {
        std::string key, seed_id, artist, title;
        bool append = false;
        int known = 0;
        std::vector<std::string> known_ids;
    };
    App();
    ~App();
    void run();

    SDL_Window*   window   = nullptr;
    SDL_Renderer* renderer = nullptr;
    int win_w = 1200, win_h = 800;
    bool running = true;
    bool needs_redraw = true;

    MusicLibrary  library;
    AudioEngine   audio;
    DSPEngine     dsp;
    YouTubePlayer youtube;
    VideoPlayer   video;
    DiscordRPC*   discord = nullptr;
    LyricsEditor* lyrics  = nullptr;
    PlaylistDownloader* playlist_dl = nullptr;
    PropertiesEditor properties;
    Preferences   prefs;
    WatchdogsVisualizer* visualizer = nullptr;
    BootScreen*   loader = nullptr;


    bool show_dsp_panel = false;
    int  dsp_drag_slider = -1;
    int  dsp_chain_scroll_ = 0;
    SDL_Rect dsp_panel_rect{};
    int  dsp_selected_proc_ = -1;
    bool show_dsp_add_menu_ = false;
    int  dsp_add_menu_x_ = 0;
    int  dsp_add_menu_y_ = 0;
    std::string dsp_loaded_preset_name_;
    int         dsp_preset_mapped_count_ = 0;
    std::string dsp_preset_note_;
    double      dsp_preset_toast_until_ = 0.0;
    std::vector<std::pair<std::string,
                          std::function<std::shared_ptr<DSPProcessor>()>>> dsp_plugin_menu_;

    DeezerClient deezer_client_;
    std::thread deezer_preview_worker_;
    std::atomic<bool> deezer_preview_cancel_{false};
    std::atomic<bool> deezer_preview_ready_{false};
    bool deezer_preview_loaded_ = false;
    std::vector<uint8_t> deezer_preview_bytes_;
    std::string deezer_preview_error_;
    Track deezer_preview_track_;
    float volume = 0.75f;
    bool  is_muted = false;
    bool  is_paused = false;
    bool  is_skipping = false;
    bool  is_loading = true;
    bool  visualizer_enabled = true;
    std::string current_track;
    int         current_track_index = -1;
    double      track_length = 0;
    double      current_track_position = 0;
    double      audio_start_time = 0;
    double      audio_paused_pos = 0;
    double      last_seek_time = 0;
    bool        audio_was_playing_ = false;
    double      last_track_end_time_ = 0;
    std::string current_track_type = "audio";
    std::string current_track_title  = "Unknown";
    std::string current_track_uploader = "Unknown";
    std::string current_video_id;
    SDL_Texture* current_album_art = nullptr;
    std::string current_extracted_audio_;

    int  selected_artist_idx = 0;
    int  scroll_offset = 0;
    int  artist_scroll_offset = 0;
    int  max_visible_artists = 0;
    bool show_search = false;
    std::string search_query;
    std::unordered_map<std::string, std::vector<Track>> search_cache;
    std::vector<Track> search_results_cache;
    bool return_to_library = false;
    std::string pending_search;
    double last_search_time = 0;
    double search_delay = 0.3;

    std::mutex  yt_search_mutex_;
    std::vector<Track> yt_search_new_results_;
    std::string yt_search_query_;
    std::atomic<uint64_t> yt_search_gen_{0};
    std::unordered_map<std::string, int> yt_result_limits_;
    std::mutex deezer_search_mutex_;
    std::vector<std::pair<std::thread, std::shared_ptr<std::atomic<bool>>>> deezer_search_threads_;
    std::atomic<uint64_t> deezer_search_gen_{0};
    std::string deezer_search_query_;
    std::string deezer_search_error_;
    std::vector<Track> deezer_search_results_;

    std::atomic<uint64_t> metadata_prefetch_gen_{0};
    std::atomic<bool>     metadata_prefetch_done_{false};
    int                   metadata_prefetch_artist_ = -1;
    std::vector<std::thread> metadata_prefetch_threads_;

    std::mutex        dl_queue_mutex_;
    std::vector<Track> dl_queue_ready_;
    std::atomic<int>  dl_in_flight_{0};
    int               dl_uid_counter_ = 0;

    bool show_preferences = false;
    bool show_context_menu = false;
    std::pair<int,int> context_menu_pos{0,0};
    Track context_menu_track;
    bool has_context_track = false;
    std::vector<std::pair<std::string,std::string>> context_menu_options;
    bool show_lyrics_overlay = true;
    bool show_video_in_art_ = true;
    bool audio_pause_for_video_ = false;
    double audio_pause_started_ = 0.0;
    bool show_lyrics_context_menu = false;
    std::pair<int,int> lyrics_context_menu_pos{0,0};
    std::vector<std::pair<std::string,std::string>> lyrics_context_menu_options;
    int  lyrics_scroll_offset = 0;
    std::string sort_column;
    bool sort_reverse = false;

    std::vector<ListColumn> list_columns;
    int  column_drag_idx = -1;
    int  column_drag_start_mx = 0;
    int  column_drag_start_w = 0;
    bool show_column_menu = false;
    std::pair<int,int> column_menu_pos{0,0};

    bool show_recommendations = false;
    int  recommendations_width = 0;
    std::vector<Track> recommended_videos;
    bool recommendations_loaded = false;
    bool autoplay = false;
    std::mutex recommendations_mutex_;
    std::vector<Track> recommendations_pending_;
    std::string recommendations_pending_for_;
    bool recommendations_pending_loaded_ = false;
    std::atomic<bool> recommendations_pending_ready_{false};
    std::thread recommendations_worker_;
    std::atomic<bool> recommendations_worker_done_{true};

    std::string rec_seed_key_, rec_seed_id_;
    std::string recommendations_pending_seed_id_;
    bool recommendations_pending_append_ = false;
    int  rec_current_idx_ = -1;
    float rec_scroll_ = 0.0f;
    bool rec_exhausted_ = false;
    bool rec_wait_next_ = false;
    std::atomic<bool> rec_loading_{false};
    bool playing_from_rec_ = false;
    bool rec_job_queued_ = false;
    RecJob rec_queued_job_;
    SDL_Rect rec_list_rect_{};
    std::string current_track_artist_;

    std::deque<Track> play_history_;
    std::vector<Track> history_forward_;
    int history_nav_ = 0;
    static constexpr size_t HISTORY_MAX = 15;

    bool swap_panes_ = false;
    SDL_Rect swap_button_rect_{};
    SDL_Rect left_bottom_rect_{};
    SDL_Rect file_list_rect_{};
    SDL_Rect media_rect_{};
    SDL_Rect media_box_rect_{};
    int video_src_w_ = 0, video_src_h_ = 0;
    int video_out_w_ = 350, video_out_h_ = 350;
    std::string video_probe_path_;

    std::vector<Track> play_queue;
    int current_queue_index = -1;

    std::vector<ClickParticle>      particles;
    std::vector<ASCIIClickParticle> ascii_particles;
    std::unique_ptr<ASCIISparkle>   sidebar_sparkle;
    std::unique_ptr<ASCIISparkle>   title_sparkle;
    double last_particle_update = 0;
    double particle_update_interval = 0.033;
    double last_sparkle_update = 0;
    double sparkle_update_interval = 1.0 / 30.0;
    Mix_Chunk* click_sound = nullptr;

    SDL_Rect seek_bar_rect{};
    SDL_Rect recommendations_button_rect{};
    SDL_Rect autoplay_button_rect{};
    SDL_Rect refresh_button_rect{};
    SDL_Rect prefs_rect{};
    SettingsInput sui_;
    SDL_Rect album_art_rect_{};
    SDL_Rect artist_rect_{}, vis_rect_{}, recs_rect_{}, lyrics_rect_{};
    bool layout_edit_ = false;
    bool layout_snapshot_pending_ = false;
    std::vector<int> panel_order_{PN_ARTISTS, PN_FILES, PN_RECS, PN_VIS, PN_MEDIA, PN_LYRICS};
    int layout_active_ = -1;
    int layout_mode_ = 0;            // 0 none, 1..15 resize edge bits (L,R,T,B), 16 move
    int layout_grab_x_ = 0, layout_grab_y_ = 0;
    SDL_Rect layout_grab_rect_{};
    struct LayoutButton { SDL_Rect r; std::string id; std::string label; bool on; };
    std::vector<LayoutButton> layout_buttons_;
    int sidebar_width_ = 350;
    int sidebar_user_w_ = 0;
    bool sidebar_drag_ = false;
    int visualizer_height_ = 200;
    int menu_height_ = 28;
    std::unordered_map<std::string, SDL_Rect> ctrl_rects;
    bool seek_dragging = false;

    std::vector<std::pair<std::string, std::function<void()>>> menus;

    double last_discord_update = 0;
    std::string last_rpc_lyric;
    std::unordered_map<std::string, SDL_Texture*> youtube_thumb_cache;
    std::unordered_map<std::string, std::vector<uint8_t>> youtube_thumb_pending_;
    std::mutex youtube_thumb_mutex_;
    double last_click_time = 0;
    int    click_target = -1;

    std::queue<std::string> error_queue;
    std::mutex error_mutex;

    std::vector<Track> current_files_cache_;
    bool current_files_cache_valid_ = false;
    std::vector<Track>* current_files_cache_ptr_ = nullptr;

    double last_activity_time = 0;
    bool hotkeys_registered = false;

    void handle_events();
    void update(double dt);
    void draw();

    void draw_menu_bar();
    void update_ui_scale();
    void draw_artist_sidebar(SDL_Rect);
    void draw_main_file_list(SDL_Rect);
    void draw_recommendations_panel(SDL_Rect);
    void draw_context_menu();
    void draw_lyrics_context_menu();
    void draw_column_menu();
    void draw_preferences();
    void open_settings(int tab = -1);
    void close_settings();
    bool settings_handle_event(const SDL_Event& e);
    void run_settings_action();
    void refresh_library_view();
    void apply_prefs();
    void draw_dsp_panel();
    void draw_dsp_add_menu();
    void draw_text(const std::string& text, int x, int y,
                   SDL_Color color = THEME.text, bool bold = false, int max_width = -1);

    void play_file(Track file_dict, int index = -1, bool fetch_recs = false);
    void play_next_track();
    void play_previous_track();
    void stop_playback();
    void set_track_position(double seconds);
    void skip_seconds(double seconds);
    void toggle_play_pause();

    void add_to_queue(const Track&);
    void play_next_in_queue();

    void toggle_search();
    void perform_search();
    void load_more_youtube_results();
    void handle_search_input(const SDL_Event& e);
    void check_pending_search();
    void paste_from_clipboard();
    void clear_search();

    void fetch_recommendations(RecJob job);
    void submit_rec_job(RecJob job);
    void ensure_recommendations();
    void request_more_recommendations();
    void play_rec(int idx);
    void on_track_started(const Track& f);
    void push_history(const Track& f);
    void load_history_from_logs();
    bool start_video(const std::string& path, double offset);
    bool file_list_hit(int mx, int my, int& idx);
    void toggle_swap_panes();
    void layout_toggle_edit();
    void layout_reset();
    void layout_store_defaults(const SDL_Rect defs[PN_COUNT], int body_y, int body_w, int body_h);
    SDL_Rect layout_resolve(int id, int body_y, int body_w, int body_h) const;
    bool panel_visible(int id) const;
    int  panel_at(int mx, int my) const;
    bool layout_handle_event(const SDL_Event& e);
    void draw_layout_overlay();
    void toggle_recommendations();
    void toggle_autoplay();
    void select_cookies();
    SDL_Texture* get_youtube_thumb(const std::string& video_id, const std::string& thumb_url);
    void fetch_youtube_thumb_async(const std::string& video_id, const std::string& thumb_url);

    void update_discord(Track* file_dict = nullptr, double position = -1);
    void update_discord_for_youtube(const std::string& song = "", const std::string& artist = "");

    std::vector<Track>& get_current_files();
    void invalidate_current_files();
    void sort_files_inplace(std::vector<Track>& files, const std::string& column, bool reverse);
    void start_metadata_prefetch();
    void download_and_queue(Track t);
    void add_downloaded_to_library(const Track& t);
    void initialize_columns();
    void load_columns();
    void save_columns();

    void setup_default_dsp_chain();

    void spawn_click_effect(int x, int y, SDL_Color color = THEME.accent);
    bool find_and_scroll_to_track(const std::string& path);
    void show_download_error(const std::string& msg);
    void process_error_queue();
    bool lyrics_have_timestamps(const std::vector<LyricsLine>& l) const;

    void register_global_hotkeys();
    void unregister_global_hotkeys();
};

extern SDL_Window*   g_window;
extern SDL_Renderer* g_renderer;