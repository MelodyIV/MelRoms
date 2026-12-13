// Settings window: immediate-mode widgets, tabbed layout, live lyrics preview.
#include "melroms.h"

// The settings window uses a flat, square look: no rounded corners anywhere.
static inline void flat_rr(SDL_Renderer* r, SDL_Rect rc, int, SDL_Color c) { draw_fill_rect(r, rc, c); }
#define draw_rounded_rect(...) flat_rr(__VA_ARGS__)

namespace {

// Refreshed from THEME every frame so the window follows the app's colours.
SDL_Color kAccent   = {114, 137, 218, 255};
SDL_Color kRowBg    = {18, 18, 28, 255};
SDL_Color kRowHover = {30, 30, 46, 255};
SDL_Color kDim      = {130, 130, 150, 255};

SDL_Color tint(SDL_Color base, SDL_Color over, float t) {
    return {(Uint8)(base.r + (over.r - base.r) * t), (Uint8)(base.g + (over.g - base.g) * t),
            (Uint8)(base.b + (over.b - base.b) * t), 255};
}
SDL_Color pcol(SDL_Color a, SDL_Color b, float phase) {
    float k = 0.5f + 0.5f * std::sin(SDL_GetTicks() / 1000.0f * 2.0f + phase);
    return tint(a, b, k);
}
void refresh_palette() {
    kAccent   = THEME.blurple;
    kRowBg    = tint(THEME.list_bg, THEME.blurple, 0.07f);
    kRowHover = tint(THEME.list_bg, THEME.blurple, 0.20f);
    kDim      = tint(THEME.text_dim, THEME.text, 0.35f);
}

struct UI {
    SDL_Renderer* r;
    SettingsInput& s;
    Preferences& prefs;
    SDL_Rect vp;
    int x, y, w;
    int mx = 0, my = 0;
    int id = 0;
    bool changed = false;

    bool in_vp() const {
        return mx >= vp.x && mx < vp.x + vp.w && my >= vp.y && my < vp.y + vp.h;
    }
    bool hit(SDL_Rect rc) const {
        return in_vp() && mx >= rc.x && mx < rc.x + rc.w && my >= rc.y && my < rc.y + rc.h;
    }
    bool click(SDL_Rect rc) {
        if (s.pressed && hit(rc)) { s.pressed = false; return true; }
        return false;
    }
    int ctrl_x() const { return x + (int)(w * 0.42f); }
};

void text(UI& u, const std::string& t, int x, int y, SDL_Color c,
          int size = 13, bool bold = false, int max_w = -1) {
    g_fonts.render(u.r, t, x, y, c, size, bold, max_w);
}

void text_right(UI& u, const std::string& t, int rx, int y, SDL_Color c, int size = 13) {
    int tw = 0, th = 0;
    g_fonts.measure(t, size, false, tw, th);
    g_fonts.render(u.r, t, rx - tw, y, c, size, false);
}

void rgb_to_hsv(SDL_Color c, float out[3]) {
    float r = c.r / 255.f, g = c.g / 255.f, b = c.b / 255.f;
    float mx = std::max({r, g, b}), mn = std::min({r, g, b}), d = mx - mn;
    float h = 0;
    if (d > 1e-5f) {
        if (mx == r)      h = std::fmod((g - b) / d, 6.f);
        else if (mx == g) h = (b - r) / d + 2.f;
        else              h = (r - g) / d + 4.f;
        h /= 6.f;
        if (h < 0) h += 1.f;
    }
    out[0] = h;
    out[1] = mx > 1e-5f ? d / mx : 0.f;
    out[2] = mx;
}

void header(UI& u, const char* title, bool first = false) {
    if (!first) u.y += 16;
    SDL_Rect bar = {u.x, u.y, u.w, 22};
    draw_fill_rect(u.r, bar, tint(THEME.list_bg, THEME.blurple, 0.16f));
    draw_fill_rect(u.r, {bar.x, bar.y, 3, bar.h}, pcol(THEME.nowplaying, THEME.blurple, u.y * 0.02f));
    text(u, title, u.x + 12, u.y + 4, THEME.col_album, 12, true);
    u.y += 22;
}

void note(UI& u, const std::string& t) {
    text(u, t, u.x + 2, u.y + 5, kDim, 12, false, u.w);
    u.y += 24;
}

void row_bg(UI& u, SDL_Rect row) {
    bool hov = u.hit(row);
    draw_fill_rect(u.r, row, hov ? kRowHover : kRowBg);
    draw_fill_rect(u.r, {row.x, row.y + row.h - 1, row.w, 1}, THEME.row_line);
    if (hov) draw_fill_rect(u.r, {row.x, row.y, 2, row.h - 1}, pcol(THEME.nowplaying, THEME.blurple, row.y * 0.02f));
}

bool slider(UI& u, const char* label, int& v, int lo, int hi, const char* suffix = "") {
    int id = ++u.id;
    SDL_Rect row = {u.x, u.y, u.w, 30};
    row_bg(u, row);
    text(u, label, u.x + 12, u.y + 7, THEME.text);
    int cx = u.ctrl_x(), cw = u.x + u.w - cx - 74;
    SDL_Rect hitr = {cx - 6, u.y + 4, cw + 12, 22};
    if (u.click(hitr)) u.s.active_id = id;
    bool ch = false;
    if (u.s.active_id == id && u.s.down) {
        float t = std::clamp((u.mx - cx) / (float)std::max(1, cw), 0.f, 1.f);
        int nv = lo + (int)std::lround(t * (hi - lo));
        if (nv != v) { v = nv; ch = true; }
    }
    float t = hi > lo ? (v - lo) / (float)(hi - lo) : 0.f;
    t = std::clamp(t, 0.f, 1.f);
    int fx = (int)(t * cw);
    draw_fill_rect(u.r, {cx, u.y + 13, cw, 3}, THEME.border);
    if (fx > 0) draw_gradient_v(u.r, {cx, u.y + 13, fx, 3}, pcol(THEME.nowplaying, kAccent, u.y * 0.02f), kAccent);
    bool active = u.s.active_id == id;
    draw_fill_rect(u.r, {cx + fx - 3, u.y + 8, 6, 13}, active ? SDL_Color{255, 255, 255, 255} : THEME.col_title);
    text_right(u, std::to_string(v) + suffix, u.x + u.w - 12, u.y + 7, THEME.text);
    u.y += 31;
    u.changed |= ch;
    return ch;
}

bool toggle(UI& u, const char* label, bool& v) {
    SDL_Rect row = {u.x, u.y, u.w, 30};
    row_bg(u, row);
    text(u, label, u.x + 12, u.y + 7, THEME.text);
    bool ch = false;
    if (u.click(row)) { v = !v; ch = true; }
    int cx = u.ctrl_x();
    SDL_Rect sw = {cx, u.y + 7, 34, 16};
    draw_fill_rect(u.r, sw, v ? pcol(kAccent, THEME.nowplaying, u.y * 0.02f) : THEME.border);
    draw_fill_rect(u.r, {v ? cx + 20 : cx + 2, u.y + 9, 12, 12}, v ? SDL_Color{255, 255, 255, 255} : THEME.text_dim);
    text(u, v ? "On" : "Off", cx + 46, u.y + 7, v ? THEME.text : kDim);
    u.y += 31;
    u.changed |= ch;
    return ch;
}

bool choice(UI& u, const char* label, int& v, const std::vector<std::string>& opts) {
    SDL_Rect row = {u.x, u.y, u.w, 30};
    row_bg(u, row);
    text(u, label, u.x + 10, u.y + 7, THEME.text);
    int cx = u.ctrl_x();
    int cw = u.x + u.w - cx - 12;
    int n = (int)opts.size();
    int sw = cw / std::max(1, n);
    bool ch = false;
    for (int i = 0; i < n; ++i) {
        SDL_Rect seg = {cx + i * sw, u.y + 4, sw - (i + 1 < n ? 1 : 0), 22};
        bool sel = (i == v);
        if (u.click(seg) && !sel) { v = i; ch = true; sel = true; }
        SDL_Color bg = sel ? kAccent : (u.hit(seg) ? tint(THEME.list_bg, THEME.blurple, 0.3f) : THEME.border);
        draw_fill_rect(u.r, seg, bg);
        int tw = 0, th = 0;
        g_fonts.measure(opts[i], 12, sel, tw, th);
        text(u, opts[i], seg.x + (seg.w - tw) / 2, seg.y + 4,
             sel ? SDL_Color{255, 255, 255, 255} : THEME.text, 12, sel);
    }
    u.y += 31;
    u.changed |= ch;
    return ch;
}

bool color_pick(UI& u, const char* label, SDL_Color& c) {
    int id = ++u.id;
    SDL_Rect row = {u.x, u.y, u.w, 30};
    row_bg(u, row);
    text(u, label, u.x + 10, u.y + 7, THEME.text);
    int cx = u.ctrl_x();
    SDL_Rect sw = {cx, u.y + 4, 64, 22};
    bool open = (u.s.open_color_id == id);
    if (u.click(row)) {
        u.s.open_color_id = open ? -1 : id;
        open = !open;
        if (open) rgb_to_hsv(c, u.s.hsv);
    }
    draw_rounded_rect(u.r, {sw.x - 1, sw.y - 1, sw.w + 2, sw.h + 2}, 5,
                      open ? SDL_Color{255, 255, 255, 255} : SDL_Color{80, 80, 105, 255});
    draw_rounded_rect(u.r, sw, 4, {c.r, c.g, c.b, 255});
    char hex[16];
    std::snprintf(hex, sizeof hex, "#%02X%02X%02X", c.r, c.g, c.b);
    text(u, hex, cx + 76, u.y + 7, kDim);
    u.y += 31;
    bool ch = false;
    if (open) {
        const int ph = 104;
        draw_rounded_rect(u.r, {u.x, u.y, u.w, ph}, 6, {12, 12, 20, 255});
        SDL_Rect sv = {cx, u.y + 4, 160, 96};
        SDL_Rect hb = {cx + 172, u.y + 4, 20, 96};
        const int cell = 8;
        for (int gy = 0; gy < sv.h; gy += cell)
            for (int gx = 0; gx < sv.w; gx += cell) {
                SDL_Color cc = hsv_to_rgb(u.s.hsv[0], gx / (float)sv.w,
                                          1.f - gy / (float)sv.h);
                draw_fill_rect(u.r, {sv.x + gx, sv.y + gy, cell, cell}, cc);
            }
        for (int gy = 0; gy < hb.h; gy += 4)
            draw_fill_rect(u.r, {hb.x, hb.y + gy, hb.w, 4}, hsv_to_rgb(gy / (float)hb.h, 1.f, 1.f));
        int idsv = 100000 + id * 3, idhue = idsv + 1;
        if (u.click(sv)) u.s.active_id = idsv;
        else if (u.click(hb)) u.s.active_id = idhue;
        if (u.s.down && u.s.active_id == idsv) {
            u.s.hsv[1] = std::clamp((u.mx - sv.x) / (float)sv.w, 0.f, 1.f);
            u.s.hsv[2] = 1.f - std::clamp((u.my - sv.y) / (float)sv.h, 0.f, 1.f);
            ch = true;
        } else if (u.s.down && u.s.active_id == idhue) {
            u.s.hsv[0] = std::clamp((u.my - hb.y) / (float)hb.h, 0.f, 0.999f);
            ch = true;
        }
        draw_outline_rect(u.r, sv, {255, 255, 255, 120}, 1);
        int kx = sv.x + (int)(u.s.hsv[1] * sv.w), ky = sv.y + (int)((1.f - u.s.hsv[2]) * sv.h);
        draw_filled_circle(u.r, kx, ky, 5, {255, 255, 255, 255});
        draw_filled_circle(u.r, kx, ky, 3, {c.r, c.g, c.b, 255});
        int hy = hb.y + (int)(u.s.hsv[0] * hb.h);
        draw_fill_rect(u.r, {hb.x - 2, hy - 1, hb.w + 4, 3}, {255, 255, 255, 255});
        if (ch) {
            SDL_Color nc = hsv_to_rgb(u.s.hsv[0], u.s.hsv[1], u.s.hsv[2]);
            c.r = nc.r; c.g = nc.g; c.b = nc.b;
        }
        static const SDL_Color pal[] = {
            {255, 70, 70, 255}, {255, 150, 50, 255}, {255, 225, 70, 255}, {90, 230, 110, 255},
            {70, 220, 220, 255}, {80, 140, 255, 255}, {176, 100, 250, 255}, {255, 110, 200, 255},
            {255, 255, 255, 255}, {200, 200, 215, 255}, {110, 110, 130, 255}, {0, 0, 0, 255}};
        int px0 = hb.x + hb.w + 16;
        for (int i = 0; i < 12; ++i) {
            SDL_Rect pr = {px0 + (i % 6) * 26, u.y + 10 + (i / 6) * 28, 22, 22};
            if (u.click(pr)) {
                c.r = pal[i].r; c.g = pal[i].g; c.b = pal[i].b;
                rgb_to_hsv(c, u.s.hsv);
                ch = true;
            }
            draw_rounded_rect(u.r, pr, 4, pal[i]);
            if (u.hit(pr)) draw_outline_rect(u.r, pr, {255, 255, 255, 255}, 1);
        }
        u.y += ph + 6;
    }
    u.changed |= ch;
    return ch;
}

bool button(UI& u, const std::string& label, int bw = 200, bool danger = false) {
    SDL_Rect b = {u.x, u.y, bw, 30};
    bool hov = u.hit(b);
    SDL_Color bg = danger ? (hov ? SDL_Color{190, 60, 70, 255} : SDL_Color{140, 40, 50, 255})
                          : (hov ? THEME.button_gradient_end : THEME.button_gradient_start);
    draw_rounded_rect(u.r, b, 6, bg);
    int tw = 0, th = 0;
    g_fonts.measure(label, 13, true, tw, th);
    text(u, label, b.x + (b.w - tw) / 2, b.y + 7, {255, 255, 255, 255}, 13, true);
    u.y += 40;
    return u.click(b);
}

bool path_row(UI& u, const char* label, const std::string& value, SDL_Color vc) {
    SDL_Rect row = {u.x, u.y, u.w, 34};
    row_bg(u, row);
    bool hov = u.hit(row);
    if (hov) draw_outline_rect(u.r, row, kAccent, 1);
    text(u, label, u.x + 10, u.y + 9, kDim, 12, true);
    int vx = u.ctrl_x() - 70;
    text(u, value, vx, u.y + 9, hov ? SDL_Color{255, 255, 255, 255} : vc, 13, false,
         u.x + u.w - vx - 80);
    text_right(u, "Browse", u.x + u.w - 10, u.y + 9, kAccent, 12);
    u.y += 35;
    return u.click(row);
}

void apply_theme_preset(int p) {
    THEME = Theme{};
    auto set = [&](SDL_Color Theme::* m, int r, int g, int b) {
        THEME.*m = SDL_Color{(Uint8)r, (Uint8)g, (Uint8)b, 255};
    };
    if (p == 1) {
        set(&Theme::bg, 0, 0, 0); set(&Theme::sidebar, 8, 8, 10); set(&Theme::list_bg, 3, 3, 5);
        set(&Theme::header_bg, 16, 16, 20); set(&Theme::menu_bg, 12, 12, 16);
        set(&Theme::border, 30, 30, 38);
    } else if (p == 2) {
        set(&Theme::bg, 6, 14, 24); set(&Theme::sidebar, 10, 24, 40); set(&Theme::list_bg, 8, 18, 32);
        set(&Theme::header_bg, 14, 34, 56); set(&Theme::menu_bg, 12, 28, 46); set(&Theme::border, 28, 56, 84);
        set(&Theme::accent, 64, 200, 255); set(&Theme::accent_light, 140, 225, 255);
        set(&Theme::nowplaying, 90, 230, 255); set(&Theme::blurple, 60, 130, 220);
        set(&Theme::sidebar_accent, 90, 190, 255);
    } else if (p == 3) {
        set(&Theme::bg, 18, 8, 14); set(&Theme::sidebar, 32, 14, 24); set(&Theme::list_bg, 24, 10, 18);
        set(&Theme::header_bg, 46, 20, 34); set(&Theme::menu_bg, 38, 16, 28); set(&Theme::border, 80, 36, 60);
        set(&Theme::accent, 255, 90, 150); set(&Theme::accent_light, 255, 170, 205);
        set(&Theme::nowplaying, 255, 150, 200); set(&Theme::blurple, 220, 100, 160);
        set(&Theme::sidebar_accent, 255, 130, 180);
    }
}

} // namespace

void App::open_settings(int tab) {
    show_preferences = true;
    prefs.visible = true;
    prefs.awaiting_action.clear();
    if (tab >= 0 && tab < 6) sui_.tab = tab;
    sui_.open_color_id = -1;
    sui_.active_id = -1;
    sui_.down = sui_.pressed = false;
    needs_redraw = true;
}

void App::close_settings() {
    if (sui_.save_prefs) prefs.save_config();
    if (sui_.save_lyrics && lyrics) lyrics->save_config();
    sui_.save_prefs = sui_.save_lyrics = false;
    show_preferences = false;
    prefs.visible = false;
    prefs.awaiting_action.clear();
    sui_.open_color_id = -1;
    sui_.active_id = -1;
    needs_redraw = true;
}

void App::apply_prefs() {
    g_click_volume = std::clamp(prefs.click_volume, 0, 100);
    if (click_sound) Mix_VolumeChunk(click_sound, g_click_volume * MIX_MAX_VOLUME / 100);
    prefs.art_opacity = std::clamp(prefs.art_opacity, 0, 100);
    prefs.video_opacity = std::clamp(prefs.video_opacity, 0, 100);
    if (!visualizer) return;
    visualizer->set_fps_limit(prefs.visualizer_fps);
    visualizer->opacity = prefs.vis_opacity / 100.0f;
    visualizer->sensitivity = prefs.vis_sensitivity / 100.0f;
    visualizer->scanlines = prefs.vis_scanlines;
    visualizer->show_logo = prefs.vis_logo;
    if (visualizer->auto_cycle != prefs.vis_auto_cycle ||
        visualizer->auto_cycle_speed != (double)prefs.vis_cycle_seconds)
        visualizer->reset_cycle_timer();
    visualizer->auto_cycle = prefs.vis_auto_cycle;
    visualizer->auto_cycle_speed = (double)prefs.vis_cycle_seconds;
}

void App::refresh_library_view() {
    std::string selected;
    if (selected_artist_idx >= 0 && selected_artist_idx < (int)library.artists.size())
        selected = library.artists[selected_artist_idx].name;
    ++metadata_prefetch_gen_;
    if (!library.rebuild(prefs.library_folders, prefs.library_excluded_folders, prefs.library_include_root,
                         prefs.library_recursive, prefs.library_grouping)) {
        sui_.library_status = "A source folder is unavailable; the current library was kept.";
        return;
    }
    selected_artist_idx = 0;
    for (size_t i = 0; i < library.artists.size(); ++i)
        if (library.artists[i].name == selected) {
            selected_artist_idx = static_cast<int>(i);
            break;
        }
    artist_scroll_offset = 0;
    invalidate_current_files();
    start_metadata_prefetch();
    sui_.library_status = "Library refreshed. Your files were not moved or changed.";
}

void App::run_settings_action() {
    std::string act = sui_.pending;
    sui_.pending.clear();
    if (act == "library") {
        std::string folder = FileDialog::pick_folder("Select Music Library Folder");
        if (!folder.empty()) {
            prefs.library_path = folder;
            library.base_path = folder;
            prefs.save_config();
            refresh_library_view();
        }
    } else if (act == "library_add") {
        std::string folder = FileDialog::pick_folder("Add Music Folder");
        if (!folder.empty()) {
            auto it = std::find_if(prefs.library_folders.begin(), prefs.library_folders.end(),
                [&](const std::string& existing) { return to_lower(existing) == to_lower(folder); });
            if (it == prefs.library_folders.end()) {
                prefs.library_folders.push_back(folder);
                prefs.save_config();
                refresh_library_view();
            } else {
                sui_.library_status = "That folder is already in the source list.";
            }
        }
    } else if (act == "library_exclude") {
        std::string folder = FileDialog::pick_folder("Exclude Music Folder");
        if (!folder.empty()) {
            auto it = std::find_if(prefs.library_excluded_folders.begin(), prefs.library_excluded_folders.end(),
                [&](const std::string& existing) { return to_lower(existing) == to_lower(folder); });
            if (it == prefs.library_excluded_folders.end()) {
                prefs.library_excluded_folders.push_back(folder);
                prefs.save_config();
                refresh_library_view();
            } else {
                sui_.library_status = "That folder is already excluded.";
            }
        }
    } else if (act.rfind("library_unexclude:", 0) == 0) {
        size_t index = static_cast<size_t>(std::stoul(act.substr(18)));
        if (index < prefs.library_excluded_folders.size()) {
            prefs.library_excluded_folders.erase(prefs.library_excluded_folders.begin() + index);
            prefs.save_config();
            refresh_library_view();
        }
    } else if (act == "library_refresh") {
        prefs.save_config();
        refresh_library_view();
    } else if (act.rfind("library_remove:", 0) == 0) {
        size_t index = static_cast<size_t>(std::stoul(act.substr(15)));
        if (index < prefs.library_folders.size()) {
            prefs.library_folders.erase(prefs.library_folders.begin() + index);
            prefs.save_config();
            refresh_library_view();
        }
    } else if (act == "yt") {
        std::string folder = FileDialog::pick_folder("Select YouTube Download Folder");
        if (!folder.empty()) {
            youtube.set_download_folder(folder);
            prefs.yt_folder = folder;
            prefs.save_config();
            library.exclude_root_ = fs::path(folder);
            library.prune_excluded();
            invalidate_current_files();
        }
    } else if (act == "cookies") {
        select_cookies();
    }
    sui_.down = sui_.pressed = false;
    needs_redraw = true;
}

bool App::settings_handle_event(const SDL_Event& e) {
    if (!show_preferences) return false;
    switch (e.type) {
    case SDL_KEYDOWN: {
        int k = e.key.keysym.sym;
        if (!prefs.awaiting_action.empty()) {
            if (k == SDLK_ESCAPE) { prefs.awaiting_action.clear(); needs_redraw = true; return true; }
            if (k == SDLK_LCTRL || k == SDLK_RCTRL || k == SDLK_LSHIFT || k == SDLK_RSHIFT ||
                k == SDLK_LALT || k == SDLK_RALT || k == SDLK_LGUI || k == SDLK_RGUI ||
                k == SDLK_CAPSLOCK || k == SDLK_MODE) return true;
            int mods = 0;
            if (e.key.keysym.mod & KMOD_CTRL)  mods |= KMOD_CTRL;
            if (e.key.keysym.mod & KMOD_SHIFT) mods |= KMOD_SHIFT;
            if (e.key.keysym.mod & KMOD_ALT)   mods |= KMOD_ALT;
            for (auto& [name, kb] : prefs.keybinds)
                if (name != prefs.awaiting_action && kb.used && kb.key == k && kb.mods == mods)
                    kb.used = false;
            prefs.keybinds[prefs.awaiting_action] = {k, mods, true};
            prefs.save_config();
            prefs.awaiting_action.clear();
            if (click_sound) Mix_PlayChannel(-1, click_sound, 0);
            needs_redraw = true;
            return true;
        }
        if (k == SDLK_ESCAPE) {
            if (sui_.open_color_id >= 0) sui_.open_color_id = -1;
            else close_settings();
            needs_redraw = true;
        }
        return true;
    }
    case SDL_KEYUP:
    case SDL_TEXTINPUT:
        return true;
    case SDL_MOUSEBUTTONDOWN: {
        if (e.button.button != SDL_BUTTON_LEFT) return true;
        int mx = e.button.x, my = e.button.y;
        bool inside = mx >= prefs_rect.x && mx < prefs_rect.x + prefs_rect.w &&
                      my >= prefs_rect.y && my < prefs_rect.y + prefs_rect.h;
        if (!inside) { close_settings(); return true; }
        sui_.down = true;
        sui_.pressed = true;
        needs_redraw = true;
        return true;
    }
    case SDL_MOUSEBUTTONUP:
        if (e.button.button == SDL_BUTTON_LEFT) { sui_.down = false; needs_redraw = true; }
        return true;
    case SDL_MOUSEWHEEL:
        sui_.wheel += (float)e.wheel.y;
        needs_redraw = true;
        return true;
    case SDL_MOUSEMOTION:
        needs_redraw = true;
        return true;
    default:
        return false;
    }
}

void App::draw_preferences() {
    if (!show_preferences) return;
    SettingsInput& S = sui_;
    int mx, my;
    Uint32 mb = SDL_GetMouseState(&mx, &my);
    if (!(mb & SDL_BUTTON(SDL_BUTTON_LEFT))) S.down = false;
    if (!S.down) {
        S.active_id = -1;
        if (S.save_prefs) { prefs.save_config(); S.save_prefs = false; }
        if (S.save_lyrics && lyrics) { lyrics->save_config(); S.save_lyrics = false; }
    }

    int pw = std::min(900, std::max(320, win_w - 40));
    int ph = std::min(720, std::max(300, win_h - 40));
    SDL_Rect pr = {(win_w - pw) / 2, (win_h - ph) / 2, pw, ph};
    prefs_rect = pr;

    refresh_palette();
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
    draw_fill_rect(renderer, {0, 0, win_w, win_h}, {0, 0, 0, 150});
    draw_fill_rect(renderer, {pr.x + 5, pr.y + 7, pr.w, pr.h}, {0, 0, 0, 90});
    draw_fill_rect(renderer, pr, tint(THEME.list_bg, THEME.menu_bg, 0.5f));
    draw_outline_rect(renderer, pr, tint(THEME.border, THEME.blurple, 0.5f), 1);

    SDL_Rect tb = {pr.x + 1, pr.y + 1, pr.w - 2, 46};
    draw_rounded_rect(renderer, tb, 11, THEME.header_bg);
    draw_fill_rect(renderer, {tb.x, tb.y + 30, tb.w, 16}, THEME.header_bg);
    draw_gradient_v(renderer, {tb.x + 6, tb.y + 4, tb.w - 12, 38}, tint(THEME.header_bg, THEME.blurple, 0.25f), THEME.header_bg);
    draw_gradient_v(renderer, {tb.x, tb.y + 45, tb.w, 1}, pcol(THEME.button_gradient_start, THEME.nowplaying, 0), pcol(THEME.button_gradient_end, THEME.blurple, 1.5f));
    g_fonts.render(renderer, "SETTINGS", pr.x + 20, pr.y + 13, THEME.col_title, 17, true);
    SDL_Rect xr = {pr.x + pr.w - 40, pr.y + 9, 28, 28};
    bool xh = mx >= xr.x && mx < xr.x + xr.w && my >= xr.y && my < xr.y + xr.h;
    draw_rounded_rect(renderer, xr, 6, xh ? THEME.button_gradient_end : tint(THEME.header_bg, THEME.blurple, 0.2f));
    draw_line_c(renderer, xr.x + 9, xr.y + 9, xr.x + 19, xr.y + 19, {255, 255, 255, 255});
    draw_line_c(renderer, xr.x + 19, xr.y + 9, xr.x + 9, xr.y + 19, {255, 255, 255, 255});
    if (xh && S.pressed) { S.pressed = false; close_settings(); return; }

    const int side_w = 170;
    SDL_Rect side = {pr.x + 1, pr.y + 47, side_w, pr.h - 48};
    draw_fill_rect(renderer, side, tint(THEME.sidebar, THEME.bg, 0.4f));
    draw_fill_rect(renderer, {side.x + side.w - 1, side.y, 1, side.h}, THEME.border);
    static const char* tabs[] = {"Library", "Appearance", "Visualizer", "Lyrics", "Shortcuts", "Theme"};
    for (int i = 0; i < 6; ++i) {
        SDL_Rect tr = {side.x, side.y + i * 38, side.w - 1, 38};
        bool hov = mx >= tr.x && mx < tr.x + tr.w && my >= tr.y && my < tr.y + tr.h;
        bool sel = (S.tab == i);
        if (sel) {
            draw_rounded_rect(renderer, tr, 7, tint(THEME.sidebar, THEME.blurple, 0.35f));
            draw_rounded_rect(renderer, {tr.x, tr.y + 6, 3, tr.h - 12}, 1, THEME.nowplaying);
        } else if (hov) draw_rounded_rect(renderer, tr, 7, kRowHover);
        draw_filled_circle(renderer, tr.x + 16, tr.y + 18, 3, sel ? THEME.nowplaying : tint(THEME.text_dim, THEME.blurple, 0.5f));
        g_fonts.render(renderer, tabs[i], tr.x + 28, tr.y + 9,
                       sel ? SDL_Color{255, 255, 255, 255} : THEME.text, 14, sel);
        if (hov && S.pressed) {
            S.pressed = false;
            S.tab = i;
            S.open_color_id = -1;
            S.scroll[i] = 0;
        }
    }

    int cx = pr.x + side_w + 20;
    int cw = pr.w - side_w - 20 - 24;
    int top = pr.y + 56;
    int bottom = pr.y + pr.h - 12;

    if (S.tab == 3 && lyrics) {
        SDL_Rect pv = {cx, top, cw, std::min(150, std::max(90, (bottom - top) / 3))};
        draw_rounded_rect(renderer, {pv.x - 1, pv.y - 1, pv.w + 2, pv.h + 2}, 8, {60, 60, 90, 255});
        draw_rounded_rect(renderer, pv, 7, {8, 8, 12, 255});
        SDL_Rect old_clip; SDL_RenderGetClipRect(renderer, &old_clip);
        bool had_clip = SDL_RenderIsClipEnabled(renderer);
        SDL_RenderSetClipRect(renderer, &pv);
        lyrics->draw_preview(renderer, pv);
        if (had_clip) SDL_RenderSetClipRect(renderer, &old_clip);
        else SDL_RenderSetClipRect(renderer, nullptr);
        top = pv.y + pv.h + 10;
    }

    SDL_Rect vp = {cx, top, cw + 12, std::max(10, bottom - top)};
    static int content_h[8] = {0};
    bool over = mx >= vp.x && mx < vp.x + vp.w && my >= vp.y && my < vp.y + vp.h;
    if (S.wheel != 0 && over) S.scroll[S.tab] -= S.wheel * 48.f;
    S.wheel = 0;
    float maxs = (float)std::max(0, content_h[S.tab] - vp.h);
    S.scroll[S.tab] = std::clamp(S.scroll[S.tab], 0.f, maxs);

    UI u{renderer, S, prefs, vp, cx, vp.y + 4 - (int)S.scroll[S.tab], cw};
    u.mx = mx; u.my = my;
    SDL_Rect clip_vp = vp;
    SDL_RenderSetClipRect(renderer, &clip_vp);

    switch (S.tab) {
    case 0: {
        header(u, "MUSIC LIBRARY", true);
        std::string lib = library.base_path.empty() ? "Not set" : library.base_path;
        if (path_row(u, "Library folder", lib, THEME.text)) S.pending = "library";
        if (toggle(u, "Include primary library folder", prefs.library_include_root))
            S.pending = "library_refresh";
        if (toggle(u, "Include subfolders", prefs.library_recursive))
            S.pending = "library_refresh";
        if (choice(u, "Group sidebar by", prefs.library_grouping,
                   {"Top", "Source", "Folder", "Tag", "All"}))
            S.pending = "library_refresh";
        note(u, "Top: original layout. Folder: immediate parent. Tag: embedded artist.");
        header(u, "ADDITIONAL SOURCE FOLDERS");
        note(u, "Add folders anywhere. Overlapping sources do not duplicate tracks.");
        for (size_t i = 0; i < prefs.library_folders.size(); ++i) {
            SDL_Rect row = {u.x, u.y, u.w, 30};
            row_bg(u, row);
            text(u, prefs.library_folders[i], row.x + 10, row.y + 7, THEME.text, 12, false,
                 std::max(1, row.w - 95));
            SDL_Rect remove = {row.x + row.w - 78, row.y + 3, 70, 24};
            draw_fill_rect(renderer, remove, u.hit(remove) ? kRowHover : THEME.border);
            text(u, "Remove", remove.x + 10, remove.y + 5, THEME.text, 12);
            if (u.click(remove)) S.pending = "library_remove:" + std::to_string(i);
            u.y += 31;
        }
        if (button(u, "Add folder", 160)) S.pending = "library_add";
        header(u, "EXCLUDED FOLDERS");
        note(u, "Exclude a folder and everything under it from the music sources.");
        for (size_t i = 0; i < prefs.library_excluded_folders.size(); ++i) {
            SDL_Rect row = {u.x, u.y, u.w, 30};
            row_bg(u, row);
            text(u, prefs.library_excluded_folders[i], row.x + 10, row.y + 7, THEME.text, 12, false,
                 std::max(1, row.w - 95));
            SDL_Rect remove = {row.x + row.w - 78, row.y + 3, 70, 24};
            draw_fill_rect(renderer, remove, u.hit(remove) ? kRowHover : THEME.border);
            text(u, "Remove", remove.x + 10, remove.y + 5, THEME.text, 12);
            if (u.click(remove)) S.pending = "library_unexclude:" + std::to_string(i);
            u.y += 31;
        }
        if (button(u, "Exclude folder", 160)) S.pending = "library_exclude";
        if (button(u, "Refresh library", 160)) S.pending = "library_refresh";
        if (!S.library_status.empty()) note(u, S.library_status);
        header(u, "DOWNLOADS");
        std::string yt = youtube.download_folder().empty() ? "Not set"
                                                          : youtube.download_folder().string();
        if (path_row(u, "YouTube download folder", yt, THEME.text)) S.pending = "yt";
        std::string ck;
        SDL_Color cc = THEME.text;
        if (prefs.cookies_path.empty()) ck = "Not set";
        else if (!fs::exists(prefs.cookies_path)) { ck = "Missing: " + prefs.cookies_path; cc = {255, 150, 120, 255}; }
        else { ck = prefs.cookies_path; cc = {140, 220, 140, 255}; }
        if (path_row(u, "YouTube cookies file", ck, cc)) S.pending = "cookies";
        note(u, "Cookies let yt-dlp access age-restricted or members-only videos.");

        header(u, "DEEZER PREVIEWS");
        note(u, "Search results include Deezer previews. No account is needed.");
        note(u, "Right-click a playing Deezer result to save its preview.");
        break;
    }
    case 1: {
        header(u, "ALBUM COVER & VIDEO", true);
        slider(u, "Album cover opacity", prefs.art_opacity, 0, 100, "%");
        slider(u, "Video opacity", prefs.video_opacity, 0, 100, "%");
        slider(u, "Cover / video dimming", prefs.art_dim, 0, 100, "%");
        note(u, "Dimming darkens the media area; lyric dimming is under Lyrics > Background.");
        header(u, "INTERFACE SIZE");
        toggle(u, "Auto-scale to window size", prefs.ui_auto_scale);
        slider(u, "Scale adjust", prefs.ui_scale, 50, 200, "%");
        note(u, "Auto-scale enlarges the whole UI on big or maximized windows.");
        header(u, "SOUND");
        slider(u, "UI click volume", prefs.click_volume, 0, 100, "%");
        header(u, "PLAYER BAR");
        toggle(u, "Show skip buttons", prefs.show_skip);
        slider(u, "Button size", prefs.btn_scale, 70, 160, "%");
        toggle(u, "Show time readout", prefs.show_timer);
        slider(u, "Time text size", prefs.timer_size, 9, 24, "px");
        toggle(u, "Show volume control", prefs.show_volume);
        slider(u, "Volume width", prefs.vol_width, 50, 200, "px");
        choice(u, "Volume style", prefs.vol_style, {"Wave", "Plain"});
        header(u, "SEEK BAR");
        choice(u, "Style", prefs.seek_style, {"Wave", "Plain"});
        slider(u, "Bar height", prefs.seek_height, 6, 40, "px");
        slider(u, "Wave amplitude", prefs.seek_amp, 0, 100, "%");
        slider(u, "Wave speed", prefs.seek_speed, 5, 200, "%");
        toggle(u, "React to the music", prefs.seek_react);
        toggle(u, "Custom colours", prefs.seek_custom_colors);
        if (prefs.seek_custom_colors) {
            SDL_Color ca = {(Uint8)(prefs.seek_rgb_a >> 16), (Uint8)(prefs.seek_rgb_a >> 8), (Uint8)prefs.seek_rgb_a, 255};
            SDL_Color cb = {(Uint8)(prefs.seek_rgb_b >> 16), (Uint8)(prefs.seek_rgb_b >> 8), (Uint8)prefs.seek_rgb_b, 255};
            if (color_pick(u, "Colour start", ca)) prefs.seek_rgb_a = (ca.r << 16) | (ca.g << 8) | ca.b;
            if (color_pick(u, "Colour end", cb)) prefs.seek_rgb_b = (cb.r << 16) | (cb.g << 8) | cb.b;
        }
        header(u, "ANIMATION");
        toggle(u, "Animated UI (buttons, scrollbars, hover)", prefs.ui_anim);
        slider(u, "Animation speed", prefs.ui_anim_speed, 5, 200, "%");
        header(u, "LAYOUT");
        note(u, "Drag and resize every panel. Settings hides while editing.");
        if (button(u, "Edit layout", 160)) {
            SDL_RenderSetClipRect(renderer, nullptr);
            close_settings(); layout_toggle_edit(); return;
        }
        break;
    }
    case 2: {
        header(u, "VISUALIZER", true);
        bool ve = visualizer_enabled;
        if (toggle(u, "Visualizer enabled", ve)) { visualizer_enabled = ve; }
        static const int fps_opts[] = {30, 60, 90, 120, 180, 0};
        int fi = 1;
        for (int i = 0; i < 6; ++i) if (fps_opts[i] == prefs.visualizer_fps) fi = i;
        if (choice(u, "Frame rate limit", fi, {"30", "60", "90", "120", "180", "Max"}))
            prefs.visualizer_fps = fps_opts[fi];
        slider(u, "Visualizer opacity", prefs.vis_opacity, 0, 100, "%");
        slider(u, "Audio sensitivity", prefs.vis_sensitivity, 20, 300, "%");
        toggle(u, "CRT scanlines", prefs.vis_scanlines);
        toggle(u, "Show logo overlay", prefs.vis_logo);
        toggle(u, "Use as file list background", prefs.vis_background);
        if (prefs.vis_background) slider(u, "Background opacity", prefs.vis_bg_opacity, 5, 100, "%");
        header(u, "STYLE");
        toggle(u, "Auto-cycle styles", prefs.vis_auto_cycle);
        {
            static const int secs[] = {5, 10, 20, 30, 60, 120, 300, 600, 1800, 3600, 0};
            int si = 1;
            for (int i = 0; i < 11; ++i) if (secs[i] == prefs.vis_cycle_seconds) si = i;
            if (choice(u, "Time per style", si,
                       {"5s", "10s", "20s", "30s", "1m", "2m", "5m", "10m", "30m", "1h", "Permanent"}))
                prefs.vis_cycle_seconds = secs[si];
        }
        if (visualizer && button(u, "Next style", 160)) visualizer->cycle_variant(true);
        break;
    }
    case 3: {
        if (!lyrics) break;
        LyricsConfig& c = lyrics->config;
        int al = c.alignment == "left" ? 0 : (c.alignment == "right" ? 2 : 1);
        header(u, "LAYOUT", true);
        if (choice(u, "Alignment", al, {"Left", "Center", "Right"}))
            c.alignment = al == 0 ? "left" : (al == 2 ? "right" : "center");
        slider(u, "Active line position", c.anchor, 10, 90, "%");
        slider(u, "Panel inset", c.panel_inset, 0, 80, "px");
        slider(u, "Horizontal padding", c.pad_x, 0, 80, "px");
        slider(u, "Vertical padding", c.pad_y, 0, 80, "px");
        slider(u, "Line gap", c.line_gap, 0, 60, "px");
        slider(u, "Empty line height", c.blank_height, 0, 200, "%");

        header(u, "TYPOGRAPHY");
        slider(u, "Font size", c.font_size, 10, 60, "px");
        slider(u, "Active line scale", c.current_scale, 100, 220, "%");
        slider(u, "Letter spacing", c.letter_spacing, -2, 12, "px");
        choice(u, "Text case", c.text_case, {"Normal", "UPPER", "lower"});
        toggle(u, "Bold all lines", c.bold_all);
        toggle(u, "Bold active line", c.bold_current);

        header(u, "COLORS");
        color_pick(u, "Active line", c.current_line_color);
        color_pick(u, "Upcoming lines", c.upcoming_line_color);
        color_pick(u, "Past lines", c.past_line_color);
        color_pick(u, "Glow", c.glow_color);
        color_pick(u, "Shadow", c.shadow_color);
        color_pick(u, "Outline", c.outline_color);
        color_pick(u, "Panel background", c.background_color);
        color_pick(u, "Panel gradient end", c.gradient_color);
        color_pick(u, "Panel border", c.border_color);

        header(u, "OPACITY & FADE");
        slider(u, "Text opacity", c.text_opacity, 10, 100, "%");
        slider(u, "Past line opacity", c.past_opacity, 0, 100, "%");
        slider(u, "Fade per line distance", c.fade_per_line, 0, 50, "%");
        slider(u, "Minimum opacity", c.min_opacity, 0, 100, "%");
        slider(u, "Top/bottom edge fade", c.edge_fade, 0, 100, "%");

        header(u, "BACKGROUND PANEL");
        slider(u, "Panel opacity", c.background_opacity, 0, 255, "");
        toggle(u, "Gradient panel", c.bg_gradient);
        slider(u, "Corner radius", c.corner_radius, 0, 40, "px");
        slider(u, "Border width", c.border_width, 0, 6, "px");
        slider(u, "Cover dimming behind lyrics", c.media_dim, 0, 100, "%");

        header(u, "EFFECTS");
        choice(u, "Highlight", c.highlight_mode, {"Off", "Sweep", "Letters", "Words"});
        toggle(u, "Drop shadow", c.show_shadow);
        slider(u, "Shadow offset", c.shadow_offset, 0, 10, "px");
        slider(u, "Shadow opacity", c.shadow_opacity, 0, 100, "%");
        slider(u, "Outline width", c.outline_width, 0, 4, "px");
        slider(u, "Glow radius", c.glow_radius, 0, 16, "px");
        slider(u, "Glow opacity", c.glow_opacity, 0, 100, "%");
        toggle(u, "Glow follows line color", c.glow_match);
        toggle(u, "Rainbow text", c.rainbow);
        slider(u, "Rainbow speed", c.rainbow_speed, 5, 100, "");
        toggle(u, "Flash on beat", c.dynamic_color);
        slider(u, "Bass pulse", c.pulse, 0, 100, "%");
        slider(u, "Letter wave", c.wave, 0, 100, "%");
        slider(u, "Active line shift", c.focus_shift, 0, 60, "px");
        slider(u, "Inactive line size", c.inactive_scale, 50, 100, "%");
        slider(u, "Active line spread", c.active_spread, 0, 60, "px");
        toggle(u, "Highlight pill behind active line", c.current_pill);
        if (c.current_pill) {
            slider(u, "Pill opacity", c.pill_opacity, 0, 100, "%");
            slider(u, "Pill padding", c.pill_pad, 0, 40, "px");
        }

        header(u, "ANIMATION & BEHAVIOR");
        toggle(u, "Smooth scrolling", c.smooth_scroll);
        slider(u, "Scroll speed", c.scroll_speed, 1, 30, "");
        slider(u, "Transition speed", c.anim_speed, 1, 30, "");
        toggle(u, "Auto-scroll with playback", c.auto_scroll);
        toggle(u, "Show hint text", c.show_hint);
        u.y += 6;
        if (button(u, "Reset lyrics settings", 220, true)) { c.reset(); u.changed = true; }
        break;
    }
    case 5: {
        static int preset = 0;
        header(u, "PRESETS", true);
        if (choice(u, "Color preset", preset, {"Default", "AMOLED", "Ocean", "Rose"})) {
            apply_theme_preset(preset);
            u.changed = true;
        }
        note(u, "Presets replace every color below. Fine-tune afterwards.");
        header(u, "INTERFACE");
        const auto& fields = theme_fields();
        for (size_t i = 0; i < fields.size(); ++i) {
            if (i == 15) header(u, "LIST & EDITOR CONTENT");
            color_pick(u, fields[i].label, THEME.*(fields[i].member));
        }
        u.y += 6;
        if (button(u, "Reset all colors", 200, true)) {
            THEME = Theme{};
            preset = 0;
            u.changed = true;
        }
        break;
    }
    default: {
        header(u, "KEYBOARD SHORTCUTS", true);
        static const char* actions[][2] = {
            {"Play / Pause", "play_pause"},          {"Next track", "next_track"},
            {"Previous track", "prev_track"},        {"Volume up", "volume_up"},
            {"Volume down", "volume_down"},          {"Skip forward (5s)", "skip_forward"},
            {"Skip backward (5s)", "skip_backward"}, {"Toggle visualizer", "toggle_visualizer"},
            {"Toggle search", "toggle_search"},      {"Add lyric timestamp", "add_timestamp"},
            {"Add word timestamp", "add_word_timestamp"},
            {"Toggle video display", "toggle_video_display"}};
        for (auto& a : actions) {
            SDL_Rect row = {u.x, u.y, u.w, 30};
            row_bg(u, row);
            text(u, a[0], u.x + 10, u.y + 7, THEME.text);
            bool waiting = prefs.awaiting_action == a[1];
            std::string kn = "Unbound";
            auto it = prefs.keybinds.find(a[1]);
            if (it != prefs.keybinds.end() && it->second.used) kn = prefs.key_name(it->second);
            SDL_Rect kb = {u.ctrl_x(), u.y + 3, std::min(220, u.x + u.w - u.ctrl_x() - 10), 24};
            bool hov = u.hit(kb);
            draw_rounded_rect(renderer, kb, 5,
                              waiting ? kAccent : (hov ? SDL_Color{55, 55, 80, 255} : SDL_Color{34, 34, 50, 255}));
            std::string shown = waiting ? "Press a key... (Esc cancels)" : kn;
            int tw = 0, th = 0;
            g_fonts.measure(shown, 12, false, tw, th);
            text(u, shown, kb.x + (kb.w - tw) / 2, kb.y + 5,
                 waiting ? SDL_Color{255, 255, 255, 255} : THEME.text, 12, false, kb.w - 8);
            if (u.click(kb) && prefs.awaiting_action.empty()) prefs.awaiting_action = a[1];
            u.y += 31;
        }
        u.y += 6;
        if (button(u, "Reset to defaults", 200, true)) {
            int fps = prefs.visualizer_fps;
            prefs.set_defaults();
            prefs.visualizer_fps = fps;
            prefs.save_config();
        }
        break;
    }
    }

    SDL_RenderSetClipRect(renderer, nullptr);
    content_h[S.tab] = (u.y + (int)S.scroll[S.tab]) - vp.y + 12;
    if (u.changed) {
        if (S.tab == 3) S.save_lyrics = true;
        else S.save_prefs = true;
        apply_prefs();
    }

    if (content_h[S.tab] > vp.h) {
        SDL_Rect track = {vp.x + vp.w - 6, vp.y, 4, vp.h};
        draw_rounded_rect(renderer, track, 2, {30, 30, 45, 255});
        float frac = vp.h / (float)content_h[S.tab];
        int th = std::max(24, (int)(vp.h * frac));
        float sp = maxs > 0 ? S.scroll[S.tab] / maxs : 0.f;
        draw_rounded_rect(renderer, {track.x, track.y + (int)((vp.h - th) * sp), 4, th}, 2, kAccent);
    }

    S.pressed = false;
}