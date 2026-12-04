


#include "melroms.h"
#include <map>
#include <array>

static constexpr int NUM_VARIANTS = 80;


static SDL_Texture* make_scratch(SDL_Renderer* r, int w, int h) {
    if (w < 1) w = 1; if (h < 1) h = 1;
    return SDL_CreateTexture(r, SDL_PIXELFORMAT_RGBA8888, SDL_TEXTUREACCESS_TARGET, w, h);
}
static void draw_text_alpha(SDL_Renderer* r, TTF_Font* font,
                            const std::string& text, SDL_Color col,
                            int x, int y, Uint8 alphaMod = 255) {
    if (text.empty()) return;
    SDL_Color c = {col.r, col.g, col.b, 255};
    SDL_Surface* s = TTF_RenderUTF8_Blended(font, text.c_str(), c);
    if (!s) return;
    SDL_Texture* t = SDL_CreateTextureFromSurface(r, s);
    SDL_FreeSurface(s);
    if (!t) return;
    SDL_SetTextureBlendMode(t, SDL_BLENDMODE_BLEND);
    SDL_SetTextureAlphaMod(t, alphaMod);
    int tw, th; SDL_QueryTexture(t, nullptr, nullptr, &tw, &th);
    SDL_Rect dst = {x, y, tw, th};
    SDL_RenderCopy(r, t, nullptr, &dst);
    SDL_DestroyTexture(t);
}







Mix_Chunk* generate_click_sound() {
    const int   rate     = 44100;
    const float duration = 0.1f;
    const int   frames   = (int)(rate * duration);
    std::vector<int16_t> mono(frames);
    for (int i = 0; i < frames; ++i) {
        float t = (float)i / rate;
        float freq = 1000.0f + std::sin(t * 50.0f) * 500.0f;
        float value = 2000.0f * std::sin(2.0f * (float)M_PI * freq * t)
                    * (1.0f - t / duration);
        mono[i] = (int16_t)std::clamp(value, -32768.0f, 32767.0f);
    }
    const int channels = 2, bps = 2;
    const int total_bytes = frames * channels * bps;
    Mix_Chunk* chunk = (Mix_Chunk*)SDL_malloc(sizeof(Mix_Chunk));
    if (!chunk) return nullptr;
    chunk->allocated = 1;
    chunk->abuf = (Uint8*)SDL_malloc(total_bytes);
    if (!chunk->abuf) {
        SDL_free(chunk);
        return nullptr;
    }
    chunk->alen = total_bytes;
    chunk->volume = MIX_MAX_VOLUME;
    int16_t* out = (int16_t*)chunk->abuf;
    for (int i = 0; i < frames; ++i) { out[i*2] = mono[i]; out[i*2 + 1] = mono[i]; }
    return chunk;
}




ClickParticle::ClickParticle(float x, float y, SDL_Color c) : x(x), y(y) {
    float angle = rand_float(0.0f, (float)M_PI * 2.0f);
    float speed = rand_float(2.0f, 6.0f);
    vx = std::cos(angle) * speed;
    vy = std::sin(angle) * speed;
    life = 1.0f;
    decay = rand_float(0.02f, 0.05f);
    size = rand_int(2, 4);
    color = c;
}
bool ClickParticle::update() { x += vx; y += vy; life -= decay; return life > 0.0f; }
void ClickParticle::draw(SDL_Renderer* r) {
    Uint8 a = (Uint8)std::clamp((int)(255.0f * life), 0, 255);
    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
    draw_filled_circle(r, (int)x, (int)y, size, with_alpha(color, a));
}




ASCIIClickParticle::ASCIIClickParticle(float x, float y) : x(x), y(y) {
    static const char* chars = "*#@&";
    ch = chars[rand_int(0, 3)];
    vx = rand_float(-1.5f, 1.5f);
    vy = rand_float(-2.0f, -0.5f);
    life = 1.0f;
    decay = rand_float(0.03f, 0.06f);
    color = { (Uint8)rand_int(150,255), (Uint8)rand_int(50,150), (Uint8)rand_int(50,150), 255 };
    size = rand_int(8, 12);
}
bool ASCIIClickParticle::update() { x += vx; y += vy; life -= decay; return life > 0.0f; }
void ASCIIClickParticle::draw(SDL_Renderer* r) {
    Uint8 a = (Uint8)std::clamp((int)(255.0f * life), 0, 255);
    TTF_Font* f = g_fonts.font(size, true, true);
    if (!f) return;
    draw_text_alpha(r, f, std::string(1, ch), color, (int)x, (int)y, a);
}




ASCIISparkle::ASCIISparkle(float x, float y, float w, float h)
    : x(x), y(y), width(w), height(h) {}
void ASCIISparkle::update(float dt) {
    dt = std::clamp(dt, 0.0f, 0.1f);
    if (dt <= 0.0f) return;

    float spawn_probability = 1.0f - std::exp(-3.0f * dt);
    if (rand_float(0.0f, 1.0f) < spawn_probability &&
        (int)particles.size() < max_particles) {
        P p;
        p.x = rand_float(x, x + width);
        p.y = rand_float(y, y + height);
        p.vx = rand_float(-3.0f, 3.0f);
        p.vy = (rand_int(0, 1) == 0 ? -1.0f : 1.0f) * rand_float(5.0f, 11.0f);
        p.life = p.lifetime = rand_float(3.0f, 5.0f);
        p.phase = rand_float(0.0f, (float)M_PI * 2.0f);
        p.twinkle_speed = rand_float(1.2f, 2.8f);
        p.radius = rand_float(1.0f, 1.8f);
        int color = rand_int(0, 2);
        p.color = color == 0 ? THEME.blurple
                : color == 1 ? THEME.nowplaying
                             : THEME.accent_green;
        particles.push_back(p);
    }

    for (auto it = particles.begin(); it != particles.end();) {
        it->x += it->vx * dt;
        it->y += it->vy * dt;
        it->phase += it->twinkle_speed * dt;
        it->life -= dt;
        if (it->life <= 0.0f ||
            it->x < x - 4.0f || it->x > x + width + 4.0f ||
            it->y < y - 4.0f || it->y > y + height + 4.0f)
            it = particles.erase(it);
        else ++it;
    }
}
void ASCIISparkle::draw(SDL_Renderer* r) {
    for (auto& p : particles) {
        float age = p.lifetime - p.life;
        float fade_in = std::clamp(age / 0.3f, 0.0f, 1.0f);
        float fade_out = std::clamp(p.life / 0.8f, 0.0f, 1.0f);
        fade_in = fade_in * fade_in * (3.0f - 2.0f * fade_in);
        fade_out = fade_out * fade_out * (3.0f - 2.0f * fade_out);
        float pulse = 0.78f + 0.22f * (0.5f + 0.5f * std::sin(p.phase));
        Uint8 alpha = (Uint8)std::clamp(
            (int)(150.0f * fade_in * fade_out * pulse), 0, 255);
        if (alpha == 0) continue;

        int px = (int)std::lround(p.x);
        int py = (int)std::lround(p.y);
        int radius = std::max(1, (int)std::lround(p.radius));
        draw_line_c(r, px - (int)std::lround(p.vx * 0.06f),
                    py - (int)std::lround(p.vy * 0.06f), px, py,
                    with_alpha(p.color, (Uint8)(alpha / 3)));
        draw_filled_circle(r, px, py, radius + 1,
                           with_alpha(p.color, (Uint8)(alpha / 4)));
        draw_filled_circle(r, px, py, radius, with_alpha(p.color, alpha));
    }
}




struct VisualizerP {
    float x=0, y=0, z=0;
    float vx=0, vy=0, vz=0;
    float life=1.0f, decay=0.02f, size=1.0f;
    float angle=0, speed=0, radius=0, rspd=0;
    float y_off=0;
    float r=255, g=255, b=255;
    float f1=0, f2=0, f3=0, f4=0, f5=0, f6=0;
    int   i1=0, i2=0;
    bool  b1=false, b2=false;
    char  ch = '*';
    std::vector<std::tuple<float,float,float>> trail;
    std::vector<std::pair<float,float>> segments;
    std::vector<std::vector<std::pair<float,float>>> branches;
    std::vector<VisualizerP> sub;
    std::string typ;
};

struct WatchdogsVisualizer::Impl {
    int width = 0, height = 0;
    int current_variant = 0;
    int last_variant   = -1;
    int fps_limit = 60;
    double last_frame_time = 0.0;
    double last_simulation_time = 0.0;
    float frame_dt = 1.0f / 60.0f;
    float audio_level = 0.0f;
    std::array<float, 5> cradle_angles{};
    std::array<float, 5> cradle_velocities{};
    bool cradle_initialized = false;
    double last_cycle_time = 0.0;
    float time = 0.0f;
    Mix_Chunk* click_sound = nullptr;

    std::vector<std::vector<std::string>> ascii_variants;
    std::vector<std::string> moon_arc;

    std::vector<VisualizerP> particles;
    std::vector<VisualizerP> matrix_drops;
    std::vector<VisualizerP> comets;
    std::vector<VisualizerP> explosions;
    std::vector<VisualizerP> rainbow_orbit;
    std::vector<VisualizerP> plasma;
    std::vector<VisualizerP> rainbow_snake;
    std::vector<VisualizerP> lightning;
    std::vector<VisualizerP> starfield;
    std::vector<VisualizerP> vortex;
    std::vector<VisualizerP> vortex_center;
    std::vector<VisualizerP> supernova;
    std::vector<VisualizerP> meteors;
    std::vector<VisualizerP> shooting_stars;
    std::vector<VisualizerP> constellation;
    std::vector<VisualizerP> planets;
    std::vector<VisualizerP> nebula;
    std::vector<VisualizerP> asteroids;
    std::vector<VisualizerP> slime_tendrils;
    std::vector<VisualizerP> traffic_cars;
    std::vector<std::array<float,3>> point_cloud;
    std::vector<std::array<float,4>> cloth_nodes;
    std::vector<std::array<float,4>> voronoi_seeds;
    float lorenz_x = 0.1f, lorenz_y = 0.0f, lorenz_z = 0.0f;

    SDL_Texture* buffer = nullptr;
    int buf_w = 0, buf_h = 0;
    std::unordered_map<std::string, SDL_Texture*> char_cache;

    SDL_Texture* cached_text(SDL_Renderer* r, char c, int size, Uint8 R, Uint8 G, Uint8 B) {
        char key[64];
        std::snprintf(key, sizeof(key), "%c_%d_%u_%u_%u", c, size, R, G, B);
        auto it = char_cache.find(key);
        if (it != char_cache.end()) return it->second;
        if (char_cache.size() > 512) {
            for (auto& [_, t] : char_cache) if (t) SDL_DestroyTexture(t);
            char_cache.clear();
        }
        TTF_Font* f = g_fonts.font(size, true, true);
        if (!f) return nullptr;
        SDL_Color col = {R,G,B,255};
        SDL_Surface* surf = TTF_RenderUTF8_Blended(f, std::string(1, c).c_str(), col);
        if (!surf) return nullptr;
        SDL_Texture* t = SDL_CreateTextureFromSurface(r, surf);
        SDL_FreeSurface(surf);
        char_cache[key] = t;
        return t;
    }
    ~Impl() {
        for (auto& [_, t] : char_cache) if (t) SDL_DestroyTexture(t);
        if (buffer) SDL_DestroyTexture(buffer);
        if (click_sound) Mix_FreeChunk(click_sound);
    }
    void reset_particles() {
        particles.clear(); matrix_drops.clear(); comets.clear();
        explosions.clear(); rainbow_orbit.clear(); plasma.clear();
        rainbow_snake.clear(); lightning.clear(); starfield.clear();
        vortex.clear(); vortex_center.clear(); supernova.clear();
        meteors.clear(); shooting_stars.clear(); constellation.clear();
        planets.clear(); nebula.clear(); asteroids.clear();
        slime_tendrils.clear(); traffic_cars.clear(); point_cloud.clear();
        cloth_nodes.clear(); voronoi_seeds.clear();
        lorenz_x = 0.1f; lorenz_y = 0.0f; lorenz_z = 0.0f;
        cradle_angles.fill(0.0f);
        cradle_velocities.fill(0.0f);
        cradle_initialized = false;
    }
};

static std::vector<std::vector<std::string>> build_ascii_variants() {
    std::vector<std::vector<std::string>> orig = {
        {
            "M   M EEEEE L   RRRR   OOO  M   M  SSS ",
            "MM MM E     L   R   R O   O MM MM S    ",
            "M M M EEEEE L   RRRR  O   O M M M  SSS ",
            "M   M E     L   R  R  O   O M   M      S",
            "M   M EEEEE LLL R  R   OOO  M   M  SSS "
        },
        {
            R"(   __  ___     __    ____                  )",
            R"(  /  |/  /__  / /   / __ \  ___  __ _  ___)",
            R"( / /|_/ / -_)/ /   / /_/ / / _ \/  ' \(__<)",
            R"(/_/  /_/ \__/_/   /_/ \_\ \___/_/_/_/___/)"
        },
        {
            "M   M EEEEE L   RRRR   OOO  M   M  SSS ",
            "MM MM E     L   R   R O   O MM MM S    ",
            "M M M EEEEE L   RRRR  O   O M M M  SSS ",
            "M   M E     L   R  R  O   O M   M      S",
            "M   M EEEEE LLL R  R   OOO  M   M  SSS "
        },
        {
            R"( __  __  ____  _      ____    ____    __  __  ____ )",
            R"(|  \/  || ___|| |    |  _ \  / __ \  |  \/  |/ ___|)",
            R"(| \  / ||  _| | |    | |_) | ||   || | \  / |\___)",
            R"(| |\/| || |__ | |___ |  _ <  ||   || | |\/| | ___)|)",
            R"(|_|  |_||____||_____||_| \_\ \___// |_|  |_||____/ )"
        },
        {
            R"(   __  ___     __    ____                  )",
            R"(  /  |/  /__  / /   / __ \  ___  __ _  ___)",
            R"( / /|_/ / -_)/ /   / /_/ / / _ \/  ' \(__<)",
            R"(/_/  /_/ \__/_/   /_/ \_\ \___/_/_/_/___/)"
        },
        {
            R"(  __  __       _  ____                    )",
            R"( |  \/  | ___ | ||  _ \  ___  _ __ ___  ___  )",
            R"( | |\/| |/ _ \| || |_)| / _ \| '_ ` _ \ / __| )",
            R"( | |  | || __/| ||  _ < |(_)|| | | | | \__ \ )",
            R"( |_|  |_|\___ |_||_| \_ \___/|_| |_| |_|___/ )"
        },
        {
            "M   M EEEEE L   RRRR   OOO  M   M  SSS ",
            "MM MM E     L   R   R O   O MM MM S    ",
            "M M M EEEEE L   RRRR  O   O M M M  SSS ",
            "M   M E     L   R  R  O   O M   M      S",
            "M   M EEEEE LLL R  R   OOO  M   M  SSS "
        },
        {
            "M   M EEEEE L   RRRR   OOO  M   M  SSS  ",
            "MM MM E     L   R   R O   O MM MM S     ",
            "M M M EEEEE L   RRRR  O   O M M M  SSS  ",
            "M   M E     L   R  R  O   O M   M     s",
            "M   M EEEEE LLL R  R   OOO  M   M  SSS "
        },
        {
            R"( __  __  ____  _      ____    ____    __  __   ____  )",
            R"(|  \/  || ___|| |    |  _ \  / __ \  |  \/  |/ ___| )",
            R"(| \  / ||  _| | |    | |_) | | | | | | \  / |\___  )",
            R"(| |\/| || |__ | |___ |  _ <  | |_| | | |\/| | ___)|)",
            R"(|_|  |_||____||_____||_| \_\ \____/  |_|  |_||____/ )"
        },
        {
            R"(   __  ___     __    ____                  )",
            R"(  /  |/  /__  / /   / __ \  ___  __ _  ___)",
            R"( / /|_/ / -_)/ /   / /_/ / / _ \/  ' \(__<)",
            R"(/_/  /_/ \__/_/   /_/ \_\ \___/_/_/_/___/)"
        },
        {
            R"(  __  __       _  ____                    )",
            R"( |  \/  | ___ | ||  _ \  ___  _ __ ___  ___  )",
            R"( | |\/| |/ _ \| || |_)| / _ \| '_ ` _ \ / __| )",
            R"( | |  | || __/| ||  _ < |(_)|| | | | | \__ \ )",
            R"( |_|  |_|\___ |_||_| \_ \___/|_| |_| |_|___/ )"
        },
        {
            "  +---+ +---+ +---+ +---+ +---+ +---+ +---+ ",
            "  | M | | E | | L | | R | | O | | M | | S | ",
            "  +---+ +---+ +---+ +---+ +---+ +---+ +---+ "
        },
        {
            "M   M EEEEE L   RRRR   OOO  M   M  SSS  ",
            "MM MM E     L   R   R O   O MM MM S     ",
            "M M M EEEEE L   RRRR  O   O M M M  SSS  ",
            "M   M E     L   R  R  O   O M   M     s",
            "M   M EEEEE LLL R  R   OOO  M   M  SSS "
        },
        {
            R"( __  __  ____  _      ____    ____    __  __   ____  )",
            R"(|  \/  || ___|| |    |  _ \  / __ \  |  \/  |/ ___| )",
            R"(| \  / ||  _| | |    | |_) | | | | | | \  / |\___  )",
            R"(| |\/| || |__ | |___ |  _ <  | |_| | | |\/| | ___)|)",
            R"(|_|  |_||____||_____||_| \_\ \____/  |_|  |_||____/ )"
        },
        {
            R"(   __  ___     __    ____                  )",
            R"(  /  |/  /__  / /   / __ \  ___  __ _  ___)",
            R"( / /|_/ / -_)/ /   / /_/ / / _ \/  ' \(__<)",
            R"(/_/  /_/ \__/_/   /_/ \_\ \___/_/_/_/___/)"
        },
    };
    auto doubled = orig;
    doubled.insert(doubled.end(), orig.begin(), orig.end());
    return doubled;
}

WatchdogsVisualizer::WatchdogsVisualizer(int w, int h) : impl_(new Impl) {
    impl_->width  = w;
    impl_->height = h;
    impl_->ascii_variants = build_ascii_variants();
    impl_->moon_arc = {
        "                 .--------------.",
        "             .---'  o         .    `---.",
        "          .-'    .    O  .           .    `-.",
        "       .-'      @@@@@@        .             `-.",
        "     .'@@  @@@@@@@@@@@       @@@@@@@   .      `.",
        "   .'@@@ @@@@@@@@@@@@@@     @@@@@@@@@           `.",
        "  /@@@  o @@@@@@@@@@@@@@     @@@@@@@@@      O     \\ ",
        " /           @@@@@@@@@@@@@@  @   @@@@@@@@@ @@        .  \\ "
    };
    impl_->click_sound = generate_click_sound();
    impl_->last_variant = -1;
    impl_->current_variant = 0;
}
WatchdogsVisualizer::~WatchdogsVisualizer() = default;

void WatchdogsVisualizer::cycle_variant(bool clicked) {
    impl_->current_variant = (impl_->current_variant + 1) % NUM_VARIANTS;
    if (clicked && impl_->click_sound) Mix_PlayChannel(-1, impl_->click_sound, 0);
    impl_->reset_particles();
    impl_->last_variant = -1;
}
void WatchdogsVisualizer::update_auto_cycle() {
    if (auto_cycle) {
        double now = now_seconds();
        if (now - impl_->last_cycle_time > auto_cycle_speed) {
            cycle_variant(false);
            impl_->last_cycle_time = now;
        }
    }
}

void WatchdogsVisualizer::set_fps_limit(int fps) {
    impl_->fps_limit = std::clamp(fps, 0, 240);
    impl_->last_frame_time = 0.0;
    impl_->last_simulation_time = 0.0;
}

void WatchdogsVisualizer::set_audio_level(float level, float bass_level) {
    float target = std::clamp(level * 4.0f + bass_level * 4.0f, 0.0f, 1.0f);
    float response = target > impl_->audio_level ? 0.55f : 0.18f;
    impl_->audio_level += (target - impl_->audio_level) * response;
}

void WatchdogsVisualizer::draw(SDL_Renderer* r, SDL_Rect rect) {
    Impl& I = *impl_;
    if (!I.buffer || I.buf_w != rect.w || I.buf_h != rect.h) {
        if (I.buffer) SDL_DestroyTexture(I.buffer);
        I.buffer = make_scratch(r, rect.w, rect.h);
        I.buf_w  = rect.w;
        I.buf_h  = rect.h;
        I.reset_particles();
        I.last_variant = -1;
        I.last_frame_time = 0.0;
        I.last_simulation_time = 0.0;
    }
    if (!I.buffer) return;
    double frame_time = now_seconds();
    if (I.fps_limit > 0 && I.last_frame_time > 0.0 &&
        frame_time - I.last_frame_time < 1.0 / I.fps_limit) {
        SDL_SetRenderTarget(r, nullptr);
        SDL_Rect dst = {rect.x, rect.y, rect.w, rect.h};
        SDL_RenderCopy(r, I.buffer, nullptr, &dst);
        return;
    }
    I.last_frame_time = frame_time;
    I.frame_dt = I.last_simulation_time > 0.0
        ? (float)std::clamp(frame_time - I.last_simulation_time, 0.001, 0.05)
        : 1.0f / 60.0f;
    I.last_simulation_time = frame_time;
    SDL_SetRenderTarget(r, I.buffer);
    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(r, 5, 5, 8, 255);
    SDL_RenderClear(r);

    I.time += I.frame_dt;
    int W = rect.w, H = rect.h;
    int v = I.current_variant;
    if (v != I.last_variant) { I.reset_particles(); I.last_variant = v; }
    const auto& current_ascii = I.ascii_variants[v % I.ascii_variants.size()];

    switch (v) {
    case 0: {
        if ((int)I.particles.size() < 100)
            I.particles.push_back({ (float)rand_int(0,W), (float)rand_int(0,H), 0, 0,0,0, 1,0, rand_float(1,3) });
        for (auto& p : I.particles) {
            p.x -= p.size;
            if (p.x < 0) p.x = (float)W;
            draw_filled_circle(r, (int)p.x, (int)p.y, (int)p.size, {255,0,0,255});
        }
    } break;
    case 1: {
        if ((int)I.particles.size() < 120)
            I.particles.push_back({ (float)rand_int(0,W), (float)rand_int(-50,0), 0, 0,0,0, 1,0, rand_float(0.5f,2.0f) });
        for (auto& p : I.particles) {
            p.y += p.size; p.x += p.size * 0.3f;
            if (p.y > H) { p.y = 0; p.x = rand_int(-50, W); }
            draw_filled_circle(r, (int)p.x, (int)p.y, 1, {255,255,255,255});
        }
    } break;
    case 2: {
        for (int i = 0; i < 5; ++i)
            I.particles.push_back({ (float)rand_int(0,W), (float)H, 0, 0,0,0, 1.0f, 0.02f, rand_float(1,3) });
        for (auto it = I.particles.begin(); it != I.particles.end();) {
            it->y -= it->size; it->life -= 0.02f;
            if (it->life <= 0) { it = I.particles.erase(it); continue; }
            draw_filled_circle(r, (int)it->x, (int)it->y, (int)(15 * it->life),
                               {(Uint8)(255*it->life),(Uint8)(150*it->life),(Uint8)(50*it->life),255});
            ++it;
        }
    } break;
    case 3: {
        if ((int)I.matrix_drops.size() < 40)
            I.matrix_drops.push_back({ (float)rand_int(0,W), (float)rand_int(0,H), 0, 0,0,0, 1,0, rand_float(2,5) });
        static const char* charset = "01$#@!%&*";
        for (auto& d : I.matrix_drops) {
            d.y += d.size;
            if (d.y > H) d.y = 0;
            char ch = charset[rand_int(0, 8)];
            SDL_Texture* t = I.cached_text(r, ch, 12, 0, 255, 0);
            if (t) { int tw, th; SDL_QueryTexture(t, nullptr, nullptr, &tw, &th);
                     SDL_Rect dst = { (int)d.x, (int)d.y, tw, th }; SDL_RenderCopy(r, t, nullptr, &dst); }
        }
    } break;
    case 4: {
        for (size_t i = 0; i < I.moon_arc.size(); ++i)
            draw_text_alpha(r, g_fonts.font(12,false,true), I.moon_arc[i],
                            {40,60,120,255}, W - 450, H - 120 + (int)i*12, 255);
        if (rand_float(0,1) > 0.94f) {
            VisualizerP c;
            c.x = (float)rand_int(0, W/2); c.y = -20;
            c.vx = rand_float(5,9); c.vy = rand_float(3,6);
            c.r = 200; c.g = 230; c.b = 255; c.size = 8;
            I.comets.push_back(c);
        }
        for (auto it = I.comets.begin(); it != I.comets.end();) {
            it->x += it->vx; it->y += it->vy;
            it->trail.push_back({it->x, it->y, 1.0f});
            if (it->trail.size() > 15) it->trail.erase(it->trail.begin());
            for (auto& t : it->trail) {
                std::get<2>(t) -= 0.05f;
                float lf = std::get<2>(t);
                if (lf > 0) draw_filled_circle(r, (int)std::get<0>(t), (int)std::get<1>(t), (int)(8*lf), {0,(Uint8)(100 + 100*lf),255,255});
            }
            draw_filled_circle(r, (int)it->x, (int)it->y, 8, {200,230,255,255});
            draw_circle_ring  (r, (int)it->x, (int)it->y, 12, 2, {0,150,255,255});
            if (it->y > H - 60 && it->x > W - 400) {
                for (int k = 0; k < 18; ++k) {
                    float ang = rand_float(0.0f, (float)M_PI * 2.0f);
                    float spd = rand_float(2.0f, 6.0f);
                    VisualizerP p;
                    p.x = it->x; p.y = it->y;
                    p.vx = std::cos(ang) * spd;
                    p.vy = std::sin(ang) * spd;
                    p.life  = 1.0f;
                    p.decay = 0.035f;
                    p.size  = (float)rand_int(1, 3);
                    p.r = 100; p.g = 200; p.b = 255;
                    I.explosions.push_back(p);
                }
                it = I.comets.erase(it);
            } else if (it->y > H + 50 || it->x > W + 50) it = I.comets.erase(it);
            else ++it;
        }
        static const char* expl_chars = "# *@";
        for (auto it = I.explosions.begin(); it != I.explosions.end();) {
            it->x += it->vx; it->y += it->vy; it->life -= it->decay;
            if (it->life <= 0) { it = I.explosions.erase(it); continue; }
            if (rand_float(0,1) > 0.5f) {
                char ch = expl_chars[rand_int(0, 3)];
                Uint8 a = (Uint8)std::clamp((int)(255.0f * it->life), 0, 255);
                draw_text_alpha(r, g_fonts.font(12,false,true), std::string(1,ch),
                                {(Uint8)it->r,(Uint8)it->g,(Uint8)it->b,255}, (int)it->x, (int)it->y, a);
            } else {
                Uint8 a = (Uint8)std::clamp((int)(255.0f * it->life), 0, 255);
                draw_filled_circle(r, (int)it->x, (int)it->y, (int)it->size,
                                   {(Uint8)it->r,(Uint8)it->g,(Uint8)it->b,a});
            }
            ++it;
        }
    } break;
    case 5: {
        int cx = W/2, cy = H/2;
        if ((int)I.rainbow_orbit.size() < 80) {
            VisualizerP p;
            p.angle = rand_float(0, 2*(float)M_PI);
            p.radius = rand_float(std::min(W,H)*0.25f, std::min(W,H)*0.38f);
            p.speed = rand_float(0.01f,0.03f);
            p.rspd  = rand_float(-0.3f,0.3f);
            p.r = rand_int(100,255); p.g = rand_int(100,255); p.b = rand_int(100,255);
            p.size = rand_int(2,5);
            I.rainbow_orbit.push_back(p);
        }
        for (auto& p : I.rainbow_orbit) {
            p.angle += p.speed; p.radius += p.rspd + I.audio_level * 1.2f;
            float mind = std::min(W,H)*0.25f, maxd = std::min(W,H)*0.42f;
            if (p.radius < mind) { p.radius = maxd; p.rspd = rand_float(-0.3f,0.3f); }
            if (p.radius > maxd) { p.radius = mind; p.rspd = rand_float(-0.3f,0.3f); }
            int x = cx + (int)(std::cos(p.angle) * p.radius);
            int y = cy + (int)(std::sin(p.angle) * p.radius);
            draw_filled_circle(r, x, y, (int)p.size, {(Uint8)p.r,(Uint8)p.g,(Uint8)p.b,255});
        }
    } break;
    case 6: {
        if ((int)I.plasma.size() < 80) {
            VisualizerP p;
            p.x = rand_int(0,W); p.y = rand_int(0,H);
            p.vx = rand_float(-4,4); p.vy = rand_float(-4,4);
            p.life = 1.0f; p.r = rand_int(200,255); p.g = 0; p.b = rand_int(200,255);
            p.size = rand_int(3,7);
            I.plasma.push_back(p);
        }
        for (auto it = I.plasma.begin(); it != I.plasma.end();) {
            it->x += it->vx; it->y += it->vy;
            it->vx += rand_float(-0.2f,0.2f); it->vy += rand_float(-0.2f,0.2f);
            it->life -= 0.005f;
            if (it->x<0||it->x>W||it->y<0||it->y>H||it->life<=0) { it = I.plasma.erase(it); continue; }
            SDL_Color c = {(Uint8)it->r,(Uint8)it->g,(Uint8)it->b,255};
            draw_filled_circle(r, (int)it->x, (int)it->y, (int)it->size, c);
            for (int k = 1; k <= 3; ++k)
                draw_filled_circle(r, (int)(it->x - it->vx*k), (int)(it->y - it->vy*k), std::max(1,(int)it->size - k), c);
            ++it;
        }
    } break;
    case 7: {
        if ((int)I.rainbow_snake.size() < 60) {
            for (int i = 0; i < 60; ++i) {
                float xpos = 50 + (i/60.0f) * (W - 100);
                float cp = i / 60.0f;
                SDL_Color col;
                if      (cp < 1/7.f) col = {255,0,0,255};
                else if (cp < 2/7.f) col = {255,165,0,255};
                else if (cp < 3/7.f) col = {255,255,0,255};
                else if (cp < 4/7.f) col = {0,255,0,255};
                else if (cp < 5/7.f) col = {0,0,255,255};
                else if (cp < 6/7.f) col = {75,0,130,255};
                else                 col = {238,130,238,255};
                VisualizerP p;
                p.x = xpos; p.y = rand_int(50, H-50);
                p.f1 = xpos; p.f2 = p.y;
                p.angle = rand_float(0, 2*(float)M_PI);
                p.f3 = i * 0.1f; p.speed = rand_float(0.01f,0.015f);
                p.r = col.r; p.g = col.g; p.b = col.b;
                p.size = rand_int(2,5);
                p.f4 = rand_float(30,50); p.f5 = rand_float(0.3f,0.7f);
                I.rainbow_snake.push_back(p);
            }
        }
        float tv = I.time * 0.25f;
        for (auto& p : I.rainbow_snake) {
            p.trail.push_back({p.x, p.y, 1.0f});
            if (p.trail.size() > 5) p.trail.erase(p.trail.begin());
            p.angle += p.speed;
            float wx = std::sin(tv*1.5f + p.f3) * 20;
            float wy = std::cos(tv*2.0f + p.f3) * 15;
            float twist = p.f5 * std::sin(tv*1.2f + p.f1*0.02f);
            p.x = p.f1 + wx + twist*10;
            p.y = p.f2 + wy + std::sin(p.angle)*10;
            if (p.x < 30) p.x = 30; if (p.x > W-30) p.x = W-30;
            if (p.y < 30) p.y = 30; if (p.y > H-30) p.y = H-30;
            for (auto& t : p.trail) {
                std::get<2>(t) -= 0.02f;
                float lf = std::get<2>(t);
                if (lf > 0) draw_filled_circle(r, (int)std::get<0>(t), (int)std::get<1>(t),
                        std::max(1,(int)(p.size*lf*0.6f)),
                        {(Uint8)(p.r*lf),(Uint8)(p.g*lf),(Uint8)(p.b*lf),255});
            }
            draw_filled_circle(r, (int)p.x, (int)p.y, (int)p.size, {(Uint8)p.r,(Uint8)p.g,(Uint8)p.b,255});
        }
        if (rand_float(0,1) > 0.5f) {
            auto sorted = I.rainbow_snake;
            std::sort(sorted.begin(), sorted.end(), [](const VisualizerP& a, const VisualizerP& b){ return a.f1 < b.f1; });
            for (size_t i = 0; i + 1 < sorted.size(); ++i) {
                auto& p1 = sorted[i]; auto& p2 = sorted[i+1];
                float dx = p1.x - p2.x, dy = p1.y - p2.y;
                if (std::sqrt(dx*dx + dy*dy) < 100 && rand_float(0,1) > 0.3f)
                    draw_line_c(r, (int)p1.x,(int)p1.y,(int)p2.x,(int)p2.y,
                        {(Uint8)((p1.r+p2.r)/2),(Uint8)((p1.g+p2.g)/2),(Uint8)((p1.b+p2.b)/2),255});
            }
        }
    } break;
    case 8: {
        if (rand_float(0,1) > 0.92f) {
            int n = rand_int(1,3);
            for (int i = 0; i < n; ++i) {
                VisualizerP b;
                b.segments.push_back({ (float)rand_int(50,W-50), 0 });
                b.life = rand_float(0.8f, 1.2f);
                b.i1 = rand_int(2,4);
                b.r = rand_int(200,255); b.g = rand_int(200,255); b.b = 255;
                I.lightning.push_back(b);
            }
        }
        for (auto it = I.lightning.begin(); it != I.lightning.end();) {
            it->life -= 0.015f;
            if (it->life > 0.6f && (int)it->segments.size() < rand_int(12,18)) {
                auto [lx,ly] = it->segments.back();
                float nx = lx + rand_int(-35,35);
                float ny = ly + rand_int(20,40);
                it->segments.push_back({nx,ny});
            }
            int th = std::max(1, (int)(it->i1 * it->life));
            SDL_Color c = {(Uint8)it->r,(Uint8)it->g,(Uint8)it->b,255};
            for (size_t i = 0; i + 1 < it->segments.size(); ++i) {
                draw_line_c(r, (int)it->segments[i].first, (int)it->segments[i].second,
                               (int)it->segments[i+1].first, (int)it->segments[i+1].second, c);
                if (it->life > 0.5f)
                    draw_line_c(r, (int)it->segments[i].first, (int)it->segments[i].second,
                                   (int)it->segments[i+1].first, (int)it->segments[i+1].second, {255,255,255,255});
            }
            if (it->life <= 0) it = I.lightning.erase(it); else ++it;
        }
    } break;
    case 9: {
        if ((int)I.starfield.size() < 150)
            I.starfield.push_back({ (float)rand_int(0,W), (float)rand_int(0,H), rand_float(0.1f,1.0f), 0,0,0, 1,0, rand_float(1,3) });
        for (auto& s : I.starfield) {
            s.z -= 0.01f;
            if (s.z <= 0) { s.x = rand_int(0,W); s.y = rand_int(0,H); s.z = 1.0f; }
            int sz = (int)(4 * s.z);
            int x = (int)(s.x + (s.x - W/2) * s.size * 0.01f);
            int y = (int)(s.y + (s.y - H/2) * s.size * 0.01f);
            if (x >= 0 && x < W && y >= 0 && y < H) {
                Uint8 b = (Uint8)(255*s.z);
                draw_filled_circle(r, x, y, sz, {b,b,b,255});
            }
        }
    } break;
    case 10: {
        int cx = W/2, cy = H/2;
        if ((int)I.vortex.size() < 80) {
            for (int i = 0; i < 3; ++i) {
                VisualizerP p;
                p.angle = rand_float(0, 2*(float)M_PI);
                p.radius = rand_float(std::min(W,H)*0.1f, std::min(W,H)*0.36f);
                p.speed = rand_float(0.03f,0.08f);
                p.y_off = rand_float(-H/4, H/4);
                p.r = rand_int(50,150); p.g = rand_int(100,255); p.b = rand_int(200,255);
                p.size = rand_int(3,6); p.life = rand_float(0.7f,1.0f);
                I.vortex.push_back(p);
            }
        }
        for (auto& p : I.vortex) {
            p.angle += p.speed; p.radius -= 0.1f; p.life -= 0.002f;
            if (p.radius < 20 || p.life <= 0) {
                p.radius = rand_float(std::min(W,H)*0.3f, std::min(W,H)*0.42f); p.life = rand_float(0.7f,1.0f);
                p.y_off = rand_float(-H/4, H/4);
            }
            int x = cx + (int)(std::cos(p.angle) * p.radius);
            int y = cy + (int)(std::sin(p.angle) * p.radius * 0.3f + p.y_off);
            Uint8 bright = (Uint8)std::min(255.0f, 200 * (p.radius/100));
            SDL_Color c = {(Uint8)std::min(255,(int)p.r + bright/2), (Uint8)p.g, (Uint8)p.b, 255};
            draw_filled_circle(r, x, y, (int)p.size, c);
        }
        draw_filled_circle(r, cx, cy, 10, {150,150,255,255});
        draw_circle_ring  (r, cx, cy, 15, 2, {100,100,200,255});
    } break;
    case 11: {
        if (I.supernova.empty())
            I.supernova.push_back({ (float)(W/2), (float)(H/2), 0,0,0,1,0,0, 0,10 });
        for (auto& sn : I.supernova) {
            sn.size += 2;
            if (sn.size < 400)
                draw_circle_ring(r, (int)sn.x, (int)sn.y, (int)sn.size, 2, {255,200,100,255});
            else sn.size = 20;
            if ((int)sn.sub.size() < 200) {
                for (int i = 0; i < 5; ++i) {
                    float ang = rand_float(0, 2*(float)M_PI);
                    float spd = rand_float(3,8);
                    VisualizerP p;
                    p.x = sn.x; p.y = sn.y;
                    p.vx = std::cos(ang)*spd; p.vy = std::sin(ang)*spd;
                    p.life = rand_float(0.8f,1.5f);
                    p.r = rand_int(200,255); p.g = rand_int(100,200); p.b = 0;
                    p.size = rand_int(2,5);
                    sn.sub.push_back(p);
                }
            }
            for (auto it = sn.sub.begin(); it != sn.sub.end();) {
                it->x += it->vx; it->y += it->vy; it->life -= 0.01f;
                if (it->x<0||it->x>W||it->y<0||it->y>H||it->life<=0) { it = sn.sub.erase(it); continue; }
                draw_filled_circle(r, (int)it->x, (int)it->y, (int)it->size,
                                   {(Uint8)it->r,(Uint8)it->g,(Uint8)it->b,255});
                ++it;
            }
        }
    } break;
    case 12: {
        int cx = W / 2, cy = H / 2;
        float radius_limit = std::max(8.0f, std::min(W, H) * 0.43f);
        float pulse = I.audio_level * radius_limit * 0.34f;
        for (int ring = 0; ring < 6; ++ring) {
            float radius = radius_limit * (0.25f + ring * 0.13f)
                         + std::sin(I.time * (1.2f + ring * 0.08f) - ring) * 3.0f
                         + pulse;
            draw_circle_ring(r, cx, cy, (int)radius, 1 + (ring == 0),
                             hsv_to_rgb(0.42f + ring * 0.035f + I.audio_level * 0.08f,
                                        0.72f, 0.45f + ring * 0.08f));
        }
        for (int i = 0; i < 48; ++i) {
            float angle = i * 2.0f * (float)M_PI / 48.0f + I.time * 0.18f;
            float wave = 0.5f + 0.5f * std::sin(I.time * 2.0f + i * 0.53f);
            float radius = radius_limit * (0.22f + wave * 0.48f) + pulse;
            int x = cx + (int)(std::cos(angle) * radius);
            int y = cy + (int)(std::sin(angle) * radius * 0.55f);
            draw_filled_circle(r, x, y, 2 + (int)(wave * 2),
                               hsv_to_rgb(0.45f + wave * 0.24f + I.audio_level * 0.1f, 0.7f, 1.0f));
        }
        draw_filled_circle(r, cx, cy, 5 + (int)(pulse * 0.25f), THEME.accent_green);
    } break;
    case 13: {
        int cx = W / 2, cy = H / 2;
        int spokes = 24;
        float max_radius = std::min(W, H) * 0.46f;
        float rotation = I.time * 0.25f;
        for (int i = 0; i < spokes; ++i) {
            float angle = i * 2.0f * (float)M_PI / spokes + rotation;
            float amplitude = 0.42f + 0.12f * std::sin(I.time * 1.5f + i * 0.7f)
                            + I.audio_level * 0.42f;
            float inner = max_radius * 0.12f;
            float outer = max_radius * std::clamp(amplitude, 0.2f, 0.86f);
            int x1 = cx + (int)(std::cos(angle) * inner);
            int y1 = cy + (int)(std::sin(angle) * inner * 0.58f);
            int x2 = cx + (int)(std::cos(angle) * outer);
            int y2 = cy + (int)(std::sin(angle) * outer * 0.58f);
            SDL_Color color = hsv_to_rgb(0.12f + i / (float)spokes * 0.28f
                                         + I.audio_level * 0.08f, 0.68f, 0.92f);
            draw_line_c(r, x1, y1, x2, y2, color);
            draw_filled_circle(r, x2, y2, 2 + (int)(I.audio_level * 3.0f), color);
        }
        draw_circle_ring(r, cx, cy, (int)(max_radius * 0.18f), 2, THEME.accent);
        draw_filled_circle(r, cx, cy, 4 + (int)(I.audio_level * 5.0f), THEME.text);
    } break;
    case 14: {
        if (I.supernova.empty()) { VisualizerP s; s.f1 = 1.0f; I.supernova.push_back(s); }
        if (rand_float(0,1) > 0.92f) {
            for (int i = 0; i < rand_int(1,4); ++i) {
                int gv = rand_int(0,2);
                SDL_Color mc = (gv==0)? SDL_Color{255,215,0,255}
                             : (gv==1)? SDL_Color{255,200,50,255}
                                      : SDL_Color{255,165,0,255};
                VisualizerP m;
                m.x = rand_int(W/4, W); m.y = rand_int(-100, -20);
                float av = rand_float(-0.5f, 0.5f);
                m.vx = rand_float(-8,-4) + av;
                m.vy = rand_float(5,9) + std::abs(av*2);
                m.size = rand_int(6,12);
                m.r = mc.r; m.g = mc.g; m.b = mc.b;
                m.i1 = rand_int(12,20); m.i2 = rand_int(3,7);
                m.f1 = rand_float(0, 2*(float)M_PI);
                m.f2 = rand_float(-0.1f, 0.1f);
                I.meteors.push_back(m);
            }
        }
        for (auto it = I.meteors.begin(); it != I.meteors.end();) {
            it->x += it->vx; it->y += it->vy;
            it->f1 += it->f2; it->vy += 0.05f;
            it->vx += rand_float(-0.03f, 0.03f);
            for (int k = 0; k < 2; ++k)
                it->trail.push_back({it->x + rand_float(-2,2), it->y + rand_float(-2,2), rand_float(0.7f,1.0f)});
            while (it->trail.size() > 30) it->trail.erase(it->trail.begin());
            for (auto& t : it->trail) {
                std::get<2>(t) -= 0.02f;
                float lf = std::get<2>(t);
                if (lf > 0)
                    draw_filled_circle(r, (int)std::get<0>(t), (int)std::get<1>(t),
                        std::max(1,(int)(it->size*lf*0.5f)),
                        {(Uint8)it->r,(Uint8)(it->g*lf),(Uint8)(it->b*lf),255});
            }
            draw_filled_circle(r, (int)it->x, (int)it->y, it->i1, {(Uint8)it->r,(Uint8)(it->g*0.7f),0,255});
            draw_filled_circle(r, (int)it->x, (int)it->y, (int)it->size - 1, {255,255,200,255});
            draw_filled_circle(r, (int)it->x, (int)it->y, (int)it->size, {(Uint8)it->r,(Uint8)it->g,(Uint8)it->b,255});
            if (it->y > H + 100 || it->x < -100 || it->x > W + 100) it = I.meteors.erase(it);
            else ++it;
        }
        for (int i = 0; i < W / 10; ++i) {
            int x = i * 10;
            int y = H - 20 + (int)(std::sin(I.time*5.0f + i)*5);
            SDL_Color fc = {(Uint8)rand_int(200,255),(Uint8)rand_int(100,150),0,255};
            draw_line_c(r, x, y, x+5, y, fc);
        }
    } break;
    case 15: {
        if (rand_float(0,1) > 0.94f) {
            SDL_Color c = hsv_to_rgb(rand_float(0,1), 1.0f, 1.0f);
            VisualizerP m;
            m.x = rand_int(0,W); m.y = rand_int(-50,-10);
            m.vx = rand_float(-3,3); m.vy = rand_float(4,8);
            m.size = rand_int(4,8);
            m.r = c.r; m.g = c.g; m.b = c.b;
            I.meteors.push_back(m);
        }
        for (auto it = I.meteors.begin(); it != I.meteors.end();) {
            it->x += it->vx; it->y += it->vy;
            it->trail.push_back({it->x, it->y, 0.8f});
            while (it->trail.size() > 20) it->trail.erase(it->trail.begin());
            for (auto& t : it->trail) {
                std::get<2>(t) -= 0.03f;
                float lf = std::get<2>(t);
                if (lf > 0)
                    draw_filled_circle(r, (int)std::get<0>(t), (int)std::get<1>(t),
                        std::max(1,(int)(it->size*lf*0.6f)),
                        {(Uint8)(it->r*lf),(Uint8)(it->g*lf),(Uint8)(it->b*lf),255});
            }
            draw_filled_circle(r, (int)it->x, (int)it->y, (int)it->size, {255,255,255,255});
            draw_filled_circle(r, (int)it->x, (int)it->y, (int)it->size - 1, {(Uint8)it->r,(Uint8)it->g,(Uint8)it->b,255});
            if (it->y > H + 50 || it->x < -50 || it->x > W + 50) it = I.meteors.erase(it);
            else ++it;
        }
    } break;
    case 16: {
        if (rand_float(0,1) > 0.92f) {
            VisualizerP s;
            s.x = rand_int(0,W); s.y = -20;
            s.vx = rand_float(3,7) * (rand_int(0,1) ? -1 : 1);
            s.vy = rand_float(4,9);
            s.life = 1.0f;
            s.r = 255; s.g = rand_int(150,255); s.b = rand_int(50,150);
            s.size = rand_int(5,10);
            I.shooting_stars.push_back(s);
        }
        auto draw_star = [&](int cx, int cy, int size, SDL_Color col) {
            std::vector<SDL_Point> pts;
            for (int i = 0; i < 5; ++i) {
                float a = i * 4 * (float)M_PI / 5 - (float)M_PI / 2;
                pts.push_back({ (int)(cx + std::cos(a)*size), (int)(cy + std::sin(a)*size) });
                a += 2*(float)M_PI/10;
                pts.push_back({ (int)(cx + std::cos(a)*size*0.4f), (int)(cy + std::sin(a)*size*0.4f) });
            }
            for (size_t i = 0; i < pts.size(); ++i)
                draw_line_c(r, pts[i].x, pts[i].y, pts[(i+1)%pts.size()].x, pts[(i+1)%pts.size()].y, col);
        };
        std::vector<VisualizerP> spawned;
        for (auto it = I.shooting_stars.begin(); it != I.shooting_stars.end();) {
            it->x += it->vx; it->y += it->vy;
            it->trail.push_back({it->x, it->y, 0.7f});
            while (it->trail.size() > 25) it->trail.erase(it->trail.begin());
            for (auto& t : it->trail) {
                std::get<2>(t) -= 0.03f;
                float lf = std::get<2>(t);
                if (lf > 0)
                    draw_filled_circle(r, (int)std::get<0>(t), (int)std::get<1>(t),
                        std::max(1,(int)(it->size*lf*0.5f)),
                        {(Uint8)(it->r*lf),(Uint8)(it->g*lf),(Uint8)(it->b*lf),255});
            }
            draw_star((int)it->x, (int)it->y, (int)it->size, {(Uint8)it->r,(Uint8)it->g,(Uint8)it->b,255});
            bool do_burst = (it->y > H - 100) || (it->y > H/2 && rand_float(0,1) > 0.98f);
            if (do_burst && !it->b1) {
                it->b1 = true;
                for (int k = 0; k < rand_int(6,12); ++k) {
                    float ang = rand_float(0, 2*(float)M_PI);
                    float spd = rand_float(2,5);
                    VisualizerP s;
                    s.x = it->x; s.y = it->y;
                    s.vx = std::cos(ang)*spd; s.vy = std::sin(ang)*spd;
                    s.life = 0.6f;
                    s.r = it->r; s.g = it->g; s.b = it->b;
                    s.size = it->size/2 + 1; s.b1 = true;
                    spawned.push_back(s);
                }
                it = I.shooting_stars.erase(it);
            } else if (it->y > H + 50 || it->x < -50 || it->x > W + 50) it = I.shooting_stars.erase(it);
            else ++it;
        }
        for (auto& s : spawned) I.shooting_stars.push_back(s);
    } break;
    case 17: {
        if ((int)I.constellation.size() < 30) {
            for (int i = 0; i < 30; ++i) {
                VisualizerP s;
                s.x = rand_int(50, W-50); s.y = rand_int(50, H-50);
                s.life = rand_float(0.5f, 1.0f);
                I.constellation.push_back(s);
            }
        }
        for (auto& s : I.constellation) {
            s.life += rand_float(-0.02f, 0.02f);
            s.life = std::clamp(s.life, 0.3f, 1.0f);
            Uint8 b = (Uint8)(255 * s.life);
            int sz = rand_int(2,4);
            draw_filled_circle(r, (int)s.x, (int)s.y, sz, {b,b,b,255});
        }
        for (size_t i = 0; i + 1 < I.constellation.size(); ++i) {
            if (rand_float(0,1) > 0.85f) {
                auto& s1 = I.constellation[i];
                auto& s2 = I.constellation[i+1];
                draw_line_c(r, (int)s1.x, (int)s1.y, (int)s2.x, (int)s2.y, {100,100,255,255});
            }
        }
    } break;
    case 18: {
        if (I.supernova.empty()) { VisualizerP p; p.x = W/2; p.y = H/2; p.f1 = 0; p.f2 = 150; I.supernova.push_back(p); }
        for (auto& pn : I.supernova) {
            pn.f1 += 0.05f;
            for (int i = 0; i < 2; ++i) {
                float a = pn.f1 + i*(float)M_PI;
                int ex = (int)(pn.x + std::cos(a)*pn.f2);
                int ey = (int)(pn.y + std::sin(a)*pn.f2*0.3f);
                draw_line_c(r, (int)pn.x, (int)pn.y, ex, ey, {100,200,255,255});
                draw_line_c(r, (int)pn.x, (int)pn.y, ex, ey, {200,255,255,255});
            }
            draw_filled_circle(r, (int)pn.x, (int)pn.y, 8, {255,255,255,255});
            draw_circle_ring  (r, (int)pn.x, (int)pn.y, 12, 2, {100,150,255,255});
        }
    } break;
    case 19: {
        if (I.planets.empty()) {
            for (int i = 0; i < 5; ++i) {
                VisualizerP pl;
                pl.angle = rand_float(0, 2*(float)M_PI);
                pl.radius = 80 + i*40; pl.speed = 0.02f - i*0.003f;
                pl.size = rand_int(5,15);
                pl.r = rand_int(100,255); pl.g = rand_int(100,255); pl.b = rand_int(100,255);
                pl.b1 = (i == 2);
                I.planets.push_back(pl);
            }
        }
        int sx = W/2, sy = H/2;
        draw_filled_circle(r, sx, sy, 30, {255,200,0,255});
        draw_filled_circle(r, sx, sy, 25, {255,255,200,255});
        for (auto& pl : I.planets) {
            pl.angle += pl.speed;
            int x = sx + (int)(std::cos(pl.angle)*pl.radius);
            int y = sy + (int)(std::sin(pl.angle)*pl.radius*0.4f);
            draw_filled_circle(r, x, y, (int)pl.size, {(Uint8)pl.r,(Uint8)pl.g,(Uint8)pl.b,255});
            if (pl.b1) draw_circle_ring(r, x, y, (int)(pl.size*1.5f), 1, {200,200,200,255});
        }
    } break;
    case 20: {
        if ((int)I.nebula.size() < 100) {
            for (int i = 0; i < 5; ++i) {
                VisualizerP n;
                n.x = rand_int(0,W); n.y = rand_int(0,H);
                n.vx = rand_float(-0.5f, 0.5f); n.vy = rand_float(-0.5f, 0.5f);
                n.life = rand_float(0.5f, 1.0f);
                n.r = rand_int(100,200); n.g = rand_int(50,150); n.b = rand_int(150,255);
                n.size = rand_int(20,50);
                I.nebula.push_back(n);
            }
        }
        for (auto it = I.nebula.begin(); it != I.nebula.end();) {
            it->x += it->vx; it->y += it->vy; it->life -= 0.001f;
            if (it->life <= 0 || it->x < -50 || it->x > W+50 || it->y < -50 || it->y > H+50) { it = I.nebula.erase(it); continue; }
            float lf = it->life;
            int sz = (int)(it->size*lf);
            if (sz > 0) {
                SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
                draw_filled_circle(r, (int)it->x, (int)it->y, sz,
                                   {(Uint8)(it->r*lf),(Uint8)(it->g*lf),(Uint8)(it->b*lf),60});
            }
            ++it;
        }
    } break;
    case 21: {
        if (rand_float(0,1) > 0.9f) {
            for (int i = 0; i < rand_int(1,3); ++i) {
                VisualizerP c;
                c.x = rand_int(0,W); c.y = rand_int(-20,0);
                c.vx = rand_float(-4,4); c.vy = rand_float(3,7);
                c.r = rand_int(200,255); c.g = rand_int(200,255); c.b = 255;
                I.comets.push_back(c);
            }
        }
        for (auto it = I.comets.begin(); it != I.comets.end();) {
            it->x += it->vx; it->y += it->vy;
            it->trail.push_back({it->x, it->y, 0.6f});
            while (it->trail.size() > 30) it->trail.erase(it->trail.begin());
            for (auto& t : it->trail) {
                std::get<2>(t) -= 0.02f;
                float lf = std::get<2>(t);
                if (lf > 0)
                    draw_filled_circle(r, (int)std::get<0>(t), (int)std::get<1>(t), 3,
                        {(Uint8)(it->r*lf),(Uint8)(it->g*lf),(Uint8)(it->b*lf),255});
            }
            draw_filled_circle(r, (int)it->x, (int)it->y, 5, {255,255,255,255});
            draw_filled_circle(r, (int)it->x, (int)it->y, 4, {(Uint8)it->r,(Uint8)it->g,(Uint8)it->b,255});
            if (it->y > H+50 || it->x < -50 || it->x > W+50) it = I.comets.erase(it);
            else ++it;
        }
    } break;
    case 22: {
        if ((int)I.starfield.size() < 120) {
            for (int i = 0; i < 5; ++i) {
                VisualizerP s;
                s.x = rand_int(0,W); s.y = rand_int(0,H);
                s.r = rand_int(200,255); s.g = rand_int(200,255); s.b = rand_int(200,255);
                s.size = rand_int(1,3);
                I.starfield.push_back(s);
            }
        }
        int cx = W/2, cy = H/2;
        for (auto& s : I.starfield) {
            float dx = cx - s.x, dy = cy - s.y;
            float d = std::sqrt(dx*dx + dy*dy) + 10;
            s.vx += dx/d * 0.05f; s.vy += dy/d * 0.05f;
            s.vx *= 0.99f; s.vy *= 0.99f;
            s.x += s.vx; s.y += s.vy;
            if (s.x < 0 || s.x > W || s.y < 0 || s.y > H) {
                s.x = rand_int(0,W); s.y = rand_int(0,H); s.vx = s.vy = 0;
            }
            draw_filled_circle(r, (int)s.x, (int)s.y, (int)s.size, {(Uint8)s.r,(Uint8)s.g,(Uint8)s.b,255});
        }
    } break;
    case 23: {
        if (I.supernova.empty()) { VisualizerP s; s.x = W/2; s.y = H/2; I.supernova.push_back(s); }
        auto& sun = I.supernova[0];
        draw_filled_circle(r, (int)sun.x, (int)sun.y, 40, {255,200,0,255});
        draw_filled_circle(r, (int)sun.x, (int)sun.y, 35, {255,255,150,255});
        if (rand_float(0,1) > 0.95f) {
            float a = rand_float(0, 2*(float)M_PI);
            VisualizerP fl;
            fl.x = sun.x + std::cos(a)*40; fl.y = sun.y + std::sin(a)*40;
            fl.vx = std::cos(a)*rand_float(2,6); fl.vy = std::sin(a)*rand_float(2,6);
            fl.life = 1.0f; fl.r = 255; fl.g = rand_int(100,200); fl.b = 0;
            fl.size = rand_int(3,8);
            sun.sub.push_back(fl);
        }
        for (auto it = sun.sub.begin(); it != sun.sub.end();) {
            it->x += it->vx; it->y += it->vy; it->life -= 0.02f;
            if (it->life <= 0) it = sun.sub.erase(it);
            else { draw_filled_circle(r, (int)it->x, (int)it->y, (int)(it->size*it->life), {255,(Uint8)(200*it->life),0,255}); ++it; }
        }
    } break;
    case 24: {
        for (int band = 0; band < 3; ++band) {
            int yb = H/4 + band*50;
            for (int x = 0; x < W; x += 5) {
                int y = yb + (int)(std::sin(x*0.05f + I.time*2 + band)*20 + std::cos(x*0.1f + I.time)*10);
                draw_filled_circle(r, x, y, 3, {0, (Uint8)(200 + band*20), (Uint8)(100 + band*30), 255});
            }
        }
    } break;
    case 25: {
        if (I.supernova.size() < 2) {
            I.supernova.clear();
            VisualizerP a; a.x = W/2 - 80; a.y = H/2; a.angle = 0; a.radius = 80; a.r = 255; a.g = 200; a.b = 100;
            VisualizerP b; b.x = W/2 + 80; b.y = H/2; b.angle = (float)M_PI; b.radius = 80; b.r = 100; b.g = 200; b.b = 255;
            I.supernova.push_back(a); I.supernova.push_back(b);
        }
        for (auto& s : I.supernova) {
            s.angle += 0.02f;
            s.x = W/2 + std::cos(s.angle)*s.radius;
            s.y = H/2 + std::sin(s.angle)*s.radius*0.5f;
            draw_filled_circle(r, (int)s.x, (int)s.y, 20, {(Uint8)s.r,(Uint8)s.g,(Uint8)s.b,255});
            draw_filled_circle(r, (int)s.x, (int)s.y, 15, {255,255,255,255});
        }
        if (I.supernova.size() == 2)
            draw_line_c(r, (int)I.supernova[0].x, (int)I.supernova[0].y,
                           (int)I.supernova[1].x, (int)I.supernova[1].y, {255,255,200,255});
    } break;
    case 26: {
        if ((int)I.vortex.size() < 150) {
            for (int i = 0; i < 5; ++i) {
                VisualizerP p;
                p.angle = rand_float(0, 2*(float)M_PI);
                p.radius = rand_float(100, 300);
                p.speed = 0.03f + p.radius*0.0001f;
                p.r = 255; p.g = rand_int(100,200); p.b = 0;
                I.vortex.push_back(p);
            }
        }
        int cx = W/2, cy = H/2;
        draw_filled_circle(r, cx, cy, 40, {0,0,0,255});
        for (auto it = I.vortex.begin(); it != I.vortex.end();) {
            it->angle += it->speed; it->radius -= 0.5f;
            if (it->radius < 30) { it->radius = rand_float(200, 300); it->angle = rand_float(0, 2*(float)M_PI); }
            int x = cx + (int)(std::cos(it->angle)*it->radius);
            int y = cy + (int)(std::sin(it->angle)*it->radius*0.3f);
            draw_filled_circle(r, x, y, 2, {(Uint8)it->r,(Uint8)it->g,(Uint8)it->b,255});
            ++it;
        }
    } break;
    case 27: {
        if ((int)I.asteroids.size() < 50) {
            for (int i = 0; i < 3; ++i) {
                VisualizerP a;
                a.x = rand_int(0,W); a.y = -10;
                a.vx = rand_float(-3,3); a.vy = rand_float(1,4);
                a.size = rand_int(4,10);
                a.angle = rand_float(0, 2*(float)M_PI);
                a.speed = rand_float(-0.1f, 0.1f);
                a.r = rand_int(100,200); a.g = rand_int(80,150); a.b = rand_int(50,100);
                I.asteroids.push_back(a);
            }
        }
        for (auto it = I.asteroids.begin(); it != I.asteroids.end();) {
            it->x += it->vx; it->y += it->vy; it->angle += it->speed;
            std::vector<SDL_Point> pts;
            for (int i = 0; i < 8; ++i) {
                float a = it->angle + i*(float)M_PI/4;
                float rr = it->size * (0.7f + 0.3f*std::sin(i*2));
                pts.push_back({ (int)(it->x + std::cos(a)*rr), (int)(it->y + std::sin(a)*rr) });
            }
            SDL_Color col = {(Uint8)it->r,(Uint8)it->g,(Uint8)it->b,255};
            for (size_t i = 0; i < pts.size(); ++i)
                draw_line_c(r, pts[i].x, pts[i].y, pts[(i+1)%pts.size()].x, pts[(i+1)%pts.size()].y, col);
            if (it->y > H+50 || it->x < -50 || it->x > W+50) it = I.asteroids.erase(it);
            else ++it;
        }
    } break;
    case 28: {
        int sx = W/2, sy = H/2;
        draw_filled_circle(r, sx, sy, 30, {255,255,100,255});
        float t = std::fmod(I.time, 10.0f);
        int px = sx - 120 + (int)(t*24);
        int py = sy;
        if (px >= 0 && px <= W) {
            draw_filled_circle(r, px, py, 12, {5,5,8,255});
            SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
            draw_filled_circle(r, sx, sy, 15, {0,0,0,100});
        }
    } break;
    case 29: {
        if ((int)I.plasma.size() < 80) {
            for (int i = 0; i < 3; ++i) {
                VisualizerP p;
                p.x = rand_int(0,W); p.y = rand_int(0,H);
                p.life = rand_float(0.5f, 1.0f);
                p.r = rand_int(200,255); p.g = rand_int(200,255); p.b = 255;
                p.size = rand_int(10, 30);
                I.plasma.push_back(p);
            }
        }
        for (auto it = I.plasma.begin(); it != I.plasma.end();) {
            it->life -= 0.002f;
            if (it->life <= 0) {
                for (int k = 0; k < 10; ++k) {
                    float ang = rand_float(0.0f, (float)M_PI * 2.0f);
                    float spd = rand_float(1.8f, 3.8f);
                    VisualizerP p;
                    p.x = it->x; p.y = it->y;
                    p.vx = std::cos(ang) * spd;
                    p.vy = std::sin(ang) * spd;
                    p.life  = 0.45f;
                    p.decay = 0.02f;
                    p.size  = 2.0f;
                    p.r = 255; p.g = 255; p.b = 255;
                    I.explosions.push_back(p);
                }
                it = I.plasma.erase(it); continue;
            }
            float lf = it->life;
            int sz = (int)(it->size*lf);
            SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
            draw_filled_circle(r, (int)it->x, (int)it->y, sz, {(Uint8)(it->r*lf),(Uint8)(it->g*lf),(Uint8)(it->b*lf),80});
            ++it;
        }
        for (auto it = I.explosions.begin(); it != I.explosions.end();) {
            it->x += it->vx; it->y += it->vy; it->life -= it->decay;
            if (it->life <= 0) it = I.explosions.erase(it);
            else { draw_filled_circle(r, (int)it->x, (int)it->y, (int)it->size,
                                      {(Uint8)it->r,(Uint8)it->g,(Uint8)it->b,255}); ++it; }
        }
    } break;





    case 30: {
        int cx = W/2;
        const int strands = 18;
        float step = std::max(1.0f, (H - 20.0f) / (strands - 1));
        float y0 = (H - step * (strands - 1)) * 0.5f;
        float amplitude = std::min(70.0f, W * 0.12f);
        for (int i = 0; i < strands; ++i) {
            float phase = I.time * 2.0f + i * 0.32f;
            int y  = (int)(y0 + i * step);
            int x1 = cx + (int)(std::sin(phase) * amplitude);
            int x2 = cx + (int)(std::sin(phase + (float)M_PI) * amplitude);
            if (i % 3 == 0)
                draw_line_c(r, x1, y, x2, y, {140, 140, 160, 255});
            draw_filled_circle(r, x1, y, 4, {255, 100, 200, 255});
            draw_filled_circle(r, x2, y, 4, {100, 200, 255, 255});
        }
    } break;
    case 31: {
        int cx = W/2, cy = H/2, N = 72;
        for (int i = 0; i < N; ++i) {
            float a  = i * 2.0f * (float)M_PI / N + I.time * 0.6f;
            float v  = std::abs(std::sin(I.time * 3.0f + i * 0.5f)) * 55.0f
                     + 12.0f + I.audio_level * 190.0f;
            int x1 = cx + (int)(std::cos(a) * 60.0f);
            int y1 = cy + (int)(std::sin(a) * 60.0f);
            int x2 = cx + (int)(std::cos(a) * (60.0f + v));
            int y2 = cy + (int)(std::sin(a) * (60.0f + v));
            draw_line_c(r, x1, y1, x2, y2, hsv_to_rgb(i / (float)N, 1.0f, 1.0f));
        }
    } break;
    case 32: {
        int cx = W/2, cy = H/2;
        for (int s = 0; s < 8; ++s) {
            float baseA = s * 2.0f * (float)M_PI / 8.0f + I.time * 0.3f;
            for (int i = 0; i < 22; ++i) {
                float rad = 30.0f + i * 12.0f;
                float a = baseA + std::sin(I.time + i * 0.4f) * 0.5f;
                int x = cx + (int)(std::cos(a) * rad);
                int y = cy + (int)(std::sin(a) * rad);
                draw_filled_circle(r, x, y, 4, hsv_to_rgb(i / 22.0f + I.time * 0.1f, 1.0f, 1.0f));
            }
        }
    } break;
    case 33: {
        if (rand_float(0,1) > 0.94f) {
            int cx = rand_int(W/4, 3*W/4);
            int cy = rand_int(H/4, 3*H/4);
            SDL_Color c = hsv_to_rgb(rand_float(0,1), 1.0f, 1.0f);
            for (int k = 0; k < 44; ++k) {
                float a = rand_float(0.0f, 2.0f*(float)M_PI);
                float spd = rand_float(2.0f, 7.0f);
                VisualizerP p;
                p.x = cx; p.y = cy;
                p.vx = std::cos(a) * spd; p.vy = std::sin(a) * spd;
                p.life = 1.0f; p.decay = 0.02f;
                p.r = c.r; p.g = c.g; p.b = c.b;
                p.size = (float)rand_int(2, 4);
                I.explosions.push_back(p);
            }
        }
        for (auto it = I.explosions.begin(); it != I.explosions.end();) {
            it->x += it->vx; it->y += it->vy;
            it->vy += 0.1f;
            it->vx *= 0.98f; it->vy *= 0.98f;
            it->life -= 0.015f;
            if (it->life <= 0) { it = I.explosions.erase(it); continue; }
            int sz = std::max(1, (int)(it->size * it->life));
            draw_filled_circle(r, (int)it->x, (int)it->y, sz,
                {(Uint8)(it->r*it->life),(Uint8)(it->g*it->life),(Uint8)(it->b*it->life),255});
            ++it;
        }
    } break;
    case 34: {
        if (rand_float(0,1) > 0.95f) {
            VisualizerP rp;
            rp.x = (float)rand_int(50, W-50);
            rp.y = (float)rand_int(50, H-50);
            rp.life = 1.0f; rp.decay = 0.012f; rp.size = 5;
            rp.r = 100; rp.g = 200; rp.b = 255;
            I.supernova.push_back(rp);
        }
        for (auto it = I.supernova.begin(); it != I.supernova.end();) {
            it->size += 1.6f;
            it->life -= it->decay;
            if (it->life <= 0) { it = I.supernova.erase(it); continue; }
            Uint8 a = (Uint8)std::clamp((int)(255 * it->life), 0, 255);
            draw_circle_ring(r, (int)it->x, (int)it->y, (int)it->size, 2,
                             {(Uint8)it->r, (Uint8)it->g, (Uint8)it->b, a});
            ++it;
        }
    } break;
    case 35: {
        int cx = W/2, cy = H/2;
        for (int i = 0; i < 14; ++i) {
            float z = std::fmod(i * 0.1f + I.time * 0.5f, 1.2f);
            if (z < 0.05f) continue;
            float sz = 40.0f / z;
            int x = cx - (int)(sz * 2.0f);
            int y = cy - (int)(sz * 1.2f);
            int w = (int)(sz * 4.0f);
            int h = (int)(sz * 2.4f);
            Uint8 a = (Uint8)std::clamp((int)(255 * (1.2f - z)), 0, 255);
            SDL_Color c = {100, 200, 255, a};
            draw_line_c(r, x, y, x+w, y, c);
            draw_line_c(r, x+w, y, x+w, y+h, c);
            draw_line_c(r, x+w, y+h, x, y+h, c);
            draw_line_c(r, x, y+h, x, y, c);
        }
    } break;
    case 36: {
        if ((int)I.plasma.size() < 14) {
            for (int i = 0; i < 4; ++i) {
                VisualizerP p;
                p.x = rand_float(W*0.2f, W*0.8f);
                p.y = rand_float(H*0.2f, H*0.8f);
                p.vx = rand_float(-0.4f, 0.4f);
                p.vy = rand_float(-0.6f, -0.15f);
                p.size = rand_float(50, 90);
                p.f1 = rand_float(0, 6.28f);
                p.f2 = rand_float(0.03f, 0.06f);
                int hue = rand_int(0, 2);
                if      (hue == 0) { p.r = 255; p.g = 80;  p.b = 40;  }
                else if (hue == 1) { p.r = 255; p.g = 160; p.b = 40;  }
                else               { p.r = 200; p.g = 60;  p.b = 220; }
                p.life = 1.0f; p.decay = 0.0f;
                I.plasma.push_back(p);
            }
        }
        for (auto& p : I.plasma) {
            p.f1 += p.f2;
            p.x  += p.vx + std::sin(p.f1) * 0.5f;
            p.y  += p.vy;
            if (p.y < -p.size) {
                p.y = H + p.size;
                p.x = rand_float(W*0.15f, W*0.85f);
                p.vx = rand_float(-0.4f, 0.4f);
            }
            if (p.x < p.size*0.4f)          p.vx = std::abs(p.vx);
            if (p.x > W - p.size*0.4f)      p.vx = -std::abs(p.vx);
            if (rand_float(0,1) > 0.99f)    p.vy = rand_float(-0.6f, -0.15f);
        }
        SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_ADD);
        for (auto& p : I.plasma) {
            for (int k = 0; k < 10; ++k) {
                float ff = 1.0f - k / 10.0f;
                int rr = (int)(p.size * ff);
                Uint8 a = (Uint8)(22 * ff);
                draw_filled_circle(r, (int)p.x, (int)p.y, rr,
                                   {(Uint8)p.r, (Uint8)p.g, (Uint8)p.b, a});
            }
        }
    } break;
    case 37: {
        int N = 5;
        int baseY = std::max(8, H / 12);
        int len = std::max(1, H - baseY - 24);
        int spacing = std::max(0, std::min(50, (W - 40) / (N - 1)));
        int startX = W/2 - (N-1)*spacing/2;
        int side_room = std::max(0, std::min(startX - 20,
                            W - 20 - (startX + (N-1)*spacing)));
        len = std::min(len, (int)(side_room / std::sin(0.7f)));
        if (!I.cradle_initialized) {
            I.cradle_angles = {0.52f, -0.24f, 0.16f, -0.11f, 0.07f};
            I.cradle_initialized = true;
        }
        const float gravity = 450.0f;
        const float radius = std::max(4.0f, std::min(20.0f, spacing * 0.4f));
        std::array<float, 5> bob_x{}, bob_y{};
        for (int i = 0; i < N; ++i) {
            float acceleration = -(gravity / std::max(1, len)) * std::sin(I.cradle_angles[i]);
            acceleration += I.audio_level * (i == 0 ? 5.0f : 1.6f)
                          * std::sin(I.time * 7.0f - i * 0.8f);
            I.cradle_velocities[i] += acceleration * I.frame_dt;
            I.cradle_angles[i] += I.cradle_velocities[i] * I.frame_dt;
            I.cradle_velocities[i] *= 0.999f;
            int pivot_x = startX + i * spacing;
            bob_x[i] = pivot_x + std::sin(I.cradle_angles[i]) * len;
            bob_y[i] = baseY + std::cos(I.cradle_angles[i]) * len;
        }
        for (int i = 0; i + 1 < N; ++i) {
            float dx = bob_x[i + 1] - bob_x[i];
            float dy = bob_y[i + 1] - bob_y[i];
            float vx_i = I.cradle_velocities[i] * len * std::cos(I.cradle_angles[i]);
            float vx_j = I.cradle_velocities[i + 1] * len * std::cos(I.cradle_angles[i + 1]);
            if (dx * dx + dy * dy <= 4.0f * radius * radius &&
                (vx_j - vx_i) * dx < 0.0f) {
                std::swap(I.cradle_velocities[i], I.cradle_velocities[i + 1]);
            }
        }
        for (int i = 0; i < N; ++i) {
            int px = startX + i * spacing;
            int bx = std::clamp((int)bob_x[i], 0, std::max(0, W - 1));
            int by = std::clamp((int)bob_y[i], 0, std::max(0, H - 1));
            draw_line_c(r, px, baseY, bx, by, THEME.border);
            SDL_Color c = hsv_to_rgb(0.42f + i * 0.035f, 0.68f, 0.9f);
            draw_filled_circle(r, bx, by, (int)radius, c);
            draw_filled_circle(r, bx - (int)(radius * 0.3f), by - (int)(radius * 0.3f),
                               std::max(2, (int)(radius * 0.3f)), {235, 248, 242, 210});
        }
        draw_line_c(r, startX - 30, baseY, startX + (N-1)*spacing + 30, baseY, {80, 80, 80, 255});
    } break;
    case 38: {
        if (I.planets.empty()) {
            for (int i = 0; i < 4; ++i) {
                VisualizerP p;
                p.x = rand_float(50, W-50); p.y = rand_float(50, H-50);
                p.vx = rand_float(-5,5); p.vy = rand_float(-5,5);
                p.size = 12;
                p.r = rand_int(100,255); p.g = rand_int(100,255); p.b = rand_int(100,255);
                I.planets.push_back(p);
            }
        }
        for (auto& p : I.planets) {
            p.x += p.vx; p.y += p.vy;
            if (p.x < p.size || p.x > W - p.size) { p.vx *= -1; p.x = std::clamp(p.x, p.size, W - p.size); }
            if (p.y < p.size || p.y > H - p.size) { p.vy *= -1; p.y = std::clamp(p.y, p.size, H - p.size); }
            p.trail.push_back({p.x, p.y, 1.0f});
            if (p.trail.size() > 20) p.trail.erase(p.trail.begin());
            for (auto& t : p.trail) {
                std::get<2>(t) -= 0.05f;
                float lf = std::get<2>(t);
                if (lf > 0)
                    draw_filled_circle(r, (int)std::get<0>(t), (int)std::get<1>(t),
                        std::max(1, (int)(p.size * lf * 0.5f)),
                        {(Uint8)(p.r*lf), (Uint8)(p.g*lf), (Uint8)(p.b*lf), 255});
            }
            draw_filled_circle(r, (int)p.x, (int)p.y, (int)p.size,
                               {(Uint8)p.r,(Uint8)p.g,(Uint8)p.b,255});
        }
    } break;
    case 39: {
        int cx = W/2, baseY = H - 40;
        std::function<void(int,int,float,float,int)> draw_branch =
            [&](int x, int y, float len, float angle, int depth) {
            if (depth <= 0 || len < 4.0f) return;
            int x2 = x + (int)(std::cos(angle) * len);
            int y2 = y - (int)(std::sin(angle) * len);
            Uint8 g = (Uint8)std::clamp(150 + depth * 15, 0, 255);
            draw_line_c(r, x, y, x2, y2, {100, g, 80, 255});
            float sway = std::sin(I.time * 1.5f + depth * 0.7f) * 0.12f;
            draw_branch(x2, y2, len * 0.75f, angle - 0.4f + sway, depth - 1);
            draw_branch(x2, y2, len * 0.75f, angle + 0.4f + sway, depth - 1);
        };
        draw_branch(cx, baseY, 90.0f, -(float)M_PI/2.0f, 7);
    } break;
    case 40: {
        int cx = W/2, cy = H/2;
        float A = std::min(W,H) * 0.38f;
        for (int i = 0; i < 280; ++i) {
            float t = i * 0.045f + I.time * 0.8f;
            int x = cx + (int)(std::sin(t * 3.0f) * A);
            int y = cy + (int)(std::sin(t * 2.0f + (float)M_PI/4.0f) * A);
            draw_filled_circle(r, x, y, 3, hsv_to_rgb(i / 280.0f, 1.0f, 1.0f));
        }
    } break;
    case 41: {
        int cx = W/2, cy = H/2;
        float max_radius = std::min(W * 0.42f, H * 0.78f);
        for (int arm = 0; arm < 3; ++arm) {
            for (int i = 0; i < 90; ++i) {
                float t   = i * 0.1f;
                float rad = i * (max_radius / 89.0f);
                float a   = t + arm * 2.0f*(float)M_PI / 3.0f + I.time * 0.2f;
                int x = cx + (int)(std::cos(a) * rad);
                int y = cy + (int)(std::sin(a) * rad * 0.55f);
                Uint8 b = (Uint8)std::clamp(255 - i * 2, 0, 255);
                SDL_Color c = (arm == 0) ? SDL_Color{255, 200, 100, b}
                            : (arm == 1) ? SDL_Color{200, 100, 255, b}
                                         : SDL_Color{100, 200, 255, b};
                draw_filled_circle(r, x, y, 2, c);
            }
        }
        draw_filled_circle(r, cx, cy, 12, {255, 255, 220, 255});
    } break;
    case 42: {
        int cx = W/2, cy = H/2;
        for (int poly = 0; poly < 6; ++poly) {
            int N = 3 + poly;
            float rad = std::min(W, H) * (0.14f + poly * 0.055f);
            float rot = I.time * (0.5f + poly * 0.2f);
            SDL_Color c = hsv_to_rgb(poly / 6.0f, 1.0f, 1.0f);
            for (int i = 0; i < N; ++i) {
                float a1 = rot + i * 2.0f*(float)M_PI / N;
                float a2 = rot + (i+1) * 2.0f*(float)M_PI / N;
                int x1 = cx + (int)(std::cos(a1) * rad);
                int y1 = cy + (int)(std::sin(a1) * rad);
                int x2 = cx + (int)(std::cos(a2) * rad);
                int y2 = cy + (int)(std::sin(a2) * rad);
                draw_line_c(r, x1, y1, x2, y2, c);
                draw_filled_circle(r, x1, y1, 2, c);
            }
        }
    } break;
    case 43: {
        for (int i = 0; i < 12; ++i) {
            float phase = I.time * 2.5f - i * 0.35f;
            float h = std::abs(std::sin(phase));
            int x = 60 + i * ((W - 120) / 11);
            int y = H/2 - (int)(h * (H/3));
            int sz = 12 + (int)((1.0f - h) * 6);
            std::vector<SDL_Point> pts = {
                {x, y - sz}, {x + sz, y}, {x, y + sz}, {x - sz, y}
            };
            SDL_Color c = hsv_to_rgb(i / 12.0f, 0.9f, 1.0f);
            for (int k = 0; k < 4; ++k)
                draw_line_c(r, pts[k].x, pts[k].y, pts[(k+1)%4].x, pts[(k+1)%4].y, c);
        }
    } break;
    case 44: {
        for (int x = 0; x < W; x += 4) {
            float t = I.time * 0.5f;
            int y1 = H/3 + (int)(std::sin(x * 0.01f + t) * 40.0f
                                + std::cos(x * 0.02f + t*1.5f) * 20.0f);
            SDL_Color base = hsv_to_rgb(0.4f + std::sin(x * 0.005f + t) * 0.15f, 0.85f, 0.95f);
            for (int k = 0; k < 22; ++k) {
                int y = y1 + k * 3;
                SDL_Color c = base;
                c.a = (Uint8)(150 * (1.0f - k / 22.0f));
                draw_filled_circle(r, x, y, 2, c);
            }
        }
    } break;
    case 45: {
        int cx = W/2, cy = H/2;
        float golden = 2.399963f;
        int N = 520;
        float scale = std::min(W,H) * 0.44f / std::sqrt((float)N);
        float rot   = I.time * 0.15f;
        for (int i = 0; i < N; ++i) {
            float a   = i * golden + rot;
            float rad = scale * std::sqrt((float)i);
            int x = cx + (int)(std::cos(a) * rad);
            int y = cy + (int)(std::sin(a) * rad);
            float hue   = std::fmod(i / 40.0f + I.time * 0.1f, 1.0f);
            SDL_Color c = hsv_to_rgb(hue, 0.85f, 1.0f);
            float pulse = 0.7f + 0.3f * std::sin(I.time * 2.0f - i * 0.05f);
            int sz = (int)(2 + 2 * pulse);
            draw_filled_circle(r, x, y, sz, c);
        }
        draw_filled_circle(r, cx, cy, 5, {255, 255, 200, 255});
    } break;
    case 46: {
        int cx = W/2, cy = H/2;
        float rot = I.time * 0.8f;
        float S = std::min(W, H) * 0.34f;
        float verts[8][3] = {{-1,-1,-1},{1,-1,-1},{1,1,-1},{-1,1,-1},
                             {-1,-1, 1},{1,-1, 1},{1,1, 1},{-1,1, 1}};
        int edges[12][2] = {{0,1},{1,2},{2,3},{3,0},{4,5},{5,6},{6,7},{7,4},
                            {0,4},{1,5},{2,6},{3,7}};
        int proj[8][2];
        for (int i = 0; i < 8; ++i) {
            float x = verts[i][0], y = verts[i][1], z = verts[i][2];
            float x1 =  x * std::cos(rot) - z * std::sin(rot);
            float z1 =  x * std::sin(rot) + z * std::cos(rot);
            float y1 =  y * std::cos(rot*0.7f) - z1 * std::sin(rot*0.7f);
            float z2 =  y * std::sin(rot*0.7f) + z1 * std::cos(rot*0.7f);
            float d = 3.0f + z2;
            proj[i][0] = cx + (int)(x1 * S / d);
            proj[i][1] = cy + (int)(y1 * S / d);
        }
        for (int e = 0; e < 12; ++e)
            draw_line_c(r, proj[edges[e][0]][0], proj[edges[e][0]][1],
                           proj[edges[e][1]][0], proj[edges[e][1]][1], {100, 200, 255, 255});
    } break;
    case 47: {
        int cx = W/2;
        for (int strand = 0; strand < 3; ++strand) {
            for (int y = 0; y < H; y += 2) {
                float t = y * 0.02f + I.time * 3.0f + strand * 2.1f;
                float swing = 0.22f + I.audio_level * 0.18f;
                int x = cx + (int)(std::sin(t) * W * swing
                    + std::sin(t * 1.7f + strand) * W * 0.08f);
                SDL_Color c = hsv_to_rgb(y / (float)H + I.time * 0.1f
                                         + strand * 0.28f, 1.0f, 1.0f);
                draw_filled_circle(r, x, y, 2 + (int)(I.audio_level * 2.0f), c);
            }
        }
    } break;
    case 48: {
        if ((int)I.meteors.size() < 60 && rand_float(0,1) > 0.4f) {
            VisualizerP p;
            p.x = rand_float(0, W);
            p.y = -10;
            p.vx = rand_float(-1.0f, 1.0f);
            p.vy = rand_float(0.8f, 2.0f);
            p.angle = rand_float(0, 6.28f);
            p.speed = rand_float(-0.05f, 0.05f);
            p.size = rand_float(6, 12);
            p.f1 = rand_float(0, 6.28f);
            p.f2 = rand_float(0.02f, 0.05f);
            p.life = 1.0f; p.decay = 0.0f;
            I.meteors.push_back(p);
        }
        for (auto it = I.meteors.begin(); it != I.meteors.end();) {
            it->f1 += it->f2;
            it->x  += it->vx + std::sin(it->f1) * 0.8f;
            it->y  += it->vy;
            it->angle += it->speed;
            if (it->x < -20)      it->x = W + 20;
            if (it->x > W + 20)   it->x = -20;
            if (it->y > H + 20) { it = I.meteors.erase(it); continue; }
            int sz = (int)it->size;
            std::vector<SDL_Point> pts;
            for (int k = 0; k < 4; ++k) {
                float a = it->angle + k * (float)M_PI / 2.0f;
                pts.push_back({ (int)(it->x + std::cos(a) * sz),
                                (int)(it->y + std::sin(a) * sz) });
            }
            SDL_Color c = {255, 160, 200, 220};
            for (int k = 0; k < 4; ++k) {
                draw_line_c(r, pts[k].x, pts[k].y,
                               pts[(k+1)%4].x, pts[(k+1)%4].y, c);
                draw_line_c(r, (int)it->x, (int)it->y,
                               pts[k].x, pts[k].y, {255,200,220,180});
            }
            draw_filled_circle(r, (int)it->x, (int)it->y, 2, {255,100,140,255});
            ++it;
        }
    } break;
    case 49: {
        int cx = W/2, cy = H/2;
        int N = 96;
        float R0 = std::min(W,H) * 0.15f;
        for (int i = 0; i < N; ++i) {
            float a = i * 2.0f * (float)M_PI / N;
            float h = std::abs(std::sin(I.time * 3.0f + i * 0.3f)) *
                      (0.4f + 0.6f * std::abs(std::cos(i * 0.17f + I.time * 0.5f)));
            float inner = R0;
            float outer = R0 + h * std::min(W,H) * 0.35f;
            int x1 = cx + (int)(std::cos(a) * inner);
            int y1 = cy + (int)(std::sin(a) * inner);
            int x2 = cx + (int)(std::cos(a) * outer);
            int y2 = cy + (int)(std::sin(a) * outer);
            SDL_Color c = hsv_to_rgb(i / (float)N, 1.0f, 1.0f);
            draw_line_c(r, x1, y1, x2, y2, c);
            draw_filled_circle(r, x2, y2, 3, c);
        }
        draw_circle_ring(r, cx, cy, (int)R0,        2, {200, 200, 255, 180});
        draw_circle_ring(r, cx, cy, (int)R0 - 8,    1, {100, 100, 200, 120});
        draw_filled_circle(r, cx, cy, (int)R0 - 12, {15, 15, 30, 255});
    } break;
    case 50: {
        if ((int)I.meteors.size() < 150) {
            for (int i = 0; i < 4; ++i) {
                VisualizerP p;
                p.x = W/2 + rand_float(-20, 20);
                p.y = H - 50;
                p.vx = rand_float(-3, 3);
                p.vy = -rand_float(5, 12);
                p.life = 1.0f; p.decay = 0.01f;
                p.r = (float)rand_int(100,255); p.g = (float)rand_int(150,255); p.b = 255;
                p.size = (float)rand_int(2, 5);
                I.meteors.push_back(p);
            }
        }
        for (auto it = I.meteors.begin(); it != I.meteors.end();) {
            it->vy += 0.22f;
            it->x  += it->vx;
            it->y  += it->vy;
            it->life -= it->decay;
            if (it->life <= 0 || it->y > H + 20) { it = I.meteors.erase(it); continue; }
            draw_filled_circle(r, (int)it->x, (int)it->y, (int)it->size,
                {(Uint8)(it->r*it->life),(Uint8)(it->g*it->life),255,255});
            ++it;
        }
        for (int i = 0; i < 8; ++i) {
            int xx = W/2 + rand_int(-40, 40);
            draw_filled_circle(r, xx, H - 40, 3, {100, 180, 255, 120});
        }
    } break;
    case 51: {
        int cx = W/2, cy = H/2;
        draw_filled_circle(r, cx, cy, 14, {255, 200, 100, 255});
        draw_filled_circle(r, cx, cy, 10, {255, 255, 200, 255});
        for (int i = 0; i < 3; ++i) {
            float tilt = i * 2.0f*(float)M_PI / 3.0f;
            for (int j = 0; j < 40; ++j) {
                float t  = j * 0.15f + I.time * 2.0f;
                float px = std::cos(t) * 100.0f;
                float py = std::sin(t) * 100.0f;
                float rx = px * std::cos(tilt) - py * std::sin(tilt);
                int x = cx + (int)rx;
                int y = cy + (int)(py * 0.35f + std::sin(tilt) * rx * 0.2f);
                SDL_Color c = (i==0) ? SDL_Color{255,100,100,200}
                            : (i==1) ? SDL_Color{100,255,100,200}
                                     : SDL_Color{100,100,255,200};
                draw_filled_circle(r, x, y, 2, c);
            }
            float t = I.time * 2.0f + i * 2.0f;
            float px = std::cos(t) * 100.0f;
            float py = std::sin(t) * 100.0f;
            float rx = px * std::cos(tilt) - py * std::sin(tilt);
            int x = cx + (int)rx;
            int y = cy + (int)(py * 0.35f + std::sin(tilt) * rx * 0.2f);
            SDL_Color ec = (i==0) ? SDL_Color{255,80,80,255}
                         : (i==1) ? SDL_Color{80,255,80,255}
                                  : SDL_Color{80,80,255,255};
            draw_filled_circle(r, x, y, 5, ec);
        }
    } break;
    case 52: {
        int N  = 40;
        int bw = W / N;
        for (int i = 0; i < N; ++i) {
            float wave = std::sin(I.time * 3.0f + i * 0.4f) * 0.5f + 0.5f;
            float gain = 0.25f + I.audio_level * 3.5f;
            int h = (int)(wave * gain * (H * 0.6f)) + 8;
            int x = i * bw;
            int y = H - h;
            SDL_Color c = hsv_to_rgb(i / (float)N, 1.0f, 1.0f);
            for (int yy = y; yy < H; yy += 3)
                draw_filled_circle(r, x + bw/2, yy, bw/3, c);
        }
    } break;
    case 53: {
        int cx = W/2, cy = H/2;
        for (int i = 0; i < 240; ++i) {
            float seed = i * 0.137f;
            float a = std::fmod(seed * 100.0f, 2.0f*(float)M_PI);
            float z = std::fmod(seed + I.time * 0.6f, 1.0f);
            if (z < 0.03f) continue;
            float ca = std::max(0.001f, std::abs(std::cos(a)));
            float sa = std::max(0.001f, std::abs(std::sin(a)));
            float edge_x = std::max(0.0f, W * 0.5f - 2.0f) / ca;
            float edge_y = std::max(0.0f, H * 0.5f - 2.0f) / sa;
            float rad = z * std::min(edge_x, edge_y);
            int x = cx + (int)(std::cos(a) * rad);
            int y = cy + (int)(std::sin(a) * rad);
            int sz = (int)(z * 3) + 1;
            Uint8 b = (Uint8)std::clamp((int)(255 * z), 0, 255);
            draw_line_c(r, cx, cy, x, y, {255, 255, 255, (Uint8)(b/5)});
            draw_filled_circle(r, x, y, sz, {255, 255, 255, b});
        }
    } break;
    case 54: {
        int cx = W/2 + (int)(std::sin(I.time * 0.4f) * 30);
        int cy = H/2 + (int)(std::cos(I.time * 0.5f) * 20);
        for (int y = 0; y < H; y += 8)
            for (int x = 0; x < W; x += 8) {
                int dx = x - cx, dy = y - cy;
                if (dx*dx + dy*dy < 40000)
                    draw_filled_circle(r, x, y, 1, {100, 200, 255, 200});
            }
        for (int y = 0; y < H; y += 8)
            for (int x = 0; x < W; x += 8) {
                int dx = x - (W - cx), dy = y - (H - cy);
                if (dx*dx + dy*dy < 40000)
                    draw_filled_circle(r, x, y, 1, {255, 200, 100, 200});
            }
    } break;
    case 55: {
        int cx = W/2, cy = H/2;
        float R = std::min(W,H) * (0.22f + I.audio_level * 0.22f);
        float rr = R * 0.35f;
        for (int i = 0; i < 400; ++i) {
            float t = i * 0.05f + I.time;
            float x3 = (R + rr * std::cos(3.0f * t)) * std::cos(2.0f * t);
            float y3 = (R + rr * std::cos(3.0f * t)) * std::sin(2.0f * t);
            float z3 = rr * std::sin(3.0f * t);
            float d = 400.0f / (400.0f + z3);
            int x = cx + (int)(x3 * d);
            int y = cy + (int)(y3 * d);
            draw_filled_circle(r, x, y, 2, hsv_to_rgb(i / 400.0f, 0.8f, 1.0f));
        }
    } break;
    case 56: {
        int cx = W/2, cy = H/2;
        float maxR = std::min(W, H) * 0.44f;
        for (int arm = 0; arm < 3; ++arm) {
            float armOff = arm * 2.0f * (float)M_PI / 3.0f;
            for (int i = 0; i < 400; ++i) {
                float t = i * 0.15f;
                float rad = t * 3.5f;
                if (rad > maxR) break;
                float a = t * 0.9f + armOff - I.time * 1.5f;
                int x = cx + (int)(std::cos(a) * rad);
                int y = cy + (int)(std::sin(a) * rad);
                float hue = std::fmod(t * 0.01f + I.time * 0.1f, 1.0f);
                SDL_Color c = hsv_to_rgb(hue, 1.0f, 1.0f);
                int sz = 2 + (int)(3 * std::abs(std::sin(t * 0.4f)));
                draw_filled_circle(r, x, y, sz, c);
            }
        }
        draw_filled_circle(r, cx, cy, 8, {255, 255, 255, 255});
    } break;
    case 57: {
        int cx = W/2, cy = H/2;
        float R = std::min(W,H) * 0.4f;
        for (int i = 0; i < 300; ++i) {
            float a = i * 2.0f*(float)M_PI / 300.0f;
            float rr = R * (0.5f + 0.5f * std::abs(std::sin(a * 6.0f + I.time * 3.0f)));
            int x = cx + (int)(std::cos(a) * rr);
            int y = cy + (int)(std::sin(a) * rr);
            draw_filled_circle(r, x, y, 3, hsv_to_rgb(i / 300.0f, 1.0f, 1.0f));
        }
    } break;
    case 58: {
        int cx = W/2, cy = H/2;
        int s1x = cx - 40, s2x = cx + 40, sy = cy;
        float lam = 40.0f;
        for (int y = 20; y < H - 20; y += 6)
            for (int x = 20; x < W - 20; x += 6) {
                float d1 = std::sqrt((float)(x-s1x)*(x-s1x) + (float)(y-sy)*(y-sy));
                float d2 = std::sqrt((float)(x-s2x)*(x-s2x) + (float)(y-sy)*(y-sy));
                float ph = (d1 - d2) / lam * 2.0f * (float)M_PI + I.time * 3.0f;
                float v = std::cos(ph) * 0.5f + 0.5f;
                Uint8 b = (Uint8)(v * 255);
                draw_filled_circle(r, x, y, 2, {b, (Uint8)(b/2), 255, 255});
            }
        draw_filled_circle(r, s1x, sy, 3, {255,255,255,255});
        draw_filled_circle(r, s2x, sy, 3, {255,255,255,255});
    } break;
    case 59: {
        int cx = W/2 + (int)(std::sin(I.time * 0.6f) * W * 0.18f);
        int cy = H/2 + (int)(std::cos(I.time * 0.4f) * H * 0.1f);
        for (int i = 0; i < 8; ++i) {
            float t = std::fmod(I.time * 0.8f + i * 0.15f, 1.2f);
            int rr = (int)(t * std::min(W, H) * 0.25f);
            Uint8 a = (Uint8)std::clamp((int)(255 * (1.2f - t)), 0, 255);
            int offX = (int)(std::sin(I.time * 0.6f) * W * 0.02f * t);
            draw_circle_ring(r, cx + offX, cy, rr, 2, {255, (Uint8)(200 - i*20), 100, a});
        }
        draw_filled_circle(r, cx, cy, 6, {255, 255, 200, 255});
    } break;
    case 60: {
        int cx = W/2, cy = H/2;
        float scale = 2.0f * (float)M_PI / std::min(W,H);
        int m = 3 + (int)(2.0f + 2.0f * std::sin(I.time * 0.4f));
        int n = 5 + (int)(2.0f + 2.0f * std::cos(I.time * 0.3f));
        int step = 4;
        for (int py = 0; py < H; py += step) {
            for (int px = 0; px < W; px += step) {
                float x = (px - cx) * scale;
                float y = (py - cy) * scale;
                float v = std::cos(n * x) * std::cos(m * y)
                        - std::cos(m * x) * std::cos(n * y);
                float ab = std::abs(v);
                if (ab < 0.15f) {
                    Uint8 a = (Uint8)(255 * (1.0f - ab / 0.15f));
                    draw_filled_circle(r, px, py, 2, {220, 100, 255, a});
                }
            }
        }
        draw_circle_ring(r, cx, cy, std::min(W,H)/2 - 8, 1, {180, 80, 220, 200});
    } break;
    case 61: {
        int step = 6;
        float zoom = 1.5f + std::sin(I.time * 0.15f) * 1.2f;
        float offx = -0.5f + std::sin(I.time * 0.1f) * 0.3f;
        for (int py = 0; py < H; py += step)
            for (int px = 0; px < W; px += step) {
                float x0 = (px - W/2.0f) / (W/4.0f) / zoom + offx;
                float y0 = (py - H/2.0f) / (H/4.0f) / zoom;
                float x = 0, y = 0;
                int it = 0;
                while (x*x + y*y < 4.0f && it < 30) {
                    float xt = x*x - y*y + x0;
                    y = 2*x*y + y0;
                    x = xt;
                    it++;
                }
                Uint8 b = (Uint8)((it == 30) ? 0 : (it * 8));
                SDL_Color c = {(Uint8)(b), (Uint8)(b/2), (Uint8)(b*1.3f), 255};
                draw_filled_circle(r, px + step/2, py + step/2, step/2, c);
            }
    } break;
    case 62: {
        float dt = 0.005f;
        float dx = 10.0f * (I.lorenz_y - I.lorenz_x);
        float dy = I.lorenz_x * (28.0f - I.lorenz_z) - I.lorenz_y;
        float dz = I.lorenz_x * I.lorenz_y - (8.0f/3.0f) * I.lorenz_z;
        I.lorenz_x += dx * dt; I.lorenz_y += dy * dt; I.lorenz_z += dz * dt;
        VisualizerP p;
        float scale = H / 70.0f;
        p.x = W/2 + I.lorenz_x * scale;
        p.y = H - H * 0.08f - I.lorenz_z * scale;
        p.life = 1.0f;
        p.decay = 0.008f;
        p.size = 3;
        SDL_Color c = hsv_to_rgb(std::fmod(I.time * 0.1f, 1.0f), 1.0f, 1.0f);
        p.r = c.r; p.g = c.g; p.b = c.b;
        I.plasma.push_back(p);
        if (I.plasma.size() > 2200) I.plasma.erase(I.plasma.begin());
        for (auto it = I.plasma.begin(); it != I.plasma.end();) {
            it->life -= it->decay;
            if (it->life <= 0) { it = I.plasma.erase(it); continue; }
            draw_filled_circle(r, (int)it->x, (int)it->y, 2,
                {(Uint8)(it->r*it->life),(Uint8)(it->g*it->life),(Uint8)(it->b*it->life),255});
            ++it;
        }
    } break;
    case 63: {
        int N = 15;
        float max_angle = 0.6f;
        int baseY = std::max(8, H / 12);
        int len = std::max(1, H - baseY - 16);
        float max_swing = std::min(W * 0.4f, len * std::sin(max_angle));
        len = std::min(len, (int)(max_swing / std::sin(max_angle)));
        max_swing = len * std::sin(max_angle);
        float left = 8.0f + max_swing;
        float span = std::max(0.0f, W - 16.0f - 2.0f * max_swing);
        for (int i = 0; i < N; ++i) {
            int px = (int)(left + i * span / (N-1));
            float period = 2.0f + i * 0.15f;
            float angle = max_angle * std::sin(2.0f * (float)M_PI * I.time / period);
            int bx = px + (int)(std::sin(angle) * len);
            int by = baseY + (int)(std::cos(angle) * len);
            draw_line_c(r, px, baseY, bx, by, {80, 80, 80, 200});
            draw_filled_circle(r, bx, by, 8, hsv_to_rgb(i / (float)N, 0.9f, 1.0f));
        }
        draw_line_c(r, 8, baseY, std::max(8, W-8), baseY, {100, 100, 100, 255});
    } break;
    case 64: {
        int N = 22;
        float amplitude = std::max(0.0f, H * 0.5f - 20.0f);
        for (int i = 0; i < N; ++i) {
            float t = i / (float)(N-1);
            int x = 40 + (int)(t * (W - 80));
            int y = H/2 + (int)(std::sin(I.time * 3.0f - i * 0.5f) * amplitude);
            int rad = 10 + (int)(std::sin(I.time * 3.0f - i * 0.5f) * 8.0f);
            SDL_Color c = hsv_to_rgb(t + I.time * 0.15f, 0.9f, 1.0f);
            draw_circle_ring(r, x, y, rad, 3, c);
        }
    } break;
    case 65: {
        auto& tendrils = I.slime_tendrils;
        if (tendrils.empty()) {
            for (int i = 0; i < 8; ++i) {
                VisualizerP t;
                t.x = W/2; t.y = H/2;
                t.angle = rand_float(0, 2.0f*(float)M_PI);
                t.speed = rand_float(0.03f, 0.08f);
                t.life = 1.0f;
                t.r = (float)rand_int(100,255);
                t.g = (float)rand_int(150,255);
                t.b = (float)rand_int(100,200);
                t.size = 3;
                tendrils.push_back(t);
            }
        }
        for (auto& t : tendrils) {
            t.angle += rand_float(-0.3f, 0.3f);
            t.x += std::cos(t.angle) * 2.5f;
            t.y += std::sin(t.angle) * 2.5f;
            if (t.x < 0 || t.x > W || t.y < 0 || t.y > H) {
                t.x = W/2; t.y = H/2;
                t.angle = rand_float(0, 2.0f*(float)M_PI);
            }
            t.trail.push_back({t.x, t.y, 1.0f});
            if (t.trail.size() > 120) t.trail.erase(t.trail.begin());
            for (auto& tp : t.trail) {
                std::get<2>(tp) -= 0.003f;
                float lf = std::get<2>(tp);
                if (lf > 0)
                    draw_filled_circle(r, (int)std::get<0>(tp), (int)std::get<1>(tp), 2,
                        {(Uint8)(t.r*lf),(Uint8)(t.g*lf),(Uint8)(t.b*lf),255});
            }
            draw_filled_circle(r, (int)t.x, (int)t.y, (int)t.size, {(Uint8)t.r,(Uint8)t.g,(Uint8)t.b,255});
        }
    } break;
    case 66: {
        int depth = 3 + (int)(std::abs(std::sin(I.time * 0.4f)) * 4.0f);
        std::function<void(float,float,float,float,float,float,int)> tri =
            [&](float x1, float y1, float x2, float y2, float x3, float y3, int d) {
            if (d == 0) {
                draw_line_c(r, (int)x1, (int)y1, (int)x2, (int)y2, {100, 200, 255, 255});
                draw_line_c(r, (int)x2, (int)y2, (int)x3, (int)y3, {100, 200, 255, 255});
                draw_line_c(r, (int)x3, (int)y3, (int)x1, (int)y1, {100, 200, 255, 255});
                return;
            }
            float mx12 = (x1+x2)/2, my12 = (y1+y2)/2;
            float mx23 = (x2+x3)/2, my23 = (y2+y3)/2;
            float mx31 = (x3+x1)/2, my31 = (y3+y1)/2;
            tri(x1,y1, mx12,my12, mx31,my31, d-1);
            tri(mx12,my12, x2,y2, mx23,my23, d-1);
            tri(mx31,my31, mx23,my23, x3,y3, d-1);
        };
        float cx = W/2, cy = H/2;
        float R = std::min(W,H) * 0.4f;
        tri(cx, cy - R, cx - R*0.866f, cy + R*0.5f, cx + R*0.866f, cy + R*0.5f, depth);
    } break;
    case 67: {
        auto& cars = I.traffic_cars;
        int lanes = 4;
        float margin = H * 0.12f;
        float lane_step = lanes > 1 ? (H - 2.0f * margin) / (lanes - 1) : 0.0f;
        if (cars.empty()) {
            for (int l = 0; l < lanes; ++l) {
                for (int i = 0; i < 4; ++i) {
                    VisualizerP c;
                    c.x = (float)rand_int(0, W);
                    c.y = margin + l * lane_step;
                    c.vx = (l % 2 == 0) ? rand_float(1.5f, 3.5f) : -rand_float(1.5f, 3.5f);
                    c.size = 8;
                    c.r = (float)rand_int(100,255); c.g = (float)rand_int(100,255); c.b = (float)rand_int(100,255);
                    c.i1 = l;
                    cars.push_back(c);
                }
            }
        }
        for (int l = 0; l < lanes; ++l) {
            int y = (int)(margin + l * lane_step);
            for (int x = 0; x < W; x += 20)
                draw_line_c(r, x, y, x+10, y, {60, 60, 70, 255});
        }
        for (auto& c : cars) {
            c.x += c.vx;
            if (c.x > W + 20) c.x = -20;
            if (c.x < -20) c.x = W + 20;
            SDL_Color col = {(Uint8)c.r, (Uint8)c.g, (Uint8)c.b, 255};
            for (int dx = -12; dx <= 12; ++dx)
                draw_line_c(r, (int)c.x + dx, (int)c.y - 4, (int)c.x + dx, (int)c.y + 4, col);
            SDL_Color light = (c.vx > 0) ? SDL_Color{255,255,200,255} : SDL_Color{255,100,100,255};
            int lx = (c.vx > 0) ? (int)c.x + 12 : (int)c.x - 12;
            draw_filled_circle(r, lx, (int)c.y - 3, 2, light);
            draw_filled_circle(r, lx, (int)c.y + 3, 2, light);
        }
    } break;
    case 68: {
        int counter = (int)(I.time * 4.0f) & 0xFF;
        int margin = std::min(40, W / 16);
        int span = std::max(0, W - 2 * margin);
        int radius = std::max(3, std::min(30, span / 18));
        for (int bit = 0; bit < 8; ++bit) {
            bool on = (counter >> bit) & 1;
            int cx = margin + bit * span / 7;
            int cy = (int)(H * 0.58f);
            SDL_Color c = on ? SDL_Color{100, 255, 100, 255} : SDL_Color{30, 60, 30, 255};
            draw_filled_circle(r, cx, cy, radius, c);
            if (on) {
                draw_circle_ring(r, cx, cy, radius + 8, 2, {100, 255, 100, 255});
                draw_circle_ring(r, cx, cy, radius + 16, 1, {100, 255, 100, 100});
            }
            TTF_Font* f = g_fonts.font(14, true, true);
            if (f) draw_text_alpha(r, f, std::to_string(bit), {255,255,255,255}, cx-5, cy+radius+10, 255);
        }
        TTF_Font* bigf = g_fonts.font(48, true, true);
        if (bigf) {
            std::string value = std::to_string(counter);
            int text_w = 0, text_h = 0;
            TTF_SizeUTF8(bigf, value.c_str(), &text_w, &text_h);
            draw_text_alpha(r, bigf, value, {200,255,200,255},
                            W/2 - text_w/2, std::max(2, H/20), 255);
        }
    } break;
    case 69: {
        if ((int)I.plasma.size() < 220) {
            for (int i = 0; i < 10; ++i) {
                VisualizerP p;
                p.x = W/2 + rand_float(-100, 100);
                p.y = H - 20;
                p.vx = rand_float(-0.6f, 0.6f);
                p.vy = -rand_float(1.5f, 3.5f);
                p.life = 1.0f; p.decay = 0.025f;
                p.size = (float)rand_int(6, 14);
                p.f1 = rand_float(0, 6.28f);
                p.r = 255; p.g = (float)rand_int(100, 200); p.b = 20;
                I.plasma.push_back(p);
            }
        }
        for (auto it = I.plasma.begin(); it != I.plasma.end();) {
            it->x += it->vx + std::sin(I.time * 5.0f + it->f1) * 0.4f;
            it->y += it->vy;
            it->vy *= 0.995f;
            it->life -= it->decay;
            if (it->life <= 0) { it = I.plasma.erase(it); continue; }
            float lf = it->life;
            SDL_Color c = {(Uint8)(255*lf), (Uint8)(it->g*lf), (Uint8)(it->b*lf), (Uint8)(180*lf)};
            draw_filled_circle(r, (int)it->x, (int)it->y, (int)(it->size*lf), c);
            ++it;
        }
    } break;
    case 70: {
        int cx = W/2, cy = H/2;
        float R = std::min(W,H) * 0.28f;
        SDL_Color c = hsv_to_rgb(std::fmod(I.time * 0.1f, 1.0f), 0.8f, 0.9f);
        for (int i = 0; i < 120; ++i) {
            float a = i * 2.0f*(float)M_PI / 120.0f;
            float rr = R * (1.0f +
                0.25f * std::sin(a * 3.0f + I.time * 2.0f) +
                0.15f * std::sin(a * 5.0f - I.time * 1.3f) +
                0.10f * std::sin(a * 7.0f + I.time * 0.7f));
            int x = cx + (int)(std::cos(a) * rr);
            int y = cy + (int)(std::sin(a) * rr);
            draw_filled_circle(r, x, y, 8, c);
        }
    } break;
    case 71: {
        auto& pts = I.point_cloud;
        if (pts.empty()) {
            for (int i = 0; i < 400; ++i) {
                std::array<float,3> p;
                int face = rand_int(0, 5);
                float u = rand_float(-1,1), v = rand_float(-1,1);
                if      (face == 0) p = { u, v,  1 };
                else if (face == 1) p = { u, v, -1 };
                else if (face == 2) p = { u,  1, v };
                else if (face == 3) p = { u, -1, v };
                else if (face == 4) p = {  1, u, v };
                else                p = { -1, u, v };
                pts.push_back(p);
            }
        }
        int cx = W/2, cy = H/2;
        float S = 180.0f;
        float rx = I.time * 0.7f, ry = I.time * 0.5f;
        for (auto& p : pts) {
            float x = p[0], y = p[1], z = p[2];
            float x1 = x * std::cos(ry) - z * std::sin(ry);
            float z1 = x * std::sin(ry) + z * std::cos(ry);
            float y1 = y * std::cos(rx) - z1 * std::sin(rx);
            float z2 = y * std::sin(rx) + z1 * std::cos(rx);
            float d = 3.5f + z2;
            int sx = cx + (int)(x1 * S / d);
            int sy = cy + (int)(y1 * S / d);
            Uint8 b = (Uint8)std::clamp((int)(255 * (z2 + 1.5f) / 3.0f), 30, 255);
            draw_filled_circle(r, sx, sy, 2, {b, (Uint8)(b*0.6f), 255, 255});
        }
    } break;
    case 72: {
        int cx = W/2, cy = H/2;
        int R = std::min(W,H) / 4;
        draw_filled_circle(r, cx, cy, R, {20, 20, 25, 255});
        draw_circle_ring(r, cx, cy, R, 3, {80, 80, 100, 255});
        for (int i = 10; i < 40; ++i) {
            int rr = R * i / 40;
            int segs = 40;
            for (int s = 0; s < segs; ++s) {
                if ((s + i) % 3 != 0) continue;
                float a1 = s * 2.0f*(float)M_PI / segs + I.time * 1.5f;
                float a2 = (s+1) * 2.0f*(float)M_PI / segs + I.time * 1.5f;
                Uint8 b = (Uint8)std::clamp(80 - i * 1, 30, 100);
                draw_line_c(r, cx + (int)(std::cos(a1)*rr), cy + (int)(std::sin(a1)*rr),
                               cx + (int)(std::cos(a2)*rr), cy + (int)(std::sin(a2)*rr),
                               {b, b, (Uint8)(b+20), 255});
            }
        }
        draw_filled_circle(r, cx, cy, R/3, hsv_to_rgb(std::fmod(I.time * 0.1f, 1.0f), 0.7f, 0.7f));
        draw_filled_circle(r, cx, cy, 6, {20, 20, 25, 255});
        float armA = -0.6f + std::sin(I.time * 0.3f) * 0.05f;
        int armX1 = cx + R + std::max(8, R/5);
        int armY1 = cy - R + 10;
        int arm_len = std::max(8, (int)(R * 0.8f));
        int armX2 = armX1 + (int)(std::cos(armA) * arm_len);
        int armY2 = armY1 + (int)(std::sin(armA) * arm_len);
        draw_line_c(r, armX1, armY1, armX2, armY2, {180, 180, 190, 255});
        draw_filled_circle(r, armX2, armY2, 6, {220, 220, 220, 255});
        draw_filled_circle(r, armX1, armY1, 10, {60, 60, 70, 255});
    } break;
    case 73: {
        const char* msgs[] = {"MELROMS", "// SYS", "ONLINE", "|||||"};
        int idx = (int)(I.time) % 4;
        TTF_Font* f = g_fonts.font(72, true, true);
        if (f) {
            SDL_Color neon = hsv_to_rgb(std::fmod(I.time * 0.3f, 1.0f), 1.0f, 1.0f);
            int tw = 0, th = 0;
            TTF_SizeUTF8(f, msgs[idx], &tw, &th);
            int px = W/2 - tw/2, py = H/2 - th/2;
            float flicker = (rand_float(0,1) > 0.05f) ? 1.0f : 0.4f;
            for (int glow = 6; glow >= 0; --glow) {
                Uint8 a = (Uint8)(40 * flicker / (glow + 1));
                SDL_Color c = {neon.r, neon.g, neon.b, 255};
                draw_text_alpha(r, f, msgs[idx], c, px - glow, py, a);
                draw_text_alpha(r, f, msgs[idx], c, px + glow, py, a);
                draw_text_alpha(r, f, msgs[idx], c, px, py - glow, a);
                draw_text_alpha(r, f, msgs[idx], c, px, py + glow, a);
            }
            draw_text_alpha(r, f, msgs[idx], {255, 255, 255, 255}, px, py, (Uint8)(255 * flicker));
        }
    } break;
    case 74: {
        auto& nodes = I.cloth_nodes;
        int ng = 18;
        if (nodes.empty()) {
            float left = W * 0.1f, top = H * 0.08f;
            float span_x = W * 0.8f, span_y = H * 0.82f;
            for (int y = 0; y < ng; ++y)
                for (int x = 0; x < ng; ++x) {
                    float nx = left + x * (span_x / (ng-1));
                    float ny = top + y * (span_y / (ng-1));
                    nodes.push_back({nx, ny, nx, ny});
                }
        }
        for (int y = 0; y < ng; ++y)
            for (int x = 0; x < ng; ++x) {
                int i = y * ng + x;
                auto& n = nodes[i];
                if (y == 0) { n[0] = n[2]; n[1] = n[3]; continue; }
                float vx = (n[0] - n[2]) * 0.98f;
                float vy = (n[1] - n[3]) * 0.98f;
                n[2] = n[0]; n[3] = n[1];
                n[0] += vx;
                n[1] += vy + 0.15f;
            }
        for (int y = 0; y < ng; ++y)
            for (int x = 0; x < ng; ++x) {
                int i = y * ng + x;
                auto& n = nodes[i];
                if (x + 1 < ng) {
                    auto& rt = nodes[y * ng + (x+1)];
                    draw_line_c(r, (int)n[0], (int)n[1], (int)rt[0], (int)rt[1], {180, 200, 255, 200});
                }
                if (y + 1 < ng) {
                    auto& d = nodes[(y+1) * ng + x];
                    draw_line_c(r, (int)n[0], (int)n[1], (int)d[0], (int)d[1], {180, 200, 255, 200});
                }
            }
        for (auto& n : nodes) {
            n[0] += std::sin(I.time * 2.0f + n[1] * 0.02f) * 0.05f;
        }
    } break;
    case 75: {
        int cx = W/2, cy = H/2;
        int px1 = cx - 60, py1 = cy;
        int px2 = cx + 60, py2 = cy;
        for (int line = 0; line < 14; ++line) {
            float startA = (line - 6.5f) * 0.3f;
            float x = px1, y = py1;
            float ax = std::cos(startA), ay = std::sin(startA);
            x += ax * 8; y += ay * 8;
            std::vector<std::pair<int,int>> path;
            for (int step = 0; step < 200; ++step) {
                path.push_back({(int)x, (int)y});
                float dx1 = x - px1, dy1 = y - py1;
                float dx2 = x - px2, dy2 = y - py2;
                float d1 = std::sqrt(dx1*dx1 + dy1*dy1) + 5.0f;
                float d2 = std::sqrt(dx2*dx2 + dy2*dy2) + 5.0f;
                float bx = (dx1/(d1*d1)) - (dx2/(d2*d2));
                float by = (dy1/(d1*d1)) - (dy2/(d2*d2));
                float bm = std::sqrt(bx*bx + by*by) + 1e-5f;
                x += (bx / bm) * 3.0f;
                y += (by / bm) * 3.0f;
                if (std::sqrt((x-px2)*(x-px2) + (y-py2)*(y-py2)) < 10.0f) break;
                if (x < 0 || x > W || y < 0 || y > H) break;
            }
            Uint8 a = (Uint8)std::clamp(255 - line * 12, 60, 255);
            SDL_Color c = {100, 200, 255, a};
            for (size_t i = 0; i + 1 < path.size(); ++i)
                draw_line_c(r, path[i].first, path[i].second, path[i+1].first, path[i+1].second, c);
        }
        draw_filled_circle(r, px1, py1, 12, {255, 80, 80, 255});
        draw_filled_circle(r, px2, py2, 12, {80, 80, 255, 255});
        TTF_Font* f = g_fonts.font(18, true, true);
        if (f) {
            draw_text_alpha(r, f, "N", {255,255,255,255}, px1-6, py1-15, 255);
            draw_text_alpha(r, f, "S", {255,255,255,255}, px2-6, py2-15, 255);
        }
    } break;
    case 76: {
        int cx = W/2, cy = H/2;
        float S = 90.0f;
        float v4[16][4];
        for (int i = 0; i < 16; ++i) {
            v4[i][0] = (i & 1) ? 1.0f : -1.0f;
            v4[i][1] = (i & 2) ? 1.0f : -1.0f;
            v4[i][2] = (i & 4) ? 1.0f : -1.0f;
            v4[i][3] = (i & 8) ? 1.0f : -1.0f;
        }
        float a1 = I.time * 0.4f, a2 = I.time * 0.3f, a3 = I.time * 0.2f;
        float proj[16][3];
        for (int i = 0; i < 16; ++i) {
            float x = v4[i][0], y = v4[i][1], z = v4[i][2], w = v4[i][3];
            float nx = x * std::cos(a1) - w * std::sin(a1);
            float nw = x * std::sin(a1) + w * std::cos(a1);
            x = nx; w = nw;
            float ny = y * std::cos(a2) - z * std::sin(a2);
            float nz = y * std::sin(a2) + z * std::cos(a2);
            y = ny; z = nz;
            float nz2 = z * std::cos(a3) - w * std::sin(a3);
            float nw2 = z * std::sin(a3) + w * std::cos(a3);
            z = nz2; w = nw2;
            float dd = 4.0f + w;
            proj[i][0] = x * S * 2 / dd;
            proj[i][1] = y * S * 2 / dd;
            proj[i][2] = z;
        }
        for (int i = 0; i < 16; ++i)
            for (int b = 0; b < 4; ++b) {
                int j = i ^ (1 << b);
                if (j > i) {
                    Uint8 alpha = (Uint8)std::clamp((int)(255 * (proj[i][2] + proj[j][2] + 2.0f) / 4.0f + 60), 40, 255);
                    draw_line_c(r, cx + (int)proj[i][0], cy + (int)proj[i][1],
                                   cx + (int)proj[j][0], cy + (int)proj[j][1],
                                   {200, 100, 255, alpha});
                }
            }
        for (int i = 0; i < 16; ++i)
            draw_filled_circle(r, cx + (int)proj[i][0], cy + (int)proj[i][1], 3, {255, 255, 255, 255});
    } break;
    case 77: {
        int step = 6;
        float zoom = 1.4f + std::sin(I.time * 0.12f) * 0.6f;
        float offx = std::sin(I.time * 0.08f) * 0.4f;
        float offy = std::cos(I.time * 0.1f)  * 0.4f;
        for (int py = 0; py < H; py += step) {
            for (int px = 0; px < W; px += step) {
                float zx = (px - W/2.0f) / (W/4.0f) / zoom + offx;
                float zy = (py - H/2.0f) / (H/4.0f) / zoom + offy;
                for (int it = 0; it < 24; ++it) {
                    float zx2 = zx*zx - zy*zy;
                    float zy2 = 2.0f * zx * zy;
                    float zx3 = zx2*zx - zy2*zy;
                    float zy3 = zx2*zy + zy2*zx;
                    float nx = zx3 - 1.0f;
                    float ny = zy3;
                    float dx = 3.0f * zx2;
                    float dy = 3.0f * zy2;
                    float den = dx*dx + dy*dy;
                    if (den < 1e-10f) break;
                    float qx = (nx*dx + ny*dy) / den;
                    float qy = (ny*dx - nx*dy) / den;
                    zx -= qx;
                    zy -= qy;
                }
                float ang = std::atan2(zy, zx);
                if (ang < 0) ang += 2.0f * (float)M_PI;
                int bucket = (int)(ang / (2.0f * (float)M_PI) * 3.0f) % 3;
                SDL_Color c;
                if      (bucket == 0) c = {220,  70,  70, 255};
                else if (bucket == 1) c = { 70, 200, 100, 255};
                else                  c = { 80, 130, 240, 255};
                float mag = std::sqrt(zx*zx + zy*zy);
                if (mag < 0.25f) {
                    Uint8 dim = (Uint8)(60 + 100 * mag / 0.25f);
                    c = {dim, dim, (Uint8)(dim + 20), 255};
                }
                draw_filled_circle(r, px + step/2, py + step/2, step/2, c);
            }
        }
    } break;
    case 78: {
        auto& seeds = I.voronoi_seeds;
        int N = 14;
        if (seeds.empty()) {
            float pad_x = std::min(60.0f, W * 0.1f);
            float pad_y = std::min(60.0f, H * 0.1f);
            for (int i = 0; i < N; ++i) {
                seeds.push_back({
                    rand_float(pad_x, std::max(pad_x, W-pad_x)),
                    rand_float(pad_y, std::max(pad_y, H-pad_y)),
                    rand_float(-1.2f, 1.2f),
                    rand_float(-1.2f, 1.2f)
                });
            }
        }
        for (auto& s : seeds) {
            s[0] += s[2]; s[1] += s[3];
            if (s[0] < 40 || s[0] > W-40) s[2] *= -1;
            if (s[1] < 40 || s[1] > H-40) s[3] *= -1;
        }
        int step = 8;
        for (int py = 0; py < H; py += step)
            for (int px = 0; px < W; px += step) {
                int best = 0;
                float bestD = 1e9f;
                for (int i = 0; i < N; ++i) {
                    float dx = px - seeds[i][0], dy = py - seeds[i][1];
                    float d = dx*dx + dy*dy;
                    if (d < bestD) { bestD = d; best = i; }
                }
                SDL_Color c = hsv_to_rgb(best / (float)N + I.time * 0.03f, 0.7f, 0.9f);
                draw_filled_circle(r, px + step/2, py + step/2, step/2, c);
            }
        for (auto& s : seeds)
            draw_filled_circle(r, (int)s[0], (int)s[1], 3, {255, 255, 255, 255});
    } break;
    case 79: {
        int cx = W/2, cy = H/2;
        for (int i = 0; i < 800; ++i) {
            float rad = std::sqrt(-2.0f * std::log(rand_float(0.001f, 1.0f))) * 70.0f;
            float theta = rand_float(0, 2.0f*(float)M_PI);
            float phi = std::acos(rand_float(-1.0f, 1.0f));
            float w = std::cos(theta) * std::cos(theta);
            if (rand_float(0, 1) > w) continue;
            float x3 = rad * std::sin(phi) * std::cos(theta);
            float y3 = rad * std::sin(phi) * std::sin(theta);
            float z3 = rad * std::cos(phi);
            float ry = I.time * 0.3f;
            float x1 = x3 * std::cos(ry) - z3 * std::sin(ry);
            int px = cx + (int)x1;
            int py = cy + (int)(y3 * 0.9f);
            Uint8 a = (Uint8)std::clamp((int)(200 * (1.0f - rad / 220.0f)), 40, 255);
            SDL_Color c = hsv_to_rgb(std::fmod(I.time * 0.2f + (float)i / 800.0f, 1.0f), 0.9f, 1.0f);
            draw_filled_circle(r, px, py, 2, {c.r, c.g, c.b, a});
        }
        draw_filled_circle(r, cx, cy, 6, {255, 255, 255, 200});
    } break;

    default: break;
    }

    if (v < 30 && v != 12) {
        SDL_Color tcol = {255,255,255,255};
        if (rand_float(0,1) > 0.97f) tcol = {255,0,0,255};
        int line_h = 22;
        int total_h = (int)current_ascii.size() * line_h;
        int start_y;
        if (v == 4) { start_y = H - 100; tcol = {150,200,255,255}; }
        else        { start_y = H/2 - total_h/2; }
        for (size_t i = 0; i < current_ascii.size(); ++i) {
            TTF_Font* f = g_fonts.font(16, true, true);
            if (!f) continue;
            SDL_Surface* surf = TTF_RenderUTF8_Blended(f, current_ascii[i].c_str(), tcol);
            if (!surf) continue;
            SDL_Texture* tex = SDL_CreateTextureFromSurface(r, surf);
            int tw = surf->w, th = surf->h;
            SDL_FreeSurface(surf);
            if (!tex) continue;
            int px = (v == 4) ? (W - tw - 50) : (W/2 - tw/2);
            int py = start_y + (int)i * line_h;
            int vib = (rand_float(0,1) > 0.8f) ? rand_int(-1, 1) : 0;
            SDL_SetTextureColorMod(tex, 0, 0, 0);
            SDL_Rect dstS = {px + 2 + vib, py + 2, tw, th};
            SDL_RenderCopy(r, tex, nullptr, &dstS);
            SDL_SetTextureColorMod(tex, 255, 255, 255);
            SDL_Rect dst = {px + vib, py, tw, th};
            SDL_RenderCopy(r, tex, nullptr, &dst);
            SDL_DestroyTexture(tex);
        }
    }

    SDL_SetRenderDrawColor(r, 0, 0, 0, 255);
    for (int i = 0; i < H; i += 4) SDL_RenderDrawLine(r, 0, i, W, i);

    SDL_SetRenderTarget(r, nullptr);
    SDL_Rect dst = {rect.x, rect.y, rect.w, rect.h};
    SDL_RenderCopy(r, I.buffer, nullptr, &dst);
}




namespace bootns {

const std::vector<std::string> ASCII_MELROMS = {
    "M   M EEEEE L   RRRR   OOO  M   M  SSS ",
    "MM MM E     L   R   R O   O MM MM S    ",
    "M M M EEEEE L   RRRR  O   O M M M  SSS ",
    "M   M E     L   R  R  O   O M   M      S",
    "M   M EEEEE LLL R  R   OOO  M   M  SSS "
};

constexpr int   STAR_COUNT = 260;
constexpr float STAR_ZFAR  = 90.0f;
constexpr float STAR_ZNEAR = 0.6f;
constexpr float STAR_SPEED = 10.0f;

constexpr int   MAX_COMETS    = 4;
constexpr int   MAX_TRAIL     = 40;
constexpr int   MAX_PARTICLES = 500;
constexpr int   MAX_FRAGMENTS = 500;

struct CometPalette { Uint8 r, g, b; };
const CometPalette PALETTES[3] = {
    {  80, 180, 255 },
    { 255, 160,  60 },
    { 255,  70,  60 },
};

std::vector<std::string> utf8_split(const std::string& s) {
    std::vector<std::string> out;
    size_t i = 0;
    while (i < s.size()) {
        unsigned char c = (unsigned char)s[i];
        int len = 1;
        if      (c >= 0xF0) len = 4;
        else if (c >= 0xE0) len = 3;
        else if (c >= 0xC0) len = 2;
        if (i + len > s.size()) len = 1;
        out.push_back(s.substr(i, len));
        i += len;
    }
    return out;
}

struct Star { float x, y, z; Uint8 brightness; };
struct Comet {
    float x, y, vx, vy;
    Uint8 r, g, b;
    float size = 6.0f;
    std::vector<std::pair<float,float>> trail;
};
struct Particle {
    float x, y, vx, vy;
    float life, max_life;
    Uint8 r, g, b;
    float size;
};
struct Fragment {
    float x, y, vx, vy;
    float life, max_life;
    std::string utf8;
};

}

struct BootScreen::Impl {
    int W = 0, H = 0;
    double start_time = 0, last_time = 0;

    TTF_Font* logo_font = nullptr;
    int logo_font_size = 14;
    int logo_char_w = 8;
    int logo_char_h = 16;
    int text_x = 0, text_y = 0;
    int text_w = 0, text_h = 0;

    std::vector<bootns::Star>     stars;
    std::vector<bootns::Comet>    comets;
    std::vector<bootns::Particle> particles;
    std::vector<bootns::Fragment> fragments;

    bool   text_exploded    = false;
    double text_exploded_at = 0;
    double next_comet_at    = 0.35;

    ~Impl() {
        if (logo_font) TTF_CloseFont(logo_font);
    }
};

BootScreen::BootScreen(SDL_Renderer* r, int w, int h)
    : impl_(new Impl), r_(r), w_(w), h_(h) {
    Impl& I = *impl_;
    I.W = w;
    I.H = h;
    I.start_time = now_seconds();
    I.last_time  = I.start_time;

    const char* mono_candidates[] = {
        "C:/Windows/Fonts/consola.ttf",
        "C:/Windows/Fonts/cour.ttf",
    };
    for (auto p : mono_candidates) {
        if (!fs::exists(p)) continue;
        I.logo_font = TTF_OpenFontIndex(p, I.logo_font_size, 0);
        if (I.logo_font) break;
    }
    if (I.logo_font) {
        int cw = 0, ch = 0;
        TTF_SizeUTF8(I.logo_font, "M", &cw, &ch);
        I.logo_char_w = cw;
        int lh = TTF_FontLineSkip(I.logo_font);
        I.logo_char_h = (lh > 0) ? lh : ch;

        int max_w = 0;
        for (auto& line : bootns::ASCII_MELROMS) {
            int lw = 0, lh2 = 0;
            TTF_SizeUTF8(I.logo_font, line.c_str(), &lw, &lh2);
            if (lw > max_w) max_w = lw;
        }
        int total_h = (int)bootns::ASCII_MELROMS.size() * I.logo_char_h;
        I.text_w = max_w;
        I.text_h = total_h;
        I.text_x = (w - max_w) / 2;
        I.text_y = (h - total_h) / 2;
    }

    for (int i = 0; i < bootns::STAR_COUNT; ++i) {
        bootns::Star s;
        s.x = rand_float(-1.0f, 1.0f);
        s.y = rand_float(-1.0f, 1.0f);
        s.z = rand_float(bootns::STAR_ZNEAR, bootns::STAR_ZFAR);
        s.brightness = (Uint8)rand_int(140, 255);
        I.stars.push_back(s);
    }
}

BootScreen::~BootScreen() = default;

bool BootScreen::draw() {
    Impl& I = *impl_;
    double now = now_seconds();
    float  dt  = (float)(now - I.last_time);
    I.last_time = now;
    if (dt > 0.1f)  dt = 0.1f;
    if (dt <= 0.0f) dt = 1.0f / 60.0f;

    float t        = (float)(now - I.start_time);
    float progress = std::clamp(t / (float)duration_, 0.0f, 1.0f);

    SDL_SetRenderDrawBlendMode(r_, SDL_BLENDMODE_NONE);
    SDL_SetRenderDrawColor(r_, 0, 0, 0, 255);
    SDL_RenderClear(r_);

    float focal = std::min((float)I.W, (float)I.H) * 0.55f;
    float cx = I.W * 0.5f;
    float cy = I.H * 0.5f;

    SDL_SetRenderDrawBlendMode(r_, SDL_BLENDMODE_ADD);
    for (auto& s : I.stars) {
        s.z -= bootns::STAR_SPEED * dt;
        float sx = cx + (s.x * focal) / s.z;
        float sy = cy + (s.y * focal) / s.z;
        if (s.z <= bootns::STAR_ZNEAR ||
            sx < -20 || sx > I.W + 20 ||
            sy < -20 || sy > I.H + 20) {
            s.x = rand_float(-1.0f, 1.0f);
            s.y = rand_float(-1.0f, 1.0f);
            s.z = bootns::STAR_ZFAR * rand_float(0.85f, 1.0f);
            s.brightness = (Uint8)rand_int(140, 255);
            continue;
        }
        float approach = (bootns::STAR_ZFAR - s.z) / bootns::STAR_ZFAR;
        approach = std::clamp(approach, 0.1f, 1.0f);
        Uint8 a = (Uint8)(s.brightness * approach);
        int sz = 1 + (int)(approach * 2.0f);
        if (sz > 3) sz = 3;
        SDL_SetRenderDrawColor(r_, 255, 255, 255, a);
        SDL_Rect pr = { (int)sx, (int)sy, sz, sz };
        SDL_RenderFillRect(r_, &pr);
    }

    I.next_comet_at -= dt;
    while ((int)I.comets.size() < bootns::MAX_COMETS && I.next_comet_at <= 0.0) {
        bootns::Comet c;
        int edge = rand_int(0, 3);
        float spd = rand_float(180.0f, 320.0f);
        if (edge == 0) {
            c.x = -30.0f; c.y = rand_float(50.0f, I.H - 50.0f);
            c.vx = spd;   c.vy = rand_float(-60.0f, 60.0f);
        } else if (edge == 1) {
            c.x = I.W + 30.0f; c.y = rand_float(50.0f, I.H - 50.0f);
            c.vx = -spd;       c.vy = rand_float(-60.0f, 60.0f);
        } else if (edge == 2) {
            c.x = rand_float(0.0f, (float)I.W); c.y = -30.0f;
            c.vx = rand_float(-60.0f, 60.0f);   c.vy = spd;
        } else {
            c.x = rand_float(0.0f, (float)I.W); c.y = I.H + 30.0f;
            c.vx = rand_float(-60.0f, 60.0f);   c.vy = -spd;
        }
        int pal = rand_int(0, 2);
        c.r = bootns::PALETTES[pal].r;
        c.g = bootns::PALETTES[pal].g;
        c.b = bootns::PALETTES[pal].b;
        c.size = rand_float(4.0f, 7.0f);
        I.comets.push_back(c);
        I.next_comet_at = rand_float(0.4f, 0.9f);
    }

    for (auto it = I.comets.begin(); it != I.comets.end(); ) {
        it->x += it->vx * dt;
        it->y += it->vy * dt;
        it->trail.push_back({ it->x, it->y });
        while ((int)it->trail.size() > bootns::MAX_TRAIL)
            it->trail.erase(it->trail.begin());

        if (!I.text_exploded && I.text_w > 0 && I.text_h > 0) {
            int pad = 12;
            bool inside =
                it->x > I.text_x - pad && it->x < I.text_x + I.text_w + pad &&
                it->y > I.text_y - pad && it->y < I.text_y + I.text_h + pad;
            if (inside && I.logo_font) {
                float tcx = I.text_x + I.text_w * 0.5f;
                float tcy = I.text_y + I.text_h * 0.5f;
                for (size_t li = 0; li < bootns::ASCII_MELROMS.size(); ++li) {
                    auto chars = bootns::utf8_split(bootns::ASCII_MELROMS[li]);
                    for (size_t ci = 0; ci < chars.size(); ++ci) {
                        if (chars[ci] == " ") continue;
                        float fx = (float)(I.text_x + (int)ci * I.logo_char_w);
                        float fy = (float)(I.text_y + (int)li * I.logo_char_h);
                        float rx = fx - tcx;
                        float ry = fy - tcy;
                        float rlen = std::sqrt(rx*rx + ry*ry) + 1.0f;
                        float push = rand_float(90.0f, 220.0f);
                        bootns::Fragment fr;
                        fr.x = fx;
                        fr.y = fy;
                        fr.vx = (rx / rlen) * push + rand_float(-50.0f, 50.0f);
                        fr.vy = (ry / rlen) * push + rand_float(-70.0f, 20.0f);
                        fr.max_life = fr.life = rand_float(1.0f, 1.6f);
                        fr.utf8 = chars[ci];
                        if ((int)I.fragments.size() < bootns::MAX_FRAGMENTS)
                            I.fragments.push_back(fr);
                    }
                }
                I.text_exploded    = true;
                I.text_exploded_at = now;
                it = I.comets.erase(it);
                continue;
            }
        }

        if (it->x < -80.0f || it->x > I.W + 80.0f ||
            it->y < -80.0f || it->y > I.H + 80.0f) {
            it = I.comets.erase(it);
            continue;
        }
        ++it;
    }

    SDL_SetRenderDrawBlendMode(r_, SDL_BLENDMODE_ADD);
    for (auto& c : I.comets) {
        int n = (int)c.trail.size();
        for (int i = 0; i < n; ++i) {
            float age = (float)i / (float)n;
            float lf  = age * age;
            int sz    = std::max(1, (int)(c.size * age * 0.9f));
            Uint8 a   = (Uint8)std::clamp((int)(210 * lf), 0, 255);
            SDL_SetRenderDrawColor(r_, c.r, c.g, c.b, a);
            SDL_Rect pr = { (int)c.trail[i].first - sz/2,
                            (int)c.trail[i].second - sz/2, sz, sz };
            SDL_RenderFillRect(r_, &pr);
        }
    }
    for (auto& c : I.comets) {
        int s1 = (int)(c.size * 1.4f);
        int s0 = (int)(c.size);
        SDL_SetRenderDrawColor(r_, c.r, c.g, c.b, 120);
        SDL_Rect halo = { (int)c.x - s1/2, (int)c.y - s1/2, s1, s1 };
        SDL_RenderFillRect(r_, &halo);
        SDL_SetRenderDrawColor(r_, 255, 255, 255, 255);
        SDL_Rect head = { (int)c.x - s0/4, (int)c.y - s0/4, s0/2 + 1, s0/2 + 1 };
        SDL_RenderFillRect(r_, &head);
    }

    if (!I.text_exploded) {
        if (I.logo_font) {
            SDL_Color white = {255, 255, 255, 255};
            for (size_t li = 0; li < bootns::ASCII_MELROMS.size(); ++li) {
                SDL_Surface* s = TTF_RenderUTF8_Blended(
                    I.logo_font, bootns::ASCII_MELROMS[li].c_str(), white);
                if (!s) continue;
                SDL_Texture* tex = SDL_CreateTextureFromSurface(r_, s);
                SDL_FreeSurface(s);
                if (!tex) continue;
                int tw, th;
                SDL_QueryTexture(tex, nullptr, nullptr, &tw, &th);
                SDL_Rect dst = { I.text_x, I.text_y + (int)li * I.logo_char_h, tw, th };
                SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
                SDL_SetTextureAlphaMod(tex, 55);
                for (int dx = -1; dx <= 1; dx += 2) {
                    for (int dy = -1; dy <= 1; dy += 2) {
                        SDL_Rect g = { dst.x + dx, dst.y + dy, tw, th };
                        SDL_RenderCopy(r_, tex, nullptr, &g);
                    }
                }
                SDL_SetTextureAlphaMod(tex, 255);
                SDL_RenderCopy(r_, tex, nullptr, &dst);
                SDL_DestroyTexture(tex);
            }
        }
    } else {
        SDL_SetRenderDrawBlendMode(r_, SDL_BLENDMODE_ADD);
        for (auto it = I.fragments.begin(); it != I.fragments.end(); ) {
            it->x += it->vx * dt;
            it->y += it->vy * dt;
            it->vy += 90.0f * dt;
            it->vx *= 0.985f;
            it->vy *= 0.985f;
            it->life -= dt;
            if (it->life <= 0.0f) { it = I.fragments.erase(it); continue; }

            float lf = it->life / it->max_life;
            Uint8 a  = (Uint8)std::clamp((int)(255 * lf), 0, 255);
            SDL_Color col = { 255, 255, 255, a };
            SDL_Surface* s = TTF_RenderUTF8_Blended(
                I.logo_font, it->utf8.c_str(), col);
            if (s) {
                SDL_Texture* tex = SDL_CreateTextureFromSurface(r_, s);
                SDL_FreeSurface(s);
                if (tex) {
                    int tw, th;
                    SDL_QueryTexture(tex, nullptr, nullptr, &tw, &th);
                    SDL_Rect dst = { (int)it->x, (int)it->y, tw, th };
                    SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_ADD);
                    SDL_RenderCopy(r_, tex, nullptr, &dst);
                    SDL_DestroyTexture(tex);
                }
            }
            ++it;
        }
        if (now - I.text_exploded_at > 1.4) {
            I.text_exploded = false;
            I.fragments.clear();
        }
    }

    SDL_SetRenderDrawBlendMode(r_, SDL_BLENDMODE_ADD);
    for (auto it = I.particles.begin(); it != I.particles.end(); ) {
        it->x += it->vx * dt;
        it->y += it->vy * dt;
        it->vx *= 0.97f;
        it->vy *= 0.97f;
        it->life -= dt;
        if (it->life <= 0.0f) { it = I.particles.erase(it); continue; }
        float lf = it->life / it->max_life;
        Uint8 a  = (Uint8)std::clamp((int)(255 * lf * lf), 0, 255);
        SDL_SetRenderDrawColor(r_, it->r, it->g, it->b, a);
        int sz = std::max(1, (int)(it->size * lf));
        SDL_Rect pr = { (int)it->x, (int)it->y, sz, sz };
        SDL_RenderFillRect(r_, &pr);
        ++it;
    }

    {
        int bar_w = I.W / 3;
        int bar_h = 3;
        int bx = (I.W - bar_w) / 2;
        int by = I.H - 40;
        SDL_SetRenderDrawBlendMode(r_, SDL_BLENDMODE_BLEND);
        SDL_SetRenderDrawColor(r_, 25, 30, 45, 220);
        SDL_Rect track = { bx, by, bar_w, bar_h };
        SDL_RenderFillRect(r_, &track);
        int fw = (int)(bar_w * progress);
        if (fw > 0) {
            SDL_SetRenderDrawColor(r_, 200, 225, 255, 240);
            SDL_Rect fill = { bx, by, fw, bar_h };
            SDL_RenderFillRect(r_, &fill);
            SDL_SetRenderDrawColor(r_, 255, 255, 255, 255);
            SDL_Rect tip = { bx + fw - 1, by - 1, 2, bar_h + 2 };
            SDL_RenderFillRect(r_, &tip);
        }
    }

    return (now - I.start_time) < duration_;
}