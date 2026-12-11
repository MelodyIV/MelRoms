#pragma once
#define _USE_MATH_DEFINES
#include <cmath>
#ifndef M_PI
  #define M_PI 3.14159265358979323846
#endif
#include <SDL2/SDL_mixer.h>
#include <atomic>
#include <vector>
#include <memory>
#include <string>
#include <mutex>
#include <functional>
#include <cstdint>




struct FxSoundPreset {
    std::string name;
    int         version = 0;
    bool        valid = false;

    float fidelity      = 0.0f;
    float ambience      = 0.0f;
    float surround      = 0.0f;
    float dynamic_boost = 0.0f;
    float bass_boost    = 0.0f;

    bool  fidelity_bypass      = false;
    bool  ambience_bypass      = false;
    bool  surround_bypass      = false;
    bool  dynamic_boost_bypass = false;
    bool  bass_boost_bypass    = false;

    std::vector<float> eq_band_freqs;
    std::vector<float> eq_band_gains;

    float master_gain_db = 0.0f;
};

FxSoundPreset parse_fxsound_fac(const std::string& path);




struct DSPAudioBuffer {
    Sint16* data = nullptr;
    int frames = 0;
    int channels = 2;
    int sample_rate = 44100;
};




struct DSPParam {
    std::string name;
    std::function<float()> get;
    std::function<void(float)> set;
    float min_val = 0.0f;
    float max_val = 1.0f;
    bool  is_int = false;
    std::string suffix;
};




struct DSPParamWithFeedback : DSPParam {
    float current_value = 0.0f;
    float target_value = 0.0f;
    float transition_speed = 0.15f;


    std::atomic<float> current{0.0f};

    void set_to_target(float t, float speed = 0.15f) {
        target_value = t;
        if (t != current.load()) {
            current.store(t);
        }
    }


    float transition_to_target(float t, float speed = 0.15f) {
        float diff = t - current.load();
        float decay = 1.0f - (speed * 0.2f);
        float lerped = current.load() * decay + diff * (1.0f - decay);
        return lerped;
    }
};

class DSPProcessor {
public:
    virtual ~DSPProcessor() = default;
    virtual void process(DSPAudioBuffer& buf) = 0;
    virtual const char* name() const = 0;
    virtual void reset() {}
    virtual std::vector<DSPParam> params() { return {}; }
    virtual std::vector<DSPParamWithFeedback> params_with_feedback() { return {}; }

    bool active() const { return enabled_.load(); }
    void set_active(bool e) { enabled_.store(e); }
    std::atomic<bool> enabled_{true};
    std::mutex process_mutex_;
};




class EQ31 : public DSPProcessor {
public:
    static constexpr int NUM_BANDS = 31;
    static const float BAND_FREQS[NUM_BANDS];

    EQ31();
    void process(DSPAudioBuffer& buf) override;
    const char* name() const override { return "Graphic EQ (31-band)"; }
    void reset() override;
    std::vector<DSPParam> params() override;
    std::vector<DSPParamWithFeedback> params_with_feedback() override;
    void set_gain(int band, float db);
    float get_gain(int band) const;
    void set_preamp(float db) { preamp_db_.store(db); }
    float preamp() const { return preamp_db_.load(); }
    void set_sample_rate(int sr);

private:
    struct Biquad {
        float b0=1, b1=0, b2=0, a1=0, a2=0;
        float z1[2]={0,0}, z2[2]={0,0};
        void set_peaking(float freq, float sr, float gain_db, float q);
        void reset();
    };
    Biquad bands_[NUM_BANDS];
    std::atomic<float> gains_[NUM_BANDS];
    std::atomic<float> preamp_db_{0.0f};
    int sample_rate_ = 44100;
};




class ResamplerPPHS : public DSPProcessor {
public:
    explicit ResamplerPPHS(int target_rate = 48000);
    void process(DSPAudioBuffer& buf) override;
    const char* name() const override { return "Resampler (PPHS)"; }
    void reset() override;
    std::vector<DSPParam> params() override;
    void set_target_rate(int r) { target_rate_.store(r); }
    int  target_rate() const { return target_rate_.load(); }
private:
    std::atomic<int> target_rate_;
    float lp_l_ = 0.0f, lp_r_ = 0.0f;
};




class ResamplerSSRC : public DSPProcessor {
public:
    explicit ResamplerSSRC(int target_rate = 48000);
    void process(DSPAudioBuffer& buf) override;
    const char* name() const override { return "Resampler (SSRC)"; }
    void reset() override;
    std::vector<DSPParam> params() override;
    void set_target_rate(int r) { target_rate_.store(r); }
    int  target_rate() const { return target_rate_.load(); }
private:
    std::atomic<int> target_rate_;
    std::atomic<int> taps_;
    std::vector<float> hist_l_, hist_r_;
    int hist_pos_ = 0;
};




class SkipSilence : public DSPProcessor {
public:
    explicit SkipSilence(float threshold_db = -60.0f, int min_silence_ms = 200);
    void process(DSPAudioBuffer& buf) override;
    const char* name() const override { return "Skip Silence"; }
    void reset() override;
    std::vector<DSPParam> params() override;
    float threshold()  const { return threshold_db_.load(); }
    int   min_length() const { return min_silence_ms_.load(); }
private:
    std::atomic<float> threshold_db_;
    std::atomic<int>   min_silence_ms_;
    int silence_frames_ = 0;
    bool skipping_ = false;
};




class AdvancedLimiter : public DSPProcessor {
public:
    AdvancedLimiter();
    void process(DSPAudioBuffer& buf) override;
    const char* name() const override { return "Advanced Limiter"; }
    void reset() override;
    std::vector<DSPParam> params() override;
    float threshold() const { return threshold_.load(); }
    float makeup_db() const { return makeup_db_.load(); }
    float lookahead_ms() const { return lookahead_ms_.load(); }
    float release_ms() const { return release_ms_.load(); }
private:
    std::atomic<float> threshold_{0.95f};
    std::atomic<float> lookahead_ms_{5.0f};
    std::atomic<float> release_ms_{80.0f};
    std::atomic<float> makeup_db_{0.0f};
    std::vector<float> delay_l_, delay_r_;
    int delay_pos_ = 0;
    float env_ = 1.0f;
    int last_sr_ = 44100;
};




class MeierCrossfeed : public DSPProcessor {
public:
    MeierCrossfeed();
    void process(DSPAudioBuffer& buf) override;
    const char* name() const override { return "Meier Crossfeed"; }
    void reset() override;
    std::vector<DSPParam> params() override;
    float level()    const { return level_.load(); }
    float delay_us() const { return delay_us_.load(); }
private:
    std::atomic<float> level_;
    std::atomic<float> delay_us_;
    std::vector<float> delay_l_, delay_r_;
    int delay_pos_ = 0;
    float lp_state_l_ = 0.0f, lp_state_r_ = 0.0f;
    int last_sr_ = 44100;
};




class MoveStereoToRear : public DSPProcessor {
public:
    void process(DSPAudioBuffer& buf) override;
    const char* name() const override { return "Move Stereo to Rear"; }
};




class Balance : public DSPProcessor {
public:
    Balance();
    void process(DSPAudioBuffer& buf) override;
    const char* name() const override { return "Balance"; }
    std::vector<DSPParam> params() override;
    float balance() const { return balance_.load(); }
private:
    std::atomic<float> balance_{0.0f};
};

class Convert5_1ToStereo : public DSPProcessor {
public:
    void process(DSPAudioBuffer& buf) override;
    const char* name() const override { return "Convert 5.1 to Stereo"; }
};

class ConvertMonoToStereo : public DSPProcessor {
public:
    void process(DSPAudioBuffer& buf) override;
    const char* name() const override { return "Convert Mono to Stereo"; }
};

class ConvertStereoTo4Ch : public DSPProcessor {
public:
    void process(DSPAudioBuffer& buf) override;
    const char* name() const override { return "Convert Stereo to 4 Channels"; }
};

class Downmix7_1To5_1 : public DSPProcessor {
public:
    void process(DSPAudioBuffer& buf) override;
    const char* name() const override { return "Downmix 7.1 to 5.1"; }
};

class ReverseChannels : public DSPProcessor {
public:
    void process(DSPAudioBuffer& buf) override;
    const char* name() const override { return "Reverse Channels"; }
};

class RotateChannels : public DSPProcessor {
public:
    void process(DSPAudioBuffer& buf) override;
    const char* name() const override { return "Rotate Channels"; }
    std::vector<DSPParam> params() override;
private:
    std::atomic<int> rotation_{1};
};




class ReplayGainProcessor : public DSPProcessor {
public:
    ReplayGainProcessor();
    void process(DSPAudioBuffer& buf) override;
    const char* name() const override { return "ReplayGain"; }
    std::vector<DSPParam> params() override;
    void set_track_gain(float db) { track_gain_.store(db); }
    void set_album_gain(float db) { album_gain_.store(db); }
    void set_preamp(float db)     { preamp_.store(db); }
    void set_mode(int m)          { mode_.store(m); }
    float track_gain() const { return track_gain_.load(); }
    float album_gain() const { return album_gain_.load(); }
    float preamp()     const { return preamp_.load(); }
    int   mode()       const { return mode_.load(); }
private:
    std::atomic<float> track_gain_{0.0f};
    std::atomic<float> album_gain_{0.0f};
    std::atomic<float> preamp_{0.0f};
    std::atomic<int>   mode_{0};
};




class Compressor : public DSPProcessor {
public:
    Compressor();
    void process(DSPAudioBuffer& buf) override;
    const char* name() const override { return "Compressor"; }
    void reset() override;
    std::vector<DSPParam> params() override;
private:
    std::atomic<float> threshold_db_{-18.0f};
    std::atomic<float> ratio_{4.0f};
    std::atomic<float> attack_ms_{10.0f};
    std::atomic<float> release_ms_{100.0f};
    std::atomic<float> makeup_db_{0.0f};
    std::atomic<float> knee_db_{6.0f};
    float env_db_ = -100.0f;
    int last_sr_ = 44100;
};




class NoiseGate : public DSPProcessor {
public:
    NoiseGate();
    void process(DSPAudioBuffer& buf) override;
    const char* name() const override { return "Noise Gate"; }
    void reset() override;
    std::vector<DSPParam> params() override;
private:
    std::atomic<float> threshold_db_{-55.0f};
    std::atomic<float> attack_ms_{5.0f};
    std::atomic<float> release_ms_{200.0f};
    std::atomic<float> hold_ms_{60.0f};
    float env_ = 0.0f;
    float gain_ = 1.0f;
    int   hold_counter_ = 0;
    int   last_sr_ = 44100;
};




class ToneControl : public DSPProcessor {
public:
    ToneControl();
    void process(DSPAudioBuffer& buf) override;
    const char* name() const override { return "Tone Control (Bass/Treble)"; }
    void reset() override;
    std::vector<DSPParam> params() override;
    void set_sample_rate(int sr);
private:
    struct Shelf {
        float b0=1, b1=0, b2=0, a1=0, a2=0;
        float z1[2]={0,0}, z2[2]={0,0};
        void set_low_shelf(float freq, float sr, float gain_db, float q);
        void set_high_shelf(float freq, float sr, float gain_db, float q);
        void reset() { z1[0]=z1[1]=z2[0]=z2[1]=0; }
    };
    Shelf bass_, treble_;
    std::atomic<float> bass_db_{0.0f};
    std::atomic<float> treble_db_{0.0f};
    int sample_rate_ = 44100;
    void update();
};




class StereoWidener : public DSPProcessor {
public:
    StereoWidener();
    void process(DSPAudioBuffer& buf) override;
    const char* name() const override { return "Stereo Widener"; }
    std::vector<DSPParam> params() override;
private:
    std::atomic<float> width_{1.2f};
    std::atomic<float> bass_mono_{0.3f};
    float lp_l_ = 0.0f, lp_r_ = 0.0f;
};




class VocalRemover : public DSPProcessor {
public:
    VocalRemover();
    void process(DSPAudioBuffer& buf) override;
    const char* name() const override { return "Vocal Remover"; }
    std::vector<DSPParam> params() override;
private:
    std::atomic<float> amount_{1.0f};
};




class DCBlocker : public DSPProcessor {
public:
    DCBlocker();
    void process(DSPAudioBuffer& buf) override;
    const char* name() const override { return "DC Blocker"; }
    void reset() override;
    std::vector<DSPParam> params() override;
private:
    std::atomic<float> cutoff_hz_{20.0f};
    float x1_[2] = {0,0}, y1_[2] = {0,0};
    int last_sr_ = 44100;
};




class PeakNormalizer : public DSPProcessor {
public:
    PeakNormalizer();
    void process(DSPAudioBuffer& buf) override;
    const char* name() const override { return "Peak Normalizer"; }
    void reset() override;
    std::vector<DSPParam> params() override;
private:
    std::atomic<float> target_{0.95f};
    std::atomic<float> adapt_ms_{500.0f};
    float peak_ = 0.0f;
    int last_sr_ = 44100;
};




class EchoDelay : public DSPProcessor {
public:
    EchoDelay();
    void process(DSPAudioBuffer& buf) override;
    const char* name() const override { return "Echo / Delay"; }
    void reset() override;
    std::vector<DSPParam> params() override;
private:
    std::atomic<float> delay_ms_{250.0f};
    std::atomic<float> feedback_{0.35f};
    std::atomic<float> mix_{0.30f};
    std::vector<float> buf_l_, buf_r_;
    int buf_pos_ = 0;
    int last_sr_ = 44100;
};




class Reverb : public DSPProcessor {
public:
    Reverb();
    void process(DSPAudioBuffer& buf) override;
    const char* name() const override { return "Reverb"; }
    void reset() override;
    std::vector<DSPParam> params() override;
private:
    std::atomic<float> room_{0.6f};
    std::atomic<float> damping_{0.4f};
    std::atomic<float> mix_{0.25f};
    std::vector<float> comb_l_[4], comb_r_[4];
    int comb_pos_[4] = {0,0,0,0};
    int comb_len_[4] = {1557, 1617, 1491, 1422};
    std::vector<float> ap_l_[2], ap_r_[2];
    int ap_pos_[2] = {0,0};
    int ap_len_[2] = {225, 556};
    int last_sr_ = 44100;
    void rebuild_delays(int sr);
};




class SoftClip : public DSPProcessor {
public:
    SoftClip();
    void process(DSPAudioBuffer& buf) override;
    const char* name() const override { return "Soft Clip / Drive"; }
    std::vector<DSPParam> params() override;
private:
    std::atomic<float> drive_{1.5f};
    std::atomic<float> mix_{1.0f};
};




class BitCrusher : public DSPProcessor {
public:
    BitCrusher();
    void process(DSPAudioBuffer& buf) override;
    const char* name() const override { return "Bit Crusher"; }
    void reset() override;
    std::vector<DSPParam> params() override;
private:
    std::atomic<float> bits_{12.0f};
    std::atomic<float> downsample_{1.0f};
    int   hold_counter_ = 0;
    float hold_l_ = 0.0f, hold_r_ = 0.0f;
};




class DSPEngine {
public:
    DSPEngine();
    ~DSPEngine();

    bool init(int sample_rate);
    void shutdown();

    void add_processor(std::shared_ptr<DSPProcessor> proc);
    void remove_processor(size_t index);
    void move_processor(size_t from, size_t to);
    void clear_chain();
    std::vector<std::shared_ptr<DSPProcessor>> chain_snapshot();

    int  load_fxsound_preset(const FxSoundPreset& p);
    void reset_to_flat();

    bool bypassed() const { return bypassed_.load(); }
    void set_bypassed(bool b) { bypassed_.store(b); }

    float preamp() const;
    void  set_preamp(float db);
    bool  limiter_enabled() const;
    void  set_limiter_enabled(bool on);
    float bass_boost() const;
    void  set_bass_boost(float amt);
    float stereo_width() const;
    void  set_stereo_width(float w);
    float output_level() const { return output_level_.load(); }
    float bass_level() const { return bass_level_.load(); }
    float mid_level() const { return mid_level_.load(); }
    float treble_level() const { return treble_level_.load(); }
    // Real spectrum of the most recent audio (log-spaced bands, 0..1) via Goertzel.
    void spectrum(float* out, int bands) const;

    static void SDLCALL effect_callback(int chan, void* stream, int len, void* udata);

private:
    std::vector<std::shared_ptr<DSPProcessor>> chain_;
    std::mutex chain_mutex_;
    std::atomic<bool> bypassed_{false};
    std::atomic<float> output_level_{0.0f};
    std::atomic<float> bass_level_{0.0f};
    std::atomic<float> mid_level_{0.0f};
    std::atomic<float> treble_level_{0.0f};
    float mid_filter_ = 0.0f;
    float bass_mono_filter_ = 0.0f;
    float bass_filter_l_ = 0.0f;
    float bass_filter_r_ = 0.0f;
    int sample_rate_ = 44100;
    static constexpr int kRing = 4096;
    float ring_[kRing] = {};
    std::atomic<int> ring_pos_{0};
};