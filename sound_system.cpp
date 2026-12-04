


#include "melroms.h"
#include <algorithm>
#include <cmath>




class PolySynthesizer {
public:
    enum class Voice { A, B, C, D };

    struct SoundLayer {
        float frequency = 440.0f;
        float amplitude = 1.0f;
        float decay = 0.15f;
        float detune = 0.0f;
    };

    PolySynthesizer() {}
    void play_sound(const std::vector<SoundLayer>& layers) {
        for (auto& l : layers) {
            auto* chunk = generate_layered_waveform(l);
            if (chunk) Mix_PlayChannel(-1, chunk, 0);
        }
    }
    Mix_Chunk* generate_click_chunk() {
        return generate_layered_waveform(SoundLayer{});
    }

private:
    int play_length = 64;
    int samples_per_play = 256;

    Mix_Chunk* generate_layered_waveform(const SoundLayer& layer) {
        const int sr = 48000;
        int frames = samples_per_play;

        std::vector<int16_t> mono(frames);
        float freq_hz = layer.frequency;

        for (int i = 0; i < frames; ++i) {
            float t = static_cast<float>(i) / sr;


            float combined = 0.0f;
            int layer_count = 4;

            for (int j = 0; j < layer_count; ++j) {

                float base_freq = freq_hz * (1.32f + j * 0.08f);
                combined += std::sin(2.0f * M_PI * base_freq * t) *
                           layer.amplitude;


                combined += std::sin(2.0f * M_PI * (base_freq + layer.detune) * t) *
                           layer.amplitude * 0.3f;
            }


            float envelope = 1.0f - std::exp(-t / layer.decay);
            combined *= envelope;

            mono[i] = static_cast<int16_t>(std::clamp(combined * 32768.0f,
                                                         -32768.0f, 32767.0f));
        }

        Mix_Chunk* chunk = (Mix_Chunk*)SDL_malloc(sizeof(Mix_Chunk));
        if (!chunk) return nullptr;
        chunk->allocated = 1;
        size_t total_bytes = frames * 2 * sizeof(int16_t);
        chunk->abuf = (Uint8*)SDL_malloc(total_bytes);
        if (!chunk->abuf) {
            SDL_free(chunk);
            return nullptr;
        }
        chunk->alen = total_bytes;
        chunk->volume = MIX_MAX_VOLUME;
        int16_t* out = reinterpret_cast<int16_t*>(chunk->abuf);
        for (int i = 0; i < frames; ++i) {
            out[i * 2] = mono[i];
            out[i * 2 + 1] = mono[i];
        }
        return chunk;
    }
};




class UISoundManager {
public:
    static PolySynthesizer poly_synthesizer;


    static Mix_Chunk* generate_click_sound() {
        return poly_synthesizer.generate_click_chunk();
    }


    static void play_success() {
        const int sr = 48000;
        std::vector<int16_t> mono(256);

        for (int i = 0; i < 128; ++i) {
            float t = static_cast<float>(i) / sr;

            std::vector<float> notes = {523.25f, 783.99f, 1046.50f, 1318.51f};

            float combined = 0.0f;
            for (size_t n = 0; n < notes.size(); ++n) {
                float freq = notes[n] * (std::exp(-t / 4.0f));
                combined += std::sin(2.0f * M_PI * freq * t);
            }

            mono[i] = static_cast<int16_t>(std::clamp(combined * 32768.0f,
                                                         -32768.0f, 32767.0f));
        }

        Mix_Chunk* chunk = (Mix_Chunk*)SDL_malloc(sizeof(Mix_Chunk));
        if (!chunk) return;
        chunk->allocated = 1;
        size_t total_bytes = 256 * sizeof(int16_t);
        chunk->abuf = (Uint8*)SDL_malloc(total_bytes);
        chunk->alen = total_bytes;
        chunk->volume = MIX_MAX_VOLUME;
        int16_t* out = reinterpret_cast<int16_t*>(chunk->abuf);
        for (int i = 0; i < 128; ++i) {
            out[i * 2] = mono[i];
            out[i * 2 + 1] = mono[i];
        }

        Mix_Chunk* result = chunk;
        Mix_PlayChannel(-1, result, 0);
    }


    static void play_warning() {
        const int sr = 48000;
        std::vector<int16_t> mono(512);

        for (int i = 0; i < 512; ++i) {
            float t = static_cast<float>(i) / sr;


            float freq = 800.0f + std::sin(t * 200.0f * M_PI) * 400.0f;
            mono[i] = static_cast<int16_t>(std::sin(2.0f * M_PI * freq * t) * 32768.0f);
        }

        Mix_Chunk* chunk = (Mix_Chunk*)SDL_malloc(sizeof(Mix_Chunk));
        if (!chunk) return;
        chunk->allocated = 1;
        size_t total_bytes = 1024 * sizeof(int16_t);
        chunk->abuf = (Uint8*)SDL_malloc(total_bytes);
        chunk->alen = total_bytes;
        chunk->volume = MIX_MAX_VOLUME;
        int16_t* out = reinterpret_cast<int16_t*>(chunk->abuf);
        for (int i = 0; i < 512; ++i) {
            out[i * 2] = mono[i];
            out[i * 2 + 1] = mono[i];
        }

        Mix_Chunk* result = chunk;
        Mix_PlayChannel(-1, result, 0);
    }


    static void play_selection() {
        poly_synthesizer.play_sound({
            { 523.25f, 1.0f, 0.2f, 0.0f },
            { 659.25f, 0.8f, 0.15f, 22.0f }
        });
    }
};


PolySynthesizer UISoundManager::poly_synthesizer;
