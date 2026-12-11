// Movable / resizable panel layout (foobar2000-style layout editing)
#include "melroms.h"

namespace {

const char* const kPanelNames[PN_COUNT] = {
    "Artists", "Files", "Album art / Video", "Visualizer", "Recommendations", "Lyrics"
};

constexpr int MIN_W = 120, MIN_H = 70, EDGE = 7, SNAP_DIST = 8, MENU_H = 28;
constexpr int M_L = 1, M_R = 2, M_T = 4, M_B = 8, M_MOVE = 16;

bool inside(const SDL_Rect& r, int x, int y) {
    return r.w > 0 && r.h > 0 && x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h;
}

SDL_Color alpha(SDL_Color c, int a) { c.a = (Uint8)std::clamp(a, 0, 255); return c; }

// Nearest candidate within SNAP_DIST of any value in `vals`; returns the shift to apply.
int snap_shift(const std::vector<int>& vals, const std::vector<int>& cands) {
    int best = SNAP_DIST + 1, shift = 0;
    for (int v : vals)
        for (int c : cands) {
            int d = c - v;
            if (std::abs(d) < best) { best = std::abs(d); shift = d; }
        }
    return best <= SNAP_DIST ? shift : 0;
}

void set_cursor_for_mode(int mode) {
    static SDL_Cursor* cur[5] = {};
    static bool init = false;
    if (!init) {
        init = true;
        cur[0] = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_SIZEWE);
        cur[1] = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_SIZENS);
        cur[2] = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_SIZENWSE);
        cur[3] = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_SIZENESW);
        cur[4] = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_SIZEALL);
    }
    SDL_Cursor* c = nullptr;
    if (mode == M_MOVE) c = cur[4];
    else if ((mode & (M_L | M_T)) == (M_L | M_T) || (mode & (M_R | M_B)) == (M_R | M_B)) c = cur[2];
    else if ((mode & (M_R | M_T)) == (M_R | M_T) || (mode & (M_L | M_B)) == (M_L | M_B)) c = cur[3];
    else if (mode & (M_L | M_R)) c = cur[0];
    else if (mode & (M_T | M_B)) c = cur[1];
    SDL_SetCursor(c ? c : SDL_GetDefaultCursor());
}

} // namespace

bool App::panel_visible(int id) const {
    switch (id) {
    case PN_FILES:  return true;
    case PN_RECS:   return show_recommendations && (prefs.layout_custom || recommendations_width > 0);
    case PN_LYRICS: return prefs.layout_custom && prefs.lyrics_detached;
    default:        return !(prefs.layout_custom && prefs.panel_hidden[id]);
    }
}

SDL_Rect App::layout_resolve(int id, int body_y, int bw, int bh) const {
    const float* f = prefs.panel_rect[id];
    int w = std::min(bw, std::max(MIN_W, (int)std::lround(f[2] * bw)));
    int h = std::min(bh, std::max(MIN_H, (int)std::lround(f[3] * bh)));
    int x = std::clamp((int)std::lround(f[0] * bw), 0, std::max(0, bw - w));
    int y = std::clamp((int)std::lround(f[1] * bh), 0, std::max(0, bh - h));
    return {x, body_y + y, w, h};
}

void App::layout_store_defaults(const SDL_Rect defs[PN_COUNT], int body_y, int body_w, int body_h) {
    if (body_w <= 0 || body_h <= 0) return;
    for (int i = 0; i < PN_COUNT; ++i) {
        prefs.panel_rect[i][0] = defs[i].x / (float)body_w;
        prefs.panel_rect[i][1] = (defs[i].y - body_y) / (float)body_h;
        prefs.panel_rect[i][2] = defs[i].w / (float)body_w;
        prefs.panel_rect[i][3] = defs[i].h / (float)body_h;
    }
}

int App::panel_at(int mx, int my) const {
    for (auto it = panel_order_.rbegin(); it != panel_order_.rend(); ++it) {
        int id = *it;
        if (!panel_visible(id)) continue;
        const SDL_Rect& r = id == PN_ARTISTS ? artist_rect_ : id == PN_FILES ? file_list_rect_
                          : id == PN_RECS ? recs_rect_ : id == PN_VIS ? vis_rect_
                          : id == PN_MEDIA ? media_box_rect_ : lyrics_rect_;
        if (inside(r, mx, my)) return id;
    }
    return -1;
}

void App::layout_toggle_edit() {
    if (!layout_edit_) {
        if (!prefs.layout_custom) {
            layout_snapshot_pending_ = true;
            prefs.layout_custom = true;
        }
        layout_edit_ = true;
    } else {
        layout_edit_ = false;
        layout_mode_ = 0;
        layout_active_ = -1;
        set_cursor_for_mode(0);
        prefs.save_config();
    }
    needs_redraw = true;
}

void App::layout_reset() {
    for (int i = 0; i < PN_COUNT; ++i) prefs.panel_hidden[i] = false;
    prefs.lyrics_detached = false;
    sidebar_user_w_ = 0;
    prefs.layout_custom = true;
    layout_snapshot_pending_ = true;
    prefs.save_config();
    needs_redraw = true;
}

bool App::layout_handle_event(const SDL_Event& e) {
    if (e.type == SDL_KEYDOWN && e.key.keysym.sym == SDLK_ESCAPE) {
        layout_toggle_edit();
        return true;
    }
    if (e.type == SDL_MOUSEWHEEL) return true;
    if (e.type != SDL_MOUSEBUTTONDOWN && e.type != SDL_MOUSEBUTTONUP && e.type != SDL_MOUSEMOTION)
        return false;

    const int mx = e.type == SDL_MOUSEMOTION ? e.motion.x : e.button.x;
    const int my = e.type == SDL_MOUSEMOTION ? e.motion.y : e.button.y;
    if (layout_mode_ == 0 && my < MENU_H) return false;

    const int bw = std::max(1, win_w), body_y = MENU_H, bh = std::max(1, win_h - MENU_H);
    auto rect_of = [&](int id) -> SDL_Rect {
        return id == PN_ARTISTS ? artist_rect_ : id == PN_FILES ? file_list_rect_
             : id == PN_RECS ? recs_rect_ : id == PN_VIS ? vis_rect_
             : id == PN_MEDIA ? media_box_rect_ : lyrics_rect_;
    };
    auto mode_at = [&](const SDL_Rect& r) {
        int m = 0;
        if (mx - r.x < EDGE) m |= M_L;
        if (r.x + r.w - mx <= EDGE) m |= M_R;
        if (my - r.y < EDGE) m |= M_T;
        if (r.y + r.h - my <= EDGE) m |= M_B;
        return m ? m : M_MOVE;
    };

    if (e.type == SDL_MOUSEBUTTONDOWN) {
        if (e.button.button != 1) return true;
        for (const auto& b : layout_buttons_) {
            if (!inside(b.r, mx, my)) continue;
            if (b.id == "done") layout_toggle_edit();
            else if (b.id == "reset") layout_reset();
            else if (b.id == "auto") {
                prefs.layout_custom = false;
                layout_edit_ = false;
                set_cursor_for_mode(0);
                prefs.save_config();
            }
            else if (b.id == "snap") { prefs.layout_snap = !prefs.layout_snap; prefs.save_config(); }
            else if (b.id == "recs") toggle_recommendations();
            else if (b.id == "lyrics") { prefs.lyrics_detached = !prefs.lyrics_detached; prefs.save_config(); }
            else {
                int id = b.id == "artists" ? PN_ARTISTS : b.id == "media" ? PN_MEDIA : PN_VIS;
                prefs.panel_hidden[id] = !prefs.panel_hidden[id];
                prefs.save_config();
            }
            if (click_sound) Mix_PlayChannel(-1, click_sound, 0);
            return true;
        }
        if (!layout_buttons_.empty()) {
            SDL_Rect tb = layout_buttons_.front().r;
            int x0 = tb.x, y0 = tb.y, x1 = tb.x + tb.w, y1 = tb.y + tb.h;
            for (const auto& b : layout_buttons_) {
                x0 = std::min(x0, b.r.x); y0 = std::min(y0, b.r.y);
                x1 = std::max(x1, b.r.x + b.r.w); y1 = std::max(y1, b.r.y + b.r.h);
            }
            if (inside({x0 - 10, y0 - 26, x1 - x0 + 20, y1 - y0 + 36}, mx, my)) return true;
        }
        int id = panel_at(mx, my);
        if (id < 0) return true;
        layout_active_ = id;
        layout_grab_rect_ = rect_of(id);
        layout_mode_ = mode_at(layout_grab_rect_);
        layout_grab_x_ = mx;
        layout_grab_y_ = my;
        panel_order_.erase(std::remove(panel_order_.begin(), panel_order_.end(), id), panel_order_.end());
        panel_order_.push_back(id);
        return true;
    }

    if (e.type == SDL_MOUSEBUTTONUP) {
        if (e.button.button == 1 && layout_mode_ != 0) {
            layout_mode_ = 0;
            layout_active_ = -1;
            prefs.save_config();
        }
        return true;
    }

    // motion
    if (layout_mode_ == 0 || layout_active_ < 0) {
        int id = panel_at(mx, my);
        set_cursor_for_mode(id < 0 ? 0 : mode_at(rect_of(id)));
        return true;
    }

    const int dx = mx - layout_grab_x_, dy = my - layout_grab_y_;
    const SDL_Rect g = layout_grab_rect_;
    int l = g.x, t = g.y, r = g.x + g.w, b = g.y + g.h;
    if (layout_mode_ == M_MOVE) { l += dx; r += dx; t += dy; b += dy; }
    else {
        if (layout_mode_ & M_L) l += dx;
        if (layout_mode_ & M_R) r += dx;
        if (layout_mode_ & M_T) t += dy;
        if (layout_mode_ & M_B) b += dy;
    }

    if (prefs.layout_snap && !(SDL_GetModState() & KMOD_ALT)) {
        std::vector<int> xs = {0, bw}, ys = {body_y, body_y + bh};
        for (int id = 0; id < PN_COUNT; ++id) {
            if (id == layout_active_ || !panel_visible(id)) continue;
            SDL_Rect o = rect_of(id);
            xs.push_back(o.x); xs.push_back(o.x + o.w);
            ys.push_back(o.y); ys.push_back(o.y + o.h);
        }
        std::vector<int> mvx, mvy;
        if (layout_mode_ == M_MOVE) { mvx = {l, r}; mvy = {t, b}; }
        else {
            if (layout_mode_ & M_L) mvx.push_back(l);
            if (layout_mode_ & M_R) mvx.push_back(r);
            if (layout_mode_ & M_T) mvy.push_back(t);
            if (layout_mode_ & M_B) mvy.push_back(b);
        }
        int sx = snap_shift(mvx, xs), sy = snap_shift(mvy, ys);
        if (layout_mode_ == M_MOVE) { l += sx; r += sx; t += sy; b += sy; }
        else {
            if (layout_mode_ & M_L) l += sx;
            if (layout_mode_ & M_R) r += sx;
            if (layout_mode_ & M_T) t += sy;
            if (layout_mode_ & M_B) b += sy;
        }
    }

    if (layout_mode_ == M_MOVE) {
        int w = r - l, h = b - t;
        l = std::clamp(l, 0, std::max(0, bw - w)); r = l + w;
        t = std::clamp(t, body_y, std::max(body_y, body_y + bh - h)); b = t + h;
    } else {
        if (layout_mode_ & M_L) l = std::clamp(l, 0, g.x + g.w - MIN_W);
        if (layout_mode_ & M_R) r = std::clamp(r, g.x + MIN_W, bw);
        if (layout_mode_ & M_T) t = std::clamp(t, body_y, g.y + g.h - MIN_H);
        if (layout_mode_ & M_B) b = std::clamp(b, g.y + MIN_H, body_y + bh);
    }

    float* f = prefs.panel_rect[layout_active_];
    f[0] = l / (float)bw;
    f[1] = (t - body_y) / (float)bh;
    f[2] = (r - l) / (float)bw;
    f[3] = (b - t) / (float)bh;
    set_cursor_for_mode(layout_mode_);
    return true;
}

void App::draw_layout_overlay() {
    int mx, my; SDL_GetMouseState(&mx, &my);
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);

    const int hover_id = layout_mode_ ? layout_active_ : panel_at(mx, my);
    for (int id : panel_order_) {
        if (!panel_visible(id)) continue;
        SDL_Rect r = id == PN_ARTISTS ? artist_rect_ : id == PN_FILES ? file_list_rect_
                   : id == PN_RECS ? recs_rect_ : id == PN_VIS ? vis_rect_
                   : id == PN_MEDIA ? media_box_rect_ : lyrics_rect_;
        if (r.w <= 0 || r.h <= 0) continue;
        const bool hot = id == hover_id;
        draw_fill_rect(renderer, r, alpha(THEME.blurple, hot ? 70 : 38));
        draw_outline_rect(renderer, r, hot ? THEME.nowplaying : THEME.sidebar_accent, hot ? 2 : 1);

        SDL_Rect title = {r.x, r.y, r.w, 20};
        draw_fill_rect(renderer, title, alpha(THEME.header_bg, 235));
        draw_fill_rect(renderer, {title.x, title.y + 19, title.w, 1}, THEME.sidebar_accent);
        g_fonts.render(renderer, kPanelNames[id], r.x + 8, r.y + 3, THEME.sidebar_accent, 12, true, std::max(0, r.w - 90));
        std::string dim = std::to_string(r.w) + " x " + std::to_string(r.h);
        int tw = 0, th = 0;
        g_fonts.measure(dim, 11, false, tw, th);
        if (tw + 100 < r.w)
            g_fonts.render(renderer, dim, r.x + r.w - tw - 8, r.y + 4, THEME.text_dim, 11, false);

        const int hs = 8;
        SDL_Color hc = hot ? THEME.nowplaying : THEME.sidebar_accent;
        draw_fill_rect(renderer, {r.x, r.y + r.h - hs, hs, hs}, hc);
        draw_fill_rect(renderer, {r.x + r.w - hs, r.y + r.h - hs, hs, hs}, hc);
        draw_fill_rect(renderer, {r.x + r.w - hs, r.y + 22, hs, hs}, hc);
        draw_fill_rect(renderer, {r.x, r.y + 22, hs, hs}, hc);
    }

    // toolbar
    struct Spec { const char* id; const char* label; bool on; bool toggle; };
    const std::vector<std::vector<Spec>> rows = {
        {{"done", "Done", false, false}, {"reset", "Reset layout", false, false},
         {"auto", "Auto layout", false, false}, {"snap", "Snap to edges", prefs.layout_snap, true}},
        {{"artists", "Artists", !prefs.panel_hidden[PN_ARTISTS], true},
         {"media", "Album art", !prefs.panel_hidden[PN_MEDIA], true},
         {"vis", "Visualizer", !prefs.panel_hidden[PN_VIS], true},
         {"recs", "Recommendations", show_recommendations, true},
         {"lyrics", "Lyrics panel", prefs.lyrics_detached, true}}
    };
    const int bh = 24, gap = 6, pad_x = 14;
    int max_row_w = 0;
    std::vector<std::vector<int>> widths;
    for (auto& row : rows) {
        int rw = 0; std::vector<int> ws;
        for (auto& s : row) {
            int tw = 0, th = 0;
            g_fonts.measure(s.label, 12, false, tw, th);
            int w = tw + pad_x * 2 + (s.toggle ? 12 : 0);
            ws.push_back(w); rw += w + gap;
        }
        widths.push_back(ws);
        max_row_w = std::max(max_row_w, rw - gap);
    }
    const int panel_w = std::max(max_row_w + 28, 560), panel_h = 26 + 2 * bh + gap + 14;
    SDL_Rect tbar = {(win_w - panel_w) / 2, MENU_H + 30, panel_w, panel_h};
    draw_panel(renderer, tbar, 10, THEME.menu_bg, THEME.blurple, true);
    g_fonts.render(renderer, "LAYOUT EDITOR", tbar.x + 14, tbar.y + 6, THEME.sidebar_accent, 12, true);
    const std::string hint = "Drag to move, drag edges to resize, hold Alt to skip snapping, Esc to finish";
    int hw = 0, hh = 0;
    g_fonts.measure(hint, 10, false, hw, hh);
    g_fonts.render(renderer, hint, tbar.x + tbar.w - hw - 14, tbar.y + 8, THEME.text_dim, 10, false);

    layout_buttons_.clear();
    int y = tbar.y + 26;
    for (size_t ri = 0; ri < rows.size(); ++ri) {
        int rw = -gap;
        for (int w : widths[ri]) rw += w + gap;
        int x = tbar.x + (tbar.w - rw) / 2;
        for (size_t i = 0; i < rows[ri].size(); ++i) {
            const Spec& s = rows[ri][i];
            SDL_Rect br = {x, y, widths[ri][i], bh};
            bool hov = inside(br, mx, my);
            SDL_Color fill = s.id == std::string("done") ? THEME.blurple
                           : (s.on ? alpha(THEME.blurple, 150) : THEME.sidebar);
            if (hov) fill = THEME.accent_sidebar;
            draw_panel(renderer, br, 8, fill, s.on ? THEME.accent_sidebar : THEME.border, false);
            int lx = br.x + pad_x;
            if (s.toggle) {
                draw_filled_circle(renderer, br.x + 13, br.y + bh / 2, 4,
                                   s.on ? THEME.accent_green : THEME.border);
                lx += 12;
            }
            g_fonts.render(renderer, s.label, lx, br.y + 5, THEME.text, 12, false);
            layout_buttons_.push_back({br, s.id, s.label, s.on});
            x += br.w + gap;
        }
        y += bh + gap;
    }
}
