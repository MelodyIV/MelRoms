#include "dsp.h"
#include <iostream>
#include <algorithm>
#include <fstream>
#include <sstream>
#include <cctype>




const float EQ31::BAND_FREQS[EQ31::NUM_BANDS] = {
    20.0f, 25.0f, 31.5f, 40.0f, 50.0f, 63.0f, 80.0f, 100.0f,
    125.0f, 160.0f, 200.0f, 250.0f, 315.0f, 400.0f, 500.0f, 630.0f,
    800.0f, 1000.0f, 1250.0f, 1600.0f, 2000.0f, 2500.0f, 3150.0f, 4000.0f,
    5000.0f, 6300.0f, 8000.0f, 10000.0f, 12500.0f, 16000.0f, 20000.0f
};

void EQ31::Biquad::set_peaking(float freq, float sr, float gain_db, float q) {
    float A  = std::pow(10.0f, gain_db / 40.0f);
    float w0 = 2.0f * (float)M_PI * freq / sr;
    float cw = std::cos(w0);
    float sw = std::sin(w0);
    float alpha = sw / (2.0f * q);
    float b0n = 1.0f + alpha * A;
    float b1n = -2.0f * cw;
    float b2n = 1.0f - alpha * A;
    float a0n = 1.0f + alpha / A;
    float a1n = -2.0f * cw;
    float a2n = 1.0f - alpha / A;
    b0 = b0n / a0n; b1 = b1n / a0n; b2 = b2n / a0n;
    a1 = a1n / a0n; a2 = a2n / a0n;
}
void EQ31::Biquad::reset() { z1[0]=z1[1]=z2[0]=z2[1]=0; }

EQ31::EQ31() { for (int i = 0; i < NUM_BANDS; ++i) gains_[i].store(0.0f); }
void EQ31::set_sample_rate(int sr) {
    sample_rate_ = sr;
    for (int i = 0; i < NUM_BANDS; ++i)
        bands_[i].set_peaking(BAND_FREQS[i], (float)sr, gains_[i].load(), 1.0f);
}
void EQ31::process(DSPAudioBuffer& buf) {
    float preamp_lin = std::pow(10.0f, preamp_db_.load() * 0.05f);
    for (int f = 0; f < buf.frames; ++f) {
        float L = buf.data[f * 2]     * (1.0f / 32768.0f) * preamp_lin;
        float R = buf.data[f * 2 + 1] * (1.0f / 32768.0f) * preamp_lin;
        for (int b = 0; b < NUM_BANDS; ++b) {
            if (std::fabs(gains_[b].load()) < 0.05f) continue;
            Biquad& q = bands_[b];
            float yL = q.b0 * L + q.z1[0];
            q.z1[0]  = q.b1 * L - q.a1 * yL + q.z2[0];
            q.z2[0]  = q.b2 * L - q.a2 * yL;
            L = yL;
            float yR = q.b0 * R + q.z1[1];
            q.z1[1]  = q.b1 * R - q.a1 * yR + q.z2[1];
            q.z2[1]  = q.b2 * R - q.a2 * yR;
            R = yR;
        }
        if (L > 1.0f) L = 1.0f; else if (L < -1.0f) L = -1.0f;
        if (R > 1.0f) R = 1.0f; else if (R < -1.0f) R = -1.0f;
        buf.data[f * 2]     = (Sint16)(L * 32767.0f);
        buf.data[f * 2 + 1] = (Sint16)(R * 32767.0f);
    }
}
void EQ31::reset() { for (auto& b : bands_) b.reset(); }
void EQ31::set_gain(int band, float db) {
    if (band < 0 || band >= NUM_BANDS) return;
    gains_[band].store(db);
    bands_[band].set_peaking(BAND_FREQS[band], (float)sample_rate_, db, 1.0f);
}
float EQ31::get_gain(int band) const {
    if (band < 0 || band >= NUM_BANDS) return 0.0f;
    return gains_[band].load();
}
std::vector<DSPParam> EQ31::params() {
    return {
        { "Preamp", [this](){ return preamp_db_.load(); },
                    [this](float v){ set_preamp(v); },
                    -12.0f, 12.0f, false, " dB" }
    };
}




std::vector<DSPParamWithFeedback> EQ31::params_with_feedback() {
    std::vector<DSPParamWithFeedback> result(1);
    auto& preamp = result.front();
    preamp.name = "Preamp";
    preamp.get = [this](){ return preamp_db_.load(); };
    preamp.set = [this](float v){ set_preamp(v); };
    preamp.min_val = -12.0f;
    preamp.max_val = 12.0f;
    preamp.suffix = " dB";
    return result;
}




ResamplerPPHS::ResamplerPPHS(int target_rate) : target_rate_(target_rate) {}
void ResamplerPPHS::process(DSPAudioBuffer& buf) {
    int target = target_rate_.load();
    float ratio = (float)target / (float)buf.sample_rate;
    if (ratio >= 0.999f) return;
    float rc = 1.0f / (2.0f * (float)M_PI * (0.45f * ratio * buf.sample_rate));
    float dt = 1.0f / (float)buf.sample_rate;
    float alpha = dt / (rc + dt);
    for (int f = 0; f < buf.frames; ++f) {
        float L = buf.data[f * 2]     * (1.0f / 32768.0f);
        float R = buf.data[f * 2 + 1] * (1.0f / 32768.0f);
        lp_l_ += alpha * (L - lp_l_);
        lp_r_ += alpha * (R - lp_r_);
        buf.data[f * 2]     = (Sint16)(std::clamp(lp_l_, -1.0f, 1.0f) * 32767.0f);
        buf.data[f * 2 + 1] = (Sint16)(std::clamp(lp_r_, -1.0f, 1.0f) * 32767.0f);
    }
}
void ResamplerPPHS::reset() { lp_l_ = lp_r_ = 0.0f; }
std::vector<DSPParam> ResamplerPPHS::params() {
    return {
        { "Target rate", [this](){ return (float)target_rate_.load(); },
                         [this](float v){ target_rate_.store((int)v); },
                         8000.0f, 192000.0f, true, " Hz" }
    };
}




ResamplerSSRC::ResamplerSSRC(int target_rate)
    : target_rate_(target_rate), taps_(32) {
    hist_l_.assign(taps_.load(), 0.0f);
    hist_r_.assign(taps_.load(), 0.0f);
}
void ResamplerSSRC::process(DSPAudioBuffer& buf) {
    int target = target_rate_.load();
    float ratio = (float)target / (float)buf.sample_rate;
    if (ratio >= 0.999f) return;
    int N = taps_.load();
    if ((int)hist_l_.size() != N) {
        hist_l_.assign(N, 0.0f);
        hist_r_.assign(N, 0.0f);
        hist_pos_ = 0;
    }
    float fc = 0.45f * ratio;
    if (fc > 0.499f) fc = 0.499f;
    std::vector<float> h(N);
    float sum = 0.0f;
    for (int i = 0; i < N; ++i) {
        int  m = i - (N - 1) / 2;
        float x = (float)m;
        float sinc = (x == 0.0f) ? 2.0f * fc
                                 : std::sin(2.0f * (float)M_PI * fc * x)
                                   / ((float)M_PI * x);
        float w = 0.54f - 0.46f * std::cos(2.0f * (float)M_PI * i / (float)(N - 1));
        h[i] = sinc * w;
        sum += h[i];
    }
    if (sum != 0.0f) for (auto& v : h) v /= sum;
    for (int f = 0; f < buf.frames; ++f) {
        float L = buf.data[f * 2]     * (1.0f / 32768.0f);
        float R = buf.data[f * 2 + 1] * (1.0f / 32768.0f);
        hist_l_[hist_pos_] = L;
        hist_r_[hist_pos_] = R;
        hist_pos_ = (hist_pos_ + 1) % N;
        float accL = 0.0f, accR = 0.0f;
        int idx = hist_pos_;
        for (int i = 0; i < N; ++i) {
            accL += hist_l_[idx] * h[i];
            accR += hist_r_[idx] * h[i];
            idx = (idx + 1) % N;
        }
        buf.data[f * 2]     = (Sint16)(std::clamp(accL, -1.0f, 1.0f) * 32767.0f);
        buf.data[f * 2 + 1] = (Sint16)(std::clamp(accR, -1.0f, 1.0f) * 32767.0f);
    }
}
void ResamplerSSRC::reset() {
    std::fill(hist_l_.begin(), hist_l_.end(), 0.0f);
    std::fill(hist_r_.begin(), hist_r_.end(), 0.0f);
    hist_pos_ = 0;
}
std::vector<DSPParam> ResamplerSSRC::params() {
    return {
        { "Target rate", [this](){ return (float)target_rate_.load(); },
                         [this](float v){ target_rate_.store((int)v); },
                         8000.0f, 192000.0f, true, " Hz" },
        { "Filter taps", [this](){ return (float)taps_.load(); },
                         [this](float v){ taps_.store((int)v); },
                         8.0f, 128.0f, true, "" }
    };
}




SkipSilence::SkipSilence(float threshold_db, int min_silence_ms)
    : threshold_db_(threshold_db), min_silence_ms_(min_silence_ms) {}

void SkipSilence::process(DSPAudioBuffer& buf) {
    float threshold = std::pow(10.0f, threshold_db_.load() / 20.0f);
    int min_frames = (min_silence_ms_.load() * buf.sample_rate) / 1000;
    if (min_frames < 1) min_frames = 1;
    for (int f = 0; f < buf.frames; ++f) {
        float L = std::fabs(buf.data[f * 2]     / 32768.0f);
        float R = std::fabs(buf.data[f * 2 + 1] / 32768.0f);
        if (L < threshold && R < threshold) ++silence_frames_;
        else { silence_frames_ = 0; skipping_ = false; }
        if (silence_frames_ > min_frames) skipping_ = true;
        if (skipping_) { buf.data[f * 2] = 0; buf.data[f * 2 + 1] = 0; }
    }
}
void SkipSilence::reset() { silence_frames_ = 0; skipping_ = false; }
std::vector<DSPParam> SkipSilence::params() {
    return {
        { "Threshold", [this](){ return threshold_db_.load(); },
                       [this](float v){ threshold_db_.store(v); },
                       -90.0f, -20.0f, false, " dB" },
        { "Min silence", [this](){ return (float)min_silence_ms_.load(); },
                         [this](float v){ min_silence_ms_.store((int)v); },
                         20.0f, 2000.0f, true, " ms" }
    };
}




AdvancedLimiter::AdvancedLimiter() {}
void AdvancedLimiter::process(DSPAudioBuffer& buf) {
    const int sr = buf.sample_rate;
    if (sr != last_sr_) { delay_l_.clear(); delay_r_.clear(); last_sr_ = sr; }

    int lookahead = (int)(lookahead_ms_.load() * 0.001f * sr);
    if (lookahead < 1) lookahead = 1;
    if ((int)delay_l_.size() != lookahead) {
        delay_l_.assign(lookahead, 0.0f);
        delay_r_.assign(lookahead, 0.0f);
        delay_pos_ = 0;
    }
    const float threshold = threshold_.load();
    const float makeup    = std::pow(10.0f, makeup_db_.load() / 20.0f);


    float rel_frames = std::max(1.0f, release_ms_.load() * 0.001f * sr);
    const float release_coef = 1.0f - std::exp(-1.0f / rel_frames);

    for (int f = 0; f < buf.frames; ++f) {
        float inL = buf.data[f * 2]     * (1.0f / 32768.0f);
        float inR = buf.data[f * 2 + 1] * (1.0f / 32768.0f);



        float peak = std::max(std::fabs(inL), std::fabs(inR));
        float target = (peak > threshold) ? (threshold / peak) : 1.0f;


        if (target < env_) env_ = target;
        else env_ += release_coef * (target - env_);
        if (env_ < 0.0f) env_ = 0.0f;
        if (env_ > 1.0f) env_ = 1.0f;


        float outL = delay_l_[delay_pos_];
        float outR = delay_r_[delay_pos_];

        delay_l_[delay_pos_] = inL;
        delay_r_[delay_pos_] = inR;
        delay_pos_ = (delay_pos_ + 1) % lookahead;


        outL = outL * env_ * makeup;
        outR = outR * env_ * makeup;

        if (outL > 1.0f) outL = 1.0f; else if (outL < -1.0f) outL = -1.0f;
        if (outR > 1.0f) outR = 1.0f; else if (outR < -1.0f) outR = -1.0f;
        buf.data[f * 2]     = (Sint16)(outL * 32767.0f);
        buf.data[f * 2 + 1] = (Sint16)(outR * 32767.0f);
    }
}
void AdvancedLimiter::reset() {
    env_ = 1.0f;
    std::fill(delay_l_.begin(), delay_l_.end(), 0.0f);
    std::fill(delay_r_.begin(), delay_r_.end(), 0.0f);
    delay_pos_ = 0;
}
std::vector<DSPParam> AdvancedLimiter::params() {
    return {
        { "Threshold", [this](){ return threshold_.load(); },
                       [this](float v){ threshold_.store(v); },
                       0.50f, 1.00f, false, "" },
        { "Lookahead", [this](){ return lookahead_ms_.load(); },
                       [this](float v){ lookahead_ms_.store(v); delay_l_.clear(); delay_r_.clear(); },
                       0.5f, 20.0f, false, " ms" },
        { "Release", [this](){ return release_ms_.load(); },
                     [this](float v){ release_ms_.store(v); },
                     10.0f, 500.0f, false, " ms" },
        { "Makeup", [this](){ return makeup_db_.load(); },
                    [this](float v){ makeup_db_.store(v); },
                    0.0f, 12.0f, false, " dB" }
    };
}




MeierCrossfeed::MeierCrossfeed() : level_(0.3f), delay_us_(300.0f) {}
void MeierCrossfeed::process(DSPAudioBuffer& buf) {
    if (buf.sample_rate != last_sr_) {
        int dl = (int)((delay_us_.load() * 1e-6f) * buf.sample_rate);
        if (dl < 1) dl = 1;
        delay_l_.assign(dl, 0.0f);
        delay_r_.assign(dl, 0.0f);
        delay_pos_ = 0;
        last_sr_ = buf.sample_rate;
    }
    float mix = level_.load();
    int dl = (int)delay_l_.size();
    if (dl < 1) dl = 1;
    for (int f = 0; f < buf.frames; ++f) {
        float L = buf.data[f * 2]     * (1.0f / 32768.0f);
        float R = buf.data[f * 2 + 1] * (1.0f / 32768.0f);
        float dR = delay_r_[delay_pos_];
        float dL = delay_l_[delay_pos_];
        delay_l_[delay_pos_] = L;
        delay_r_[delay_pos_] = R;
        delay_pos_ = (delay_pos_ + 1) % dl;
        lp_state_l_ += 0.1f * (dR - lp_state_l_);
        lp_state_r_ += 0.1f * (dL - lp_state_r_);
        float outL = L + lp_state_l_ * mix;
        float outR = R + lp_state_r_ * mix;
        buf.data[f * 2]     = (Sint16)(std::clamp(outL, -1.0f, 1.0f) * 32767.0f);
        buf.data[f * 2 + 1] = (Sint16)(std::clamp(outR, -1.0f, 1.0f) * 32767.0f);
    }
}
void MeierCrossfeed::reset() {
    std::fill(delay_l_.begin(), delay_l_.end(), 0.0f);
    std::fill(delay_r_.begin(), delay_r_.end(), 0.0f);
    delay_pos_ = 0;
    lp_state_l_ = lp_state_r_ = 0.0f;
}
std::vector<DSPParam> MeierCrossfeed::params() {
    return {
        { "Level", [this](){ return level_.load(); },
                   [this](float v){ level_.store(v); },
                   0.0f, 1.0f, false, "" },
        { "Delay", [this](){ return delay_us_.load(); },
                   [this](float v){ delay_us_.store(v); delay_l_.clear(); delay_r_.clear(); },
                   50.0f, 1000.0f, false, " us" }
    };
}




void MoveStereoToRear::process(DSPAudioBuffer& buf) { (void)buf; }




Balance::Balance() {}
void Balance::process(DSPAudioBuffer& buf) {
    float bal = balance_.load();
    float left_gain  = (bal > 0.0f) ? (1.0f - bal) : 1.0f;
    float right_gain = (bal < 0.0f) ? (1.0f + bal) : 1.0f;
    for (int f = 0; f < buf.frames; ++f) {
        buf.data[f * 2]     = (Sint16)(buf.data[f * 2]     * left_gain);
        buf.data[f * 2 + 1] = (Sint16)(buf.data[f * 2 + 1] * right_gain);
    }
}
std::vector<DSPParam> Balance::params() {
    return {
        { "Balance", [this](){ return balance_.load(); },
                     [this](float v){ balance_.store(v); },
                     -1.0f, 1.0f, false, "" }
    };
}




void Convert5_1ToStereo::process(DSPAudioBuffer& buf)   { (void)buf; }
void ConvertMonoToStereo::process(DSPAudioBuffer& buf)  { (void)buf; }
void ConvertStereoTo4Ch::process(DSPAudioBuffer& buf)   { (void)buf; }
void Downmix7_1To5_1::process(DSPAudioBuffer& buf)      { (void)buf; }

void ReverseChannels::process(DSPAudioBuffer& buf) {
    for (int f = 0; f < buf.frames; ++f)
        std::swap(buf.data[f * 2], buf.data[f * 2 + 1]);
}
void RotateChannels::process(DSPAudioBuffer& buf) {
    if ((rotation_.load() & 1) == 1) {
        for (int f = 0; f < buf.frames; ++f)
            std::swap(buf.data[f * 2], buf.data[f * 2 + 1]);
    }
}
std::vector<DSPParam> RotateChannels::params() {
    return {
        { "Rotation", [this](){ return (float)rotation_.load(); },
                      [this](float v){ rotation_.store((int)v); },
                      0.0f, 7.0f, true, "" }
    };
}




ReplayGainProcessor::ReplayGainProcessor() {}
void ReplayGainProcessor::process(DSPAudioBuffer& buf) {
    float gain_db = (mode_.load() == 0) ? track_gain_.load() : album_gain_.load();
    gain_db += preamp_.load();
    if (std::fabs(gain_db) < 0.01f) return;
    float gain = std::pow(10.0f, gain_db / 20.0f);
    for (int f = 0; f < buf.frames * 2; ++f) {
        float s = buf.data[f] * (1.0f / 32768.0f) * gain;
        if (s > 1.0f) s = 1.0f; else if (s < -1.0f) s = -1.0f;
        buf.data[f] = (Sint16)(s * 32767.0f);
    }
}
std::vector<DSPParam> ReplayGainProcessor::params() {
    return {
        { "Track gain", [this](){ return track_gain_.load(); },
                        [this](float v){ track_gain_.store(v); },
                        -30.0f, 30.0f, false, " dB" },
        { "Album gain", [this](){ return album_gain_.load(); },
                        [this](float v){ album_gain_.store(v); },
                        -30.0f, 30.0f, false, " dB" },
        { "Preamp",     [this](){ return preamp_.load(); },
                        [this](float v){ preamp_.store(v); },
                        -12.0f, 12.0f, false, " dB" },
        { "Mode (0=trk,1=alb)", [this](){ return (float)mode_.load(); },
                                [this](float v){ mode_.store((int)v); },
                                0.0f, 1.0f, true, "" }
    };
}




Compressor::Compressor() {}
void Compressor::process(DSPAudioBuffer& buf) {
    int sr = buf.sample_rate;
    if (sr != last_sr_) { last_sr_ = sr; env_db_ = -100.0f; }

    const float thr_db   = threshold_db_.load();
    const float ratio    = std::max(1.0f, ratio_.load());
    const float makeup   = std::pow(10.0f, makeup_db_.load() / 20.0f);
    const float knee_db  = std::max(0.0f, knee_db_.load());
    const float atk_fr   = std::max(1.0f, attack_ms_.load()  * 0.001f * sr);
    const float rel_fr   = std::max(1.0f, release_ms_.load() * 0.001f * sr);
    const float atk_coef = 1.0f - std::exp(-1.0f / atk_fr);
    const float rel_coef = 1.0f - std::exp(-1.0f / rel_fr);

    for (int f = 0; f < buf.frames; ++f) {
        float L = buf.data[f * 2]     * (1.0f / 32768.0f);
        float R = buf.data[f * 2 + 1] * (1.0f / 32768.0f);


        float peak = std::max(std::fabs(L), std::fabs(R)) + 1e-9f;
        float peak_db = 20.0f * std::log10(peak);


        if (peak_db > env_db_) env_db_ += atk_coef * (peak_db - env_db_);
        else                   env_db_ += rel_coef * (peak_db - env_db_);


        float over = env_db_ - thr_db;
        float gr_db = 0.0f;
        if (over > knee_db * 0.5f) {
            gr_db = -over * (1.0f - 1.0f / ratio);
        } else if (over > -knee_db * 0.5f) {

            float x = over + knee_db * 0.5f;
            gr_db = -(1.0f - 1.0f / ratio) * (x * x) / (2.0f * knee_db);
        }
        float gain = std::pow(10.0f, gr_db / 20.0f) * makeup;

        L *= gain;
        R *= gain;
        if (L > 1.0f) L = 1.0f; else if (L < -1.0f) L = -1.0f;
        if (R > 1.0f) R = 1.0f; else if (R < -1.0f) R = -1.0f;
        buf.data[f * 2]     = (Sint16)(L * 32767.0f);
        buf.data[f * 2 + 1] = (Sint16)(R * 32767.0f);
    }
}
void Compressor::reset() { env_db_ = -100.0f; }
std::vector<DSPParam> Compressor::params() {
    return {
        { "Threshold",  [this](){ return threshold_db_.load(); },
                        [this](float v){ threshold_db_.store(v); },
                        -60.0f, 0.0f, false, " dB" },
        { "Ratio",      [this](){ return ratio_.load(); },
                        [this](float v){ ratio_.store(v); },
                        1.0f, 20.0f, false, ":1" },
        { "Attack",     [this](){ return attack_ms_.load(); },
                        [this](float v){ attack_ms_.store(v); },
                        0.1f, 200.0f, false, " ms" },
        { "Release",    [this](){ return release_ms_.load(); },
                        [this](float v){ release_ms_.store(v); },
                        10.0f, 2000.0f, false, " ms" },
        { "Knee",       [this](){ return knee_db_.load(); },
                        [this](float v){ knee_db_.store(v); },
                        0.0f, 24.0f, false, " dB" },
        { "Makeup",     [this](){ return makeup_db_.load(); },
                        [this](float v){ makeup_db_.store(v); },
                        0.0f, 24.0f, false, " dB" }
    };
}




NoiseGate::NoiseGate() {}
void NoiseGate::process(DSPAudioBuffer& buf) {
    int sr = buf.sample_rate;
    if (sr != last_sr_) { last_sr_ = sr; }

    const float thr = std::pow(10.0f, threshold_db_.load() / 20.0f);
    const float atk_fr = std::max(1.0f, attack_ms_.load()  * 0.001f * sr);
    const float rel_fr = std::max(1.0f, release_ms_.load() * 0.001f * sr);
    const int   hold_fr = (int)(hold_ms_.load() * 0.001f * sr);
    const float atk_coef = 1.0f - std::exp(-1.0f / atk_fr);
    const float rel_coef = 1.0f - std::exp(-1.0f / rel_fr);

    for (int f = 0; f < buf.frames; ++f) {
        float L = buf.data[f * 2]     * (1.0f / 32768.0f);
        float R = buf.data[f * 2 + 1] * (1.0f / 32768.0f);
        float peak = std::max(std::fabs(L), std::fabs(R));

        if (peak > thr) {

            hold_counter_ = hold_fr;
            gain_ += atk_coef * (1.0f - gain_);
        } else {
            if (hold_counter_ > 0) --hold_counter_;
            else gain_ += rel_coef * (0.0f - gain_);
        }

        L *= gain_;
        R *= gain_;
        buf.data[f * 2]     = (Sint16)(std::clamp(L, -1.0f, 1.0f) * 32767.0f);
        buf.data[f * 2 + 1] = (Sint16)(std::clamp(R, -1.0f, 1.0f) * 32767.0f);
    }
    env_ = gain_;
}
void NoiseGate::reset() { env_ = 0.0f; gain_ = 1.0f; hold_counter_ = 0; }
std::vector<DSPParam> NoiseGate::params() {
    return {
        { "Threshold", [this](){ return threshold_db_.load(); },
                       [this](float v){ threshold_db_.store(v); },
                       -80.0f, -20.0f, false, " dB" },
        { "Attack",    [this](){ return attack_ms_.load(); },
                       [this](float v){ attack_ms_.store(v); },
                       0.5f, 50.0f, false, " ms" },
        { "Release",   [this](){ return release_ms_.load(); },
                       [this](float v){ release_ms_.store(v); },
                       10.0f, 2000.0f, false, " ms" },
        { "Hold",      [this](){ return hold_ms_.load(); },
                       [this](float v){ hold_ms_.store(v); },
                       0.0f, 500.0f, false, " ms" }
    };
}




void ToneControl::Shelf::set_low_shelf(float freq, float sr, float gain_db, float q) {
    float A  = std::pow(10.0f, gain_db / 40.0f);
    float w0 = 2.0f * (float)M_PI * freq / sr;
    float cw = std::cos(w0);
    float sw = std::sin(w0);
    float alpha = sw / (2.0f * q);
    float two_sqrtA_alpha = 2.0f * std::sqrt(A) * alpha;
    float b0n =      A * ((A + 1.0f) - (A - 1.0f) * cw + two_sqrtA_alpha);
    float b1n =  2.0f * A * ((A - 1.0f) - (A + 1.0f) * cw);
    float b2n =      A * ((A + 1.0f) - (A - 1.0f) * cw - two_sqrtA_alpha);
    float a0n =           (A + 1.0f) + (A - 1.0f) * cw + two_sqrtA_alpha;
    float a1n = -2.0f *   ((A - 1.0f) + (A + 1.0f) * cw);
    float a2n =           (A + 1.0f) + (A - 1.0f) * cw - two_sqrtA_alpha;
    b0 = b0n / a0n; b1 = b1n / a0n; b2 = b2n / a0n;
    a1 = a1n / a0n; a2 = a2n / a0n;
}
void ToneControl::Shelf::set_high_shelf(float freq, float sr, float gain_db, float q) {
    float A  = std::pow(10.0f, gain_db / 40.0f);
    float w0 = 2.0f * (float)M_PI * freq / sr;
    float cw = std::cos(w0);
    float sw = std::sin(w0);
    float alpha = sw / (2.0f * q);
    float two_sqrtA_alpha = 2.0f * std::sqrt(A) * alpha;
    float b0n =      A * ((A + 1.0f) + (A - 1.0f) * cw + two_sqrtA_alpha);
    float b1n = -2.0f * A * ((A - 1.0f) + (A + 1.0f) * cw);
    float b2n =      A * ((A + 1.0f) + (A - 1.0f) * cw - two_sqrtA_alpha);
    float a0n =           (A + 1.0f) - (A - 1.0f) * cw + two_sqrtA_alpha;
    float a1n =  2.0f *   ((A - 1.0f) - (A + 1.0f) * cw);
    float a2n =           (A + 1.0f) - (A - 1.0f) * cw - two_sqrtA_alpha;
    b0 = b0n / a0n; b1 = b1n / a0n; b2 = b2n / a0n;
    a1 = a1n / a0n; a2 = a2n / a0n;
}
ToneControl::ToneControl() { update(); }
void ToneControl::set_sample_rate(int sr) { sample_rate_ = sr; update(); }
void ToneControl::update() {
    bass_.set_low_shelf(200.0f, (float)sample_rate_, bass_db_.load(), 0.707f);
    treble_.set_high_shelf(4000.0f, (float)sample_rate_, treble_db_.load(), 0.707f);
}
void ToneControl::process(DSPAudioBuffer& buf) {

    bass_.set_low_shelf(200.0f, (float)buf.sample_rate, bass_db_.load(), 0.707f);
    treble_.set_high_shelf(4000.0f, (float)buf.sample_rate, treble_db_.load(), 0.707f);
    for (int f = 0; f < buf.frames; ++f) {
        float L = buf.data[f * 2]     * (1.0f / 32768.0f);
        float R = buf.data[f * 2 + 1] * (1.0f / 32768.0f);

        float yL = bass_.b0 * L + bass_.z1[0];
        bass_.z1[0] = bass_.b1 * L - bass_.a1 * yL + bass_.z2[0];
        bass_.z2[0] = bass_.b2 * L - bass_.a2 * yL;
        L = yL;
        float yR = bass_.b0 * R + bass_.z1[1];
        bass_.z1[1] = bass_.b1 * R - bass_.a1 * yR + bass_.z2[1];
        bass_.z2[1] = bass_.b2 * R - bass_.a2 * yR;
        R = yR;

        yL = treble_.b0 * L + treble_.z1[0];
        treble_.z1[0] = treble_.b1 * L - treble_.a1 * yL + treble_.z2[0];
        treble_.z2[0] = treble_.b2 * L - treble_.a2 * yL;
        L = yL;
        yR = treble_.b0 * R + treble_.z1[1];
        treble_.z1[1] = treble_.b1 * R - treble_.a1 * yR + treble_.z2[1];
        treble_.z2[1] = treble_.b2 * R - treble_.a2 * yR;
        R = yR;
        buf.data[f * 2]     = (Sint16)(std::clamp(L, -1.0f, 1.0f) * 32767.0f);
        buf.data[f * 2 + 1] = (Sint16)(std::clamp(R, -1.0f, 1.0f) * 32767.0f);
    }
}
void ToneControl::reset() { bass_.reset(); treble_.reset(); }
std::vector<DSPParam> ToneControl::params() {
    return {
        { "Bass",   [this](){ return bass_db_.load(); },
                    [this](float v){ bass_db_.store(v); },
                    -12.0f, 12.0f, false, " dB" },
        { "Treble", [this](){ return treble_db_.load(); },
                    [this](float v){ treble_db_.store(v); },
                    -12.0f, 12.0f, false, " dB" }
    };
}




StereoWidener::StereoWidener() {}
void StereoWidener::process(DSPAudioBuffer& buf) {
    float width = width_.load();
    float bm    = bass_mono_.load();

    const float a = 0.03f;
    for (int f = 0; f < buf.frames; ++f) {
        float L = buf.data[f * 2]     * (1.0f / 32768.0f);
        float R = buf.data[f * 2 + 1] * (1.0f / 32768.0f);

        float mid  = (L + R) * 0.5f;
        float side = (L - R) * 0.5f;


        float mono_in = (L + R) * 0.5f;
        lp_l_ += a * (mono_in - lp_l_);
        float bass = lp_l_ * bm;

        side *= width;
        float newL = mid + side;
        float newR = mid - side;


        newL = newL * (1.0f - bm) + (mid + bass) * bm;
        newR = newR * (1.0f - bm) + (mid + bass) * bm;

        buf.data[f * 2]     = (Sint16)(std::clamp(newL, -1.0f, 1.0f) * 32767.0f);
        buf.data[f * 2 + 1] = (Sint16)(std::clamp(newR, -1.0f, 1.0f) * 32767.0f);
    }
}
std::vector<DSPParam> StereoWidener::params() {
    return {
        { "Width",     [this](){ return width_.load(); },
                       [this](float v){ width_.store(v); },
                       0.0f, 2.0f, false, " x" },
        { "Bass mono", [this](){ return bass_mono_.load(); },
                       [this](float v){ bass_mono_.store(v); },
                       0.0f, 1.0f, false, "" }
    };
}




VocalRemover::VocalRemover() {}
void VocalRemover::process(DSPAudioBuffer& buf) {
    float amt = amount_.load();
    if (amt < 0.001f) return;
    for (int f = 0; f < buf.frames; ++f) {
        float L = buf.data[f * 2]     * (1.0f / 32768.0f);
        float R = buf.data[f * 2 + 1] * (1.0f / 32768.0f);

        float side = (L - R) * 0.5f;

        float outL = L * (1.0f - amt) + side * amt;
        float outR = R * (1.0f - amt) - side * amt;
        buf.data[f * 2]     = (Sint16)(std::clamp(outL, -1.0f, 1.0f) * 32767.0f);
        buf.data[f * 2 + 1] = (Sint16)(std::clamp(outR, -1.0f, 1.0f) * 32767.0f);
    }
}
std::vector<DSPParam> VocalRemover::params() {
    return {
        { "Amount", [this](){ return amount_.load(); },
                    [this](float v){ amount_.store(v); },
                    0.0f, 1.0f, false, "" }
    };
}




DCBlocker::DCBlocker() {}
void DCBlocker::process(DSPAudioBuffer& buf) {
    if (buf.sample_rate != last_sr_) last_sr_ = buf.sample_rate;
    float fc = cutoff_hz_.load();
    float R = 1.0f - (2.0f * (float)M_PI * fc / (float)buf.sample_rate);
    if (R < 0.0f) R = 0.0f;
    if (R > 0.9999f) R = 0.9999f;
    for (int f = 0; f < buf.frames; ++f) {
        float L = buf.data[f * 2]     * (1.0f / 32768.0f);
        float R_ = buf.data[f * 2 + 1] * (1.0f / 32768.0f);
        float yL = L - x1_[0] + R * y1_[0];
        float yR = R_ - x1_[1] + R * y1_[1];
        x1_[0] = L; y1_[0] = yL;
        x1_[1] = R_; y1_[1] = yR;
        buf.data[f * 2]     = (Sint16)(std::clamp(yL, -1.0f, 1.0f) * 32767.0f);
        buf.data[f * 2 + 1] = (Sint16)(std::clamp(yR, -1.0f, 1.0f) * 32767.0f);
    }
}
void DCBlocker::reset() { x1_[0]=x1_[1]=y1_[0]=y1_[1]=0.0f; }
std::vector<DSPParam> DCBlocker::params() {
    return {
        { "Cutoff", [this](){ return cutoff_hz_.load(); },
                    [this](float v){ cutoff_hz_.store(v); },
                    1.0f, 100.0f, false, " Hz" }
    };
}




PeakNormalizer::PeakNormalizer() {}
void PeakNormalizer::process(DSPAudioBuffer& buf) {
    if (buf.sample_rate != last_sr_) last_sr_ = buf.sample_rate;
    float target = target_.load();
    float adapt_fr = std::max(1.0f, adapt_ms_.load() * 0.001f * buf.sample_rate);
    float coef = 1.0f - std::exp(-1.0f / adapt_fr);

    for (int f = 0; f < buf.frames; ++f) {
        float L = buf.data[f * 2]     * (1.0f / 32768.0f);
        float R = buf.data[f * 2 + 1] * (1.0f / 32768.0f);
        float peak = std::max(std::fabs(L), std::fabs(R));
        if (peak > peak_) peak_ = peak;
        else              peak_ += coef * (peak - peak_);
        float gain = (peak_ > 1e-6f) ? (target / peak_) : 1.0f;
        if (gain > 8.0f) gain = 8.0f;
        L *= gain; R *= gain;
        buf.data[f * 2]     = (Sint16)(std::clamp(L, -1.0f, 1.0f) * 32767.0f);
        buf.data[f * 2 + 1] = (Sint16)(std::clamp(R, -1.0f, 1.0f) * 32767.0f);
    }
}
void PeakNormalizer::reset() { peak_ = 0.0f; }
std::vector<DSPParam> PeakNormalizer::params() {
    return {
        { "Target",    [this](){ return target_.load(); },
                       [this](float v){ target_.store(v); },
                       0.5f, 1.0f, false, "" },
        { "Adapt (ms)", [this](){ return adapt_ms_.load(); },
                        [this](float v){ adapt_ms_.store(v); },
                        50.0f, 5000.0f, false, " ms" }
    };
}




EchoDelay::EchoDelay() {}
void EchoDelay::process(DSPAudioBuffer& buf) {
    if (buf.sample_rate != last_sr_) {
        int n = (int)(delay_ms_.load() * 0.001f * buf.sample_rate);
        if (n < 1) n = 1;
        buf_l_.assign(n, 0.0f);
        buf_r_.assign(n, 0.0f);
        buf_pos_ = 0;
        last_sr_ = buf.sample_rate;
    }
    float fb  = feedback_.load();
    float mix = mix_.load();
    int n = (int)buf_l_.size();
    if (n < 1) n = 1;
    for (int f = 0; f < buf.frames; ++f) {
        float L = buf.data[f * 2]     * (1.0f / 32768.0f);
        float R = buf.data[f * 2 + 1] * (1.0f / 32768.0f);
        float dL = buf_l_[buf_pos_];
        float dR = buf_r_[buf_pos_];
        buf_l_[buf_pos_] = L + dL * fb;
        buf_r_[buf_pos_] = R + dR * fb;
        buf_pos_ = (buf_pos_ + 1) % n;
        float outL = L * (1.0f - mix) + dL * mix;
        float outR = R * (1.0f - mix) + dR * mix;
        buf.data[f * 2]     = (Sint16)(std::clamp(outL, -1.0f, 1.0f) * 32767.0f);
        buf.data[f * 2 + 1] = (Sint16)(std::clamp(outR, -1.0f, 1.0f) * 32767.0f);
    }
}
void EchoDelay::reset() {
    std::fill(buf_l_.begin(), buf_l_.end(), 0.0f);
    std::fill(buf_r_.begin(), buf_r_.end(), 0.0f);
    buf_pos_ = 0;
}
std::vector<DSPParam> EchoDelay::params() {
    return {
        { "Delay",    [this](){ return delay_ms_.load(); },
                      [this](float v){ delay_ms_.store(v); buf_l_.clear(); buf_r_.clear(); },
                      10.0f, 1500.0f, false, " ms" },
        { "Feedback", [this](){ return feedback_.load(); },
                      [this](float v){ feedback_.store(v); },
                      0.0f, 0.9f, false, "" },
        { "Mix",      [this](){ return mix_.load(); },
                      [this](float v){ mix_.store(v); },
                      0.0f, 1.0f, false, "" }
    };
}




Reverb::Reverb() { rebuild_delays(44100); }
void Reverb::rebuild_delays(int sr) {
    float scale = (float)sr / 44100.0f;
    for (int i = 0; i < 4; ++i) {
        int len = (int)(comb_len_[i] * scale);
        if (len < 1) len = 1;
        comb_l_[i].assign(len, 0.0f);
        comb_r_[i].assign(len, 0.0f);
        comb_pos_[i] = 0;
    }
    for (int i = 0; i < 2; ++i) {
        int len = (int)(ap_len_[i] * scale);
        if (len < 1) len = 1;
        ap_l_[i].assign(len, 0.0f);
        ap_r_[i].assign(len, 0.0f);
        ap_pos_[i] = 0;
    }
    last_sr_ = sr;
}
void Reverb::process(DSPAudioBuffer& buf) {
    if (buf.sample_rate != last_sr_) rebuild_delays(buf.sample_rate);
    float room = room_.load();
    float damp = damping_.load();
    float mix  = mix_.load();
    for (int f = 0; f < buf.frames; ++f) {
        float inL = buf.data[f * 2]     * (1.0f / 32768.0f);
        float inR = buf.data[f * 2 + 1] * (1.0f / 32768.0f);

        float mono = (inL + inR) * 0.5f;
        float wet = 0.0f;
        for (int i = 0; i < 4; ++i) {
            int n = (int)comb_l_[i].size();
            if (n < 1) continue;
            float d = comb_l_[i][comb_pos_[i]];
            wet += d;

            float fb = d * (1.0f - damp) * (0.7f + room * 0.28f);
            comb_l_[i][comb_pos_[i]] = mono + fb;
            comb_r_[i][comb_pos_[i]] = mono + fb;
            comb_pos_[i] = (comb_pos_[i] + 1) % n;
        }
        wet *= 0.25f;

        for (int i = 0; i < 2; ++i) {
            int n = (int)ap_l_[i].size();
            if (n < 1) continue;
            float d = ap_l_[i][ap_pos_[i]];
            float out = -wet + d;
            ap_l_[i][ap_pos_[i]] = wet + d * 0.5f;
            wet = out;
            ap_pos_[i] = (ap_pos_[i] + 1) % n;
        }
        float outL = inL * (1.0f - mix) + wet * mix;
        float outR = inR * (1.0f - mix) + wet * mix;
        buf.data[f * 2]     = (Sint16)(std::clamp(outL, -1.0f, 1.0f) * 32767.0f);
        buf.data[f * 2 + 1] = (Sint16)(std::clamp(outR, -1.0f, 1.0f) * 32767.0f);
    }
}
void Reverb::reset() {
    for (int i = 0; i < 4; ++i) {
        std::fill(comb_l_[i].begin(), comb_l_[i].end(), 0.0f);
        std::fill(comb_r_[i].begin(), comb_r_[i].end(), 0.0f);
        comb_pos_[i] = 0;
    }
    for (int i = 0; i < 2; ++i) {
        std::fill(ap_l_[i].begin(), ap_l_[i].end(), 0.0f);
        std::fill(ap_r_[i].begin(), ap_r_[i].end(), 0.0f);
        ap_pos_[i] = 0;
    }
}
std::vector<DSPParam> Reverb::params() {
    return {
        { "Room",     [this](){ return room_.load(); },
                      [this](float v){ room_.store(v); },
                      0.0f, 1.0f, false, "" },
        { "Damping",  [this](){ return damping_.load(); },
                      [this](float v){ damping_.store(v); },
                      0.0f, 1.0f, false, "" },
        { "Mix",      [this](){ return mix_.load(); },
                      [this](float v){ mix_.store(v); },
                      0.0f, 1.0f, false, "" }
    };
}




SoftClip::SoftClip() {}
void SoftClip::process(DSPAudioBuffer& buf) {
    float drive = std::max(0.1f, drive_.load());
    float mix   = mix_.load();
    for (int f = 0; f < buf.frames; ++f) {
        float L = buf.data[f * 2]     * (1.0f / 32768.0f);
        float R = buf.data[f * 2 + 1] * (1.0f / 32768.0f);
        float dL = std::tanh(L * drive);
        float dR = std::tanh(R * drive);
        float outL = L * (1.0f - mix) + dL * mix;
        float outR = R * (1.0f - mix) + dR * mix;
        buf.data[f * 2]     = (Sint16)(std::clamp(outL, -1.0f, 1.0f) * 32767.0f);
        buf.data[f * 2 + 1] = (Sint16)(std::clamp(outR, -1.0f, 1.0f) * 32767.0f);
    }
}
std::vector<DSPParam> SoftClip::params() {
    return {
        { "Drive", [this](){ return drive_.load(); },
                   [this](float v){ drive_.store(v); },
                   0.1f, 8.0f, false, " x" },
        { "Mix",   [this](){ return mix_.load(); },
                   [this](float v){ mix_.store(v); },
                   0.0f, 1.0f, false, "" }
    };
}




BitCrusher::BitCrusher() {}
void BitCrusher::process(DSPAudioBuffer& buf) {
    float bits = std::max(2.0f, bits_.load());
    int ds = std::max(1, (int)downsample_.load());
    float levels = std::pow(2.0f, bits - 1.0f);
    for (int f = 0; f < buf.frames; ++f) {
        float L, R;
        if (hold_counter_ == 0) {
            float inL = buf.data[f * 2]     * (1.0f / 32768.0f);
            float inR = buf.data[f * 2 + 1] * (1.0f / 32768.0f);

            hold_l_ = std::round(inL * levels) / levels;
            hold_r_ = std::round(inR * levels) / levels;
        }
        L = hold_l_;
        R = hold_r_;
        hold_counter_ = (hold_counter_ + 1) % ds;
        buf.data[f * 2]     = (Sint16)(std::clamp(L, -1.0f, 1.0f) * 32767.0f);
        buf.data[f * 2 + 1] = (Sint16)(std::clamp(R, -1.0f, 1.0f) * 32767.0f);
    }
}
void BitCrusher::reset() { hold_counter_ = 0; hold_l_ = hold_r_ = 0.0f; }
std::vector<DSPParam> BitCrusher::params() {
    return {
        { "Bits",       [this](){ return bits_.load(); },
                        [this](float v){ bits_.store(v); },
                        2.0f, 16.0f, true, " bit" },
        { "Downsample", [this](){ return downsample_.load(); },
                        [this](float v){ downsample_.store(v); },
                        1.0f, 32.0f, true, " x" }
    };
}




DSPEngine::DSPEngine() {}
DSPEngine::~DSPEngine() { shutdown(); }

bool DSPEngine::init(int sample_rate) {
    sample_rate_ = sample_rate;
    if (!Mix_RegisterEffect(MIX_CHANNEL_POST, effect_callback, nullptr, this)) {
        std::cerr << "[DSP] Mix_RegisterEffect failed: " << Mix_GetError() << "\n";
        return false;
    }
    std::cerr << "[DSP] initialized at " << sample_rate << " Hz\n";
    return true;
}
void DSPEngine::shutdown() {
    Mix_UnregisterAllEffects(MIX_CHANNEL_POST);
    std::lock_guard<std::mutex> lk(chain_mutex_);
    chain_.clear();
}
void DSPEngine::add_processor(std::shared_ptr<DSPProcessor> proc) {
    if (!proc) return;
    std::lock_guard<std::mutex> lk(chain_mutex_);
    chain_.push_back(std::move(proc));
}
void DSPEngine::remove_processor(size_t index) {
    std::lock_guard<std::mutex> lk(chain_mutex_);
    if (index < chain_.size()) chain_.erase(chain_.begin() + index);
}
void DSPEngine::move_processor(size_t from, size_t to) {
    std::lock_guard<std::mutex> lk(chain_mutex_);
    if (from >= chain_.size() || to >= chain_.size()) return;
    auto p = chain_[from];
    chain_.erase(chain_.begin() + from);
    chain_.insert(chain_.begin() + to, p);
}
void DSPEngine::clear_chain() {
    std::lock_guard<std::mutex> lk(chain_mutex_);
    chain_.clear();
}
std::vector<std::shared_ptr<DSPProcessor>> DSPEngine::chain_snapshot() {
    std::lock_guard<std::mutex> lk(chain_mutex_);
    return chain_;
}
void DSPEngine::spectrum(float* out, int bands) const {
    const int N = 1024;
    float win[N];
    int end = ring_pos_.load(std::memory_order_relaxed);
    for (int i = 0; i < N; ++i) {
        float hann = 0.5f - 0.5f * std::cos(2.0f * (float)M_PI * i / (N - 1));
        win[i] = ring_[(end - N + i + kRing * 2) % kRing] * hann;
    }
    const float sr = (float)std::max(8000, sample_rate_);
    for (int b = 0; b < bands; ++b) {
        float t = bands > 1 ? b / (float)(bands - 1) : 0.0f;
        float f = 40.0f * std::pow(14000.0f / 40.0f, t);
        float w = 2.0f * (float)M_PI * f / sr;
        float coeff = 2.0f * std::cos(w), s1 = 0, s2 = 0;
        for (int i = 0; i < N; ++i) { float s = win[i] + coeff * s1 - s2; s2 = s1; s1 = s; }
        float p = s1 * s1 + s2 * s2 - coeff * s1 * s2;
        float mag = std::sqrt(std::max(0.0f, p)) / (N * 0.25f);
        // gentle tilt so highs are visible next to loud bass
        float v = std::sqrt(mag) * (0.9f + 1.6f * t);
        out[b] = std::clamp(v, 0.0f, 1.0f);
    }
}

void DSPEngine::effect_callback(int, void* stream, int len, void* udata) {
    DSPEngine* self = static_cast<DSPEngine*>(udata);
    if (!self || !stream) return;
    DSPAudioBuffer buf;
    buf.data        = static_cast<Sint16*>(stream);
    buf.frames      = len / (int)(sizeof(Sint16) * 2);
    buf.channels    = 2;
    buf.sample_rate = self->sample_rate_;
    float sum = 0.0f;
    float bass_sum = 0.0f;
    int samples = buf.frames * 2;
    float bass_alpha = 1.0f - std::exp(
        -2.0f * (float)M_PI * 180.0f / std::max(1, buf.sample_rate));
    for (int frame = 0; frame < buf.frames; ++frame) {
        float left = buf.data[frame * 2] * (1.0f / 32768.0f);
        float right = buf.data[frame * 2 + 1] * (1.0f / 32768.0f);
        sum += left * left + right * right;
        self->bass_filter_l_ += bass_alpha * (left - self->bass_filter_l_);
        self->bass_filter_r_ += bass_alpha * (right - self->bass_filter_r_);
        bass_sum += self->bass_filter_l_ * self->bass_filter_l_ +
                    self->bass_filter_r_ * self->bass_filter_r_;
    }
    float mid_sum = 0.0f, treble_sum = 0.0f;
    float lp2_alpha = 1.0f - std::exp(
        -2.0f * (float)M_PI * 2500.0f / std::max(1, buf.sample_rate));
    for (int frame = 0; frame < buf.frames; ++frame) {
        float m = (buf.data[frame * 2] + buf.data[frame * 2 + 1]) * (0.5f / 32768.0f);
        self->bass_mono_filter_ += bass_alpha * (m - self->bass_mono_filter_);
        self->mid_filter_ += lp2_alpha * (m - self->mid_filter_);
        {
            int wp = self->ring_pos_.load(std::memory_order_relaxed);
            self->ring_[wp] = m;
            self->ring_pos_.store((wp + 1) % kRing, std::memory_order_relaxed);
        }
        float mid = self->mid_filter_ - self->bass_mono_filter_;
        float hi = m - self->mid_filter_;
        mid_sum += mid * mid;
        treble_sum += hi * hi;
    }
    float mid_rms = buf.frames > 0 ? std::sqrt(mid_sum / buf.frames) : 0.0f;
    float tre_rms = buf.frames > 0 ? std::sqrt(treble_sum / buf.frames) : 0.0f;
    self->mid_level_.store(std::max(mid_rms, self->mid_level_.load() * 0.82f));
    self->treble_level_.store(std::max(tre_rms, self->treble_level_.load() * 0.82f));
    float rms = samples > 0 ? std::sqrt(sum / samples) : 0.0f;
    float bass_rms = samples > 0 ? std::sqrt(bass_sum / samples) : 0.0f;
    float prior = self->output_level_.load();
    self->output_level_.store(std::max(rms, prior * 0.82f));
    float prior_bass = self->bass_level_.load();
    self->bass_level_.store(std::max(bass_rms, prior_bass * 0.82f));
    if (self->bypassed_.load()) return;
    std::lock_guard<std::mutex> lk(self->chain_mutex_);
    for (auto& p : self->chain_) {
        if (!p || !p->active()) continue;
        std::lock_guard<std::mutex> process_lk(p->process_mutex_);
        p->process(buf);
    }
}

float DSPEngine::preamp() const {
    std::lock_guard<std::mutex> lk(const_cast<std::mutex&>(chain_mutex_));
    for (auto& p : chain_) if (auto* eq = dynamic_cast<EQ31*>(p.get())) return eq->preamp();
    return 0.0f;
}
void DSPEngine::set_preamp(float db) {
    std::lock_guard<std::mutex> lk(chain_mutex_);
    for (auto& p : chain_) if (auto* eq = dynamic_cast<EQ31*>(p.get())) { eq->set_preamp(db); return; }
}
bool DSPEngine::limiter_enabled() const {
    std::lock_guard<std::mutex> lk(const_cast<std::mutex&>(chain_mutex_));
    for (auto& p : chain_) if (auto* lim = dynamic_cast<AdvancedLimiter*>(p.get())) return lim->active();
    return false;
}
void DSPEngine::set_limiter_enabled(bool on) {
    std::lock_guard<std::mutex> lk(chain_mutex_);
    for (auto& p : chain_) if (auto* lim = dynamic_cast<AdvancedLimiter*>(p.get())) { lim->set_active(on); return; }
}
float DSPEngine::bass_boost() const { return 0.0f; }
void  DSPEngine::set_bass_boost(float) {}
float DSPEngine::stereo_width() const { return 1.0f; }
void  DSPEngine::set_stereo_width(float) {}




namespace {
std::string fx_trim(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n");
    size_t b = s.find_last_not_of(" \t\r\n");
    if (a == std::string::npos) return "";
    return s.substr(a, b - a + 1);
}
std::string fx_lower(const std::string& s) {
    std::string o = s;
    std::transform(o.begin(), o.end(), o.begin(),
                   [](unsigned char c){ return (char)std::tolower(c); });
    return o;
}
float fx_parse_float(const std::string& s, float def = 0.0f) {
    std::string t = s;
    std::replace(t.begin(), t.end(), ',', '.');
    try { return std::stof(t); } catch (...) { return def; }
}
int fx_parse_int(const std::string& s, int def = 0) {
    try { return std::stoi(s); } catch (...) { return def; }
}
}

FxSoundPreset parse_fxsound_fac(const std::string& path) {
    FxSoundPreset p;
    std::ifstream f(path);
    if (!f) { std::cerr << "[FxSound] cannot open: " << path << "\n"; return p; }

    std::string line;
    bool in_band = false, have_freq = false, effect_on = true, saw_on_off = false;
    float current_freq = 0.0f;

    while (std::getline(f, line)) {
        std::string t = fx_trim(line);
        if (t.empty()) continue;
        std::string tlow = fx_lower(t);

        if (tlow.rfind("band", 0) == 0 && tlow.size() > 4 &&
            (tlow[4] == ' ' || std::isdigit((unsigned char)tlow[4]))) {
            in_band = true; have_freq = false; current_freq = 0.0f;
            continue;
        }

        auto colon = t.find(':');
        if (colon == std::string::npos) continue;

        std::string val  = fx_trim(t.substr(0, colon));
        std::string desc = fx_trim(t.substr(colon + 1));
        std::string dlow = fx_lower(desc);

        if (in_band) {
            bool is_cf = (dlow == "cf" || dlow.rfind("cf", 0) == 0 ||
                          dlow.find("freq") != std::string::npos ||
                          dlow.find("center") != std::string::npos);
            if (is_cf) {
                current_freq = fx_parse_float(val, 0.0f);
                have_freq = (current_freq > 0.0f);
                continue;
            }
            bool is_gain = (dlow == "boost/cut" || dlow == "gain" ||
                            dlow.find("boost") != std::string::npos ||
                            dlow.find("cut") != std::string::npos);
            if (is_gain) {
                if (have_freq) {
                    p.eq_band_freqs.push_back(current_freq);
                    p.eq_band_gains.push_back(fx_parse_float(val));
                    have_freq = false;
                }
                continue;
            }
            continue;
        }

        if (dlow == "version") { p.version = fx_parse_int(val, 0); continue; }
        if (dlow.find("preset") != std::string::npos &&
            dlow.find("name")   != std::string::npos) { p.name = val; continue; }
        if (dlow.find("on/off") != std::string::npos ||
            dlow == "enabled") {
            effect_on = (fx_parse_int(val, 1) != 0);
            saw_on_off = true;
            continue;
        }
    }

    if (p.name.empty()) {
        std::string base = path;
        auto slash = base.find_last_of("/\\");
        if (slash != std::string::npos) base = base.substr(slash + 1);
        auto dot = base.find_last_of('.');
        if (dot != std::string::npos) base = base.substr(0, dot);
        p.name = base;
    }
    if (saw_on_off && !effect_on)
        for (auto& g : p.eq_band_gains) g = 0.0f;

    p.valid = !p.eq_band_gains.empty() || p.version > 0;
    if (p.valid)
        std::cerr << "[FxSound] parsed '" << p.name << "': "
                  << p.eq_band_gains.size() << " bands, version " << p.version << "\n";
    return p;
}

int DSPEngine::load_fxsound_preset(const FxSoundPreset& p) {
    if (!p.valid) return 0;
    int mapped = 0;
    EQ31* eq = nullptr;
    {
        std::lock_guard<std::mutex> lk(chain_mutex_);
        for (auto& proc : chain_)
            if (auto* e = dynamic_cast<EQ31*>(proc.get())) { eq = e; break; }
    }
    if (eq && !p.eq_band_gains.empty() && !p.eq_band_freqs.empty()) {
        const int N = EQ31::NUM_BANDS, F = (int)p.eq_band_freqs.size();
        if ((int)p.eq_band_gains.size() == N && F == N) {
            for (int i = 0; i < N; ++i) {
                eq->set_gain(i, std::clamp(p.eq_band_gains[i], -12.0f, 12.0f));
                ++mapped;
            }
        } else {
            for (int t = 0; t < N; ++t) {
                float f = EQ31::BAND_FREQS[t];
                int lo = 0, hi = F - 1;
                for (int s = 0; s < F; ++s) {
                    if (p.eq_band_freqs[s] <= f) lo = s;
                    if (p.eq_band_freqs[s] >= f) { hi = s; break; }
                }
                float g;
                if (lo == hi || f <= p.eq_band_freqs.front()) g = p.eq_band_gains[lo];
                else if (f >= p.eq_band_freqs.back()) g = p.eq_band_gains[F - 1];
                else {
                    float f0 = p.eq_band_freqs[lo], f1 = p.eq_band_freqs[hi];
                    float a = (f1 > f0) ? (f - f0) / (f1 - f0) : 0.0f;
                    g = p.eq_band_gains[lo] * (1.0f - a) + p.eq_band_gains[hi] * a;
                }
                eq->set_gain(t, std::clamp(g, -12.0f, 12.0f));
                ++mapped;
            }
        }
    }
    if (std::fabs(p.master_gain_db) > 0.01f) {
        std::lock_guard<std::mutex> lk(chain_mutex_);
        for (auto& proc : chain_) {
            if (auto* rg = dynamic_cast<ReplayGainProcessor*>(proc.get())) {
                rg->set_preamp(std::clamp(p.master_gain_db, -12.0f, 12.0f));
                ++mapped;
                break;
            }
        }
    }
    return mapped;
}

void DSPEngine::reset_to_flat() {
    std::lock_guard<std::mutex> lk(chain_mutex_);
    for (auto& p : chain_) {
        if (auto* eq = dynamic_cast<EQ31*>(p.get())) {
            for (int i = 0; i < EQ31::NUM_BANDS; ++i) eq->set_gain(i, 0.0f);
            eq->set_preamp(0.0f);
        } else if (auto* rg = dynamic_cast<ReplayGainProcessor*>(p.get())) {
            rg->set_track_gain(0.0f); rg->set_album_gain(0.0f); rg->set_preamp(0.0f);
        }
        p->reset();
    }
}