// Ported to C++ and modified from js/audio/Bfxr_DSP.js of bfxr2, which has modified code of SfxrSynth,
// Copyright 2010 Thomas Vian, licensed under the Apache License, Version 2.0 (src/erhe/bfxr/LICENSE).

#include "erhe_bfxr/synths/bfxr.hpp"

#include "erhe_bfxr/akwf.hpp"
#include "erhe_bfxr/js_math.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <utility>

namespace erhe::bfxr {

namespace {

// js/synths/Bfxr.js

class Randomization_power
{
public:
    std::string_view name;
    double           power;
};

constexpr std::array<Randomization_power, 18> c_randomization_power{{
    {"attackTime",             4.0},
    {"sustainTime",            2.0},
    {"sustainPunch",           2.0},
    {"overtones",              3.0},
    {"overtoneFalloff",        2.0},
    {"vibratoDepth",           3.0},
    {"dutySweep",              3.0},
    {"flangerOffset",          3.0},
    {"flangerSweep",           3.0},
    {"lpFilterCutoff",         3.0},
    {"lpFilterSweep",          3.0},
    {"hpFilterCutoff",         5.0},
    {"hpFilterSweep",          5.0},
    {"bitCrush",               4.0},
    {"bitCrushSweep",          5.0},
    {"slide",                  4.0},
    {"frequency_acceleration", 7.0},
    {"frequency_start",        4.0}
}};

constexpr std::array<double, 11> c_wave_type_weights{1.0, 1.0, 1.0, 1.0, 1.0, 1.0, 1.0, 1.0, 1.0, 1.0, 1.0};

class Wave_type_index
{
public:
    std::string_view name;
    int              index;
};

constexpr std::array<Wave_type_index, 12> c_wave_type_indices{{
    {"Triangle", 4},
    {"Sin",      2},
    {"Square",   0},
    {"Saw",      1},
    {"Breaker",  8},
    {"Tan",      6},
    {"Whistle",  7},
    {"White",    3},
    {"Voice",    11},
    {"Bitnoise", 9},
    {"Rasp",     5},
    {"FMSyn",    10}
}};

// js/audio/Bfxr_DSP.js

constexpr double      c_min_length          = 0.18;
constexpr std::size_t c_lo_res_noise_period = 8;
constexpr double      c_sample_rate         = 44100.0;

[[nodiscard]] auto lerp(const double a, const double b, const double t) -> double
{
    return a + (t * (b - a));
}

// The DSP's own copy of the parameters, under their names; reset() adjusts the envelope times
class Bfxr_params
{
public:
    explicit Bfxr_params(const Params& p)
        : masterVolume                                {p.get_number("masterVolume")}
        , waveType                                    {p.get_number("waveType")}
        , attackTime                                  {p.get_number("attackTime")}
        , sustainTime                                 {p.get_number("sustainTime")}
        , sustainPunch                                {p.get_number("sustainPunch")}
        , decayTime                                   {p.get_number("decayTime")}
        , compressionAmount                           {p.get_number("compressionAmount")}
        , frequency_start                             {p.get_number("frequency_start")}
        , frequency_slide                             {p.get_number("frequency_slide")}
        , frequency_acceleration                      {p.get_number("frequency_acceleration")}
        , min_frequency_relative_to_starting_frequency{p.get_number("min_frequency_relative_to_starting_frequency")}
        , vibratoDepth                                {p.get_number("vibratoDepth")}
        , vibratoSpeed                                {p.get_number("vibratoSpeed")}
        , pitch_jump_repeat_speed                     {p.get_number("pitch_jump_repeat_speed")}
        , pitch_jump_amount                           {p.get_number("pitch_jump_amount")}
        , pitch_jump_onset_percent                    {p.get_number("pitch_jump_onset_percent")}
        , pitch_jump_2_amount                         {p.get_number("pitch_jump_2_amount")}
        , pitch_jump_onset2_percent                   {p.get_number("pitch_jump_onset2_percent")}
        , overtones                                   {p.get_number("overtones")}
        , overtoneFalloff                             {p.get_number("overtoneFalloff")}
        , squareDuty                                  {p.get_number("squareDuty")}
        , dutySweep                                   {p.get_number("dutySweep")}
        , repeatSpeed                                 {p.get_number("repeatSpeed")}
        , flangerOffset                               {p.get_number("flangerOffset")}
        , flangerSweep                                {p.get_number("flangerSweep")}
        , lpFilterCutoff                              {p.get_number("lpFilterCutoff")}
        , lpFilterCutoffSweep                         {p.get_number("lpFilterCutoffSweep")}
        , lpFilterResonance                           {p.get_number("lpFilterResonance")}
        , hpFilterCutoff                              {p.get_number("hpFilterCutoff")}
        , hpFilterCutoffSweep                         {p.get_number("hpFilterCutoffSweep")}
        , bitCrush                                    {p.get_number("bitCrush")}
        , bitCrushSweep                               {p.get_number("bitCrushSweep")}
    {
    }

    double masterVolume;
    double waveType;
    double attackTime;
    double sustainTime;
    double sustainPunch;
    double decayTime;
    double compressionAmount;
    double frequency_start;
    double frequency_slide;
    double frequency_acceleration;
    double min_frequency_relative_to_starting_frequency;
    double vibratoDepth;
    double vibratoSpeed;
    double pitch_jump_repeat_speed;
    double pitch_jump_amount;
    double pitch_jump_onset_percent;
    double pitch_jump_2_amount;
    double pitch_jump_onset2_percent;
    double overtones;
    double overtoneFalloff;
    double squareDuty;
    double dutySweep;
    double repeatSpeed;
    double flangerOffset;
    double flangerSweep;
    double lpFilterCutoff;
    double lpFilterCutoffSweep;
    double lpFilterResonance;
    double hpFilterCutoff;
    double hpFilterCutoffSweep;
    double bitCrush;
    double bitCrushSweep;
};

class Frequency_limits
{
public:
    double min;
    double max;
};

class Bfxr_dsp
{
public:
    Bfxr_dsp(
        const Params&          params,
        const Frequency_limits frequency_start_limits,
        const Frequency_limits min_frequency_limits,
        Random&                math_random
    )
        : m_params                {params}
        , m_frequency_start_limits{frequency_start_limits}
        , m_min_frequency_limits  {min_frequency_limits}
        , m_math_random           {math_random}
    {
        total_reset();
    }

    [[nodiscard]] auto generate_sound() -> std::vector<float>;

private:
    void total_reset  (); // reset(true)
    void partial_reset(); // reset(false), the repeat effect
    void reset_frequency();
    void reset_sweeps   ();
    void clamp_total_length();
    [[nodiscard]] auto oscillator(double tempphase) const -> double;

    Bfxr_params      m_params;
    Frequency_limits m_frequency_start_limits;
    Frequency_limits m_min_frequency_limits;
    Random&          m_math_random;

    double m_frequency_period_samples             {0.0};
    double m_frequency_max_period_samples         {0.0};
    bool   m_pitch_jump_reached                   {false};
    bool   m_pitch_jump_2_reached                 {false};
    double m_master_volume                        {0.0};
    int    m_wave_type                            {0};
    double m_sustain_punch                        {0.0};
    double m_phase                                {0.0};
    double m_min_frequency                        {0.0};
    bool   m_muted                                {false};
    double m_overtones                            {0.0};
    double m_overtone_falloff                     {0.0};
    double m_compression_factor                   {1.0};
    bool   m_filters                              {false};
    double m_vibrato_phase                        {0.0};
    double m_vibrato_speed                        {0.0};
    double m_vibrato_amplitude                    {0.0};
    double m_envelope_volume                      {0.0};
    int    m_envelope_stage                       {0};
    double m_envelope_time                        {0.0};
    double m_envelope_length0                     {0.0};
    double m_envelope_length1                     {0.0};
    double m_envelope_length2                     {0.0};
    double m_attack_length_samples                {0.0};
    double m_envelope_full_length_samples         {0.0};
    double m_bitcrush_freq_sweep                  {0.0};
    double m_bitcrush_phase                       {0.0};
    double m_bitcrush_last                        {0.0};
    double m_bitcrush_freq                        {0.0};
    double m_envelope_over_length0                {0.0};
    double m_envelope_over_length1                {0.0};
    double m_envelope_over_length2                {0.0};
    bool   m_flanger                              {false};
    double m_flanger_delta_offset                 {0.0};
    double m_flanger_offset                       {0.0};
    int    m_flanger_pos                          {0};
    int    m_flanger_int                          {0};
    int    m_one_bit_noise_state                  {0};
    double m_one_bit_noise                        {0.0};
    double m_pitch_jump_repeat_length_samples     {0.0};
    double m_pitch_jump_amount                    {0.0};
    double m_pitch_jump_2_amount                  {0.0};
    double m_pitch_jump_current_timestamp_samples {0.0};
    double m_pitch_jump_timestamp_sample          {0.0};
    double m_pitch_jump_2_timestamp_sample        {0.0};
    double m_slide                                {0.0};
    double m_frequency_acceleration               {0.0};
    double m_square_duty                          {0.0};
    double m_duty_sweep                           {0.0};
    double m_lp_filter_cutoff                     {0.0};
    double m_lp_filter_delta_cutoff               {0.0};
    double m_lp_filter_damping                    {0.0};
    bool   m_lp_filter_on                         {false};
    double m_lp_filter_pos                        {0.0};
    double m_lp_filter_delta_pos                  {0.0};
    double m_hp_filter_pos                        {0.0};
    double m_hp_filter_cutoff                     {0.0};
    double m_hp_filter_delta_cutoff               {0.0};
    double m_param_reset_period_samples           {0.0};
    double m_param_reset_current_timestamp_samples{0.0};
    double m_period_temp                          {0.0};

    std::array<float, 1024> m_flanger_buffer    {};
    std::array<float, 32>   m_noise_buffer      {};
    std::array<float, 32>   m_lo_res_noise_buffer{};
};

void Bfxr_dsp::reset_frequency()
{
    const Bfxr_params& params = m_params;

    m_frequency_period_samples = 100.0 / ((params.frequency_start * params.frequency_start) + 0.001);
    const double minimum_frequency = js::pow(params.min_frequency_relative_to_starting_frequency, 0.4) * params.frequency_start;
    m_frequency_max_period_samples = 100.0 / ((minimum_frequency * minimum_frequency) + 0.001);

    m_pitch_jump_reached   = false;
    m_pitch_jump_2_reached = false;
}

void Bfxr_dsp::partial_reset()
{
    reset_frequency();
    reset_sweeps();
}

void Bfxr_dsp::total_reset()
{
    reset_frequency();

    Bfxr_params& params = m_params;

    m_master_volume = params.masterVolume * params.masterVolume;
    m_wave_type     = js::to_int32(params.waveType);

    if (params.sustainTime < 0.01) {
        params.sustainTime = 0.01;
    }

    clamp_total_length();

    m_sustain_punch      = params.sustainPunch;
    m_phase              = 0.0;
    m_min_frequency      = params.min_frequency_relative_to_starting_frequency;
    m_muted              = false;
    m_overtones          = params.overtones * 10.0;
    m_overtone_falloff   = params.overtoneFalloff;
    m_compression_factor = 1.0 / (1.0 + (4.0 * params.compressionAmount));
    m_filters            = (params.lpFilterCutoff != 1.0) || (params.hpFilterCutoff != 0.0);

    m_vibrato_phase     = 0.0;
    m_vibrato_speed     = params.vibratoSpeed * params.vibratoSpeed * 0.01;
    m_vibrato_amplitude = params.vibratoDepth * 0.5;

    m_envelope_volume              = 0.0;
    m_envelope_stage               = 0;
    m_envelope_time                = 0.0;
    m_envelope_length0             = params.attackTime * params.attackTime * 100000.0;
    m_envelope_length1             = params.sustainTime * params.sustainTime * 100000.0;
    m_envelope_length2             = (params.decayTime * params.decayTime * 100000.0) + 10.0;
    m_attack_length_samples        = m_envelope_length0;
    m_envelope_full_length_samples = m_envelope_length0 + m_envelope_length1 + m_envelope_length2;

    m_bitcrush_freq_sweep = -params.bitCrushSweep / m_envelope_full_length_samples;
    m_bitcrush_phase      = 0.0;
    m_bitcrush_last       = 0.0;

    m_envelope_over_length0 = 1.0 / m_envelope_length0;
    m_envelope_over_length1 = 1.0 / m_envelope_length1;
    m_envelope_over_length2 = 1.0 / m_envelope_length2;

    m_flanger              = (params.flangerOffset != 0.0) || (params.flangerSweep != 0.0);
    m_flanger_delta_offset = params.flangerSweep * params.flangerSweep * params.flangerSweep * 0.2;
    m_flanger_pos          = 0;

    m_one_bit_noise_state = 1 << 14;
    m_one_bit_noise       = 0.0;

    m_flanger_buffer.fill(0.0f);
    for (float& sample : m_noise_buffer) {
        sample = js::fround((m_math_random() * 2.0) - 1.0);
    }
    for (std::size_t i = 0; i < m_lo_res_noise_buffer.size(); ++i) {
        m_lo_res_noise_buffer[i] = ((i % c_lo_res_noise_period) == 0)
            ? js::fround((m_math_random() * 2.0) - 1.0)
            : m_lo_res_noise_buffer[i - 1];
    }

    // 0 is a single jump in the whole sound, 1 repeats 50 times a second; 32 is added for safety
    m_pitch_jump_repeat_length_samples = lerp(m_envelope_full_length_samples, c_sample_rate / 50.0, params.pitch_jump_repeat_speed) + 32.0;

    double pitch_jump_window_size_samples = m_envelope_full_length_samples;
    if (m_pitch_jump_repeat_length_samples > 0.0) {
        pitch_jump_window_size_samples = m_pitch_jump_repeat_length_samples;
    }

    if (params.pitch_jump_amount > 0.0) {
        m_pitch_jump_amount = 1.0 - (params.pitch_jump_amount * params.pitch_jump_amount * 0.9);
    } else {
        m_pitch_jump_amount = 1.0 + (params.pitch_jump_amount * params.pitch_jump_amount * 10.0);
    }
    if (params.pitch_jump_2_amount > 0.0) {
        m_pitch_jump_2_amount = 1.0 - (params.pitch_jump_2_amount * params.pitch_jump_2_amount * 0.9);
    } else {
        m_pitch_jump_2_amount = 1.0 + (params.pitch_jump_2_amount * params.pitch_jump_2_amount * 10.0);
    }

    m_pitch_jump_current_timestamp_samples = 0.0;

    if (params.pitch_jump_onset_percent == 1.0) {
        m_pitch_jump_timestamp_sample = 0.0;
    } else {
        m_pitch_jump_timestamp_sample = (params.pitch_jump_onset_percent * pitch_jump_window_size_samples) + 32.0;
    }
    if (params.pitch_jump_onset2_percent == 1.0) {
        m_pitch_jump_2_timestamp_sample = 0.0;
    } else {
        m_pitch_jump_2_timestamp_sample = (params.pitch_jump_onset2_percent * pitch_jump_window_size_samples) + 32.0;
    }

    if (m_wave_type == 9) { // Bitnoise
        double sf = params.frequency_start;
        double mf = params.min_frequency_relative_to_starting_frequency;

        const double start_frequency_min = m_frequency_start_limits.min;
        const double start_frequency_max = m_frequency_start_limits.max;
        const double start_frequency_mid = (start_frequency_max + start_frequency_min) / 2.0;

        const double min_frequency_min = m_min_frequency_limits.min;
        const double min_frequency_max = m_min_frequency_limits.max;
        const double min_frequency_mid = (min_frequency_max + min_frequency_min) / 2.0;

        const double delta_start = (sf - start_frequency_min) / (start_frequency_max - start_frequency_min);
        const double delta_min   = (mf - min_frequency_min) / (min_frequency_max - min_frequency_min);

        sf = start_frequency_mid + delta_start;
        mf = min_frequency_mid + delta_min;

        m_frequency_period_samples     = 100.0 / ((sf * sf) + 0.001);
        m_frequency_max_period_samples = 100.0 / ((mf * mf) + 0.001);
    }

    reset_sweeps();
}

// The sweep parameters, which the repeat effect resets
void Bfxr_dsp::reset_sweeps()
{
    const Bfxr_params& params = m_params;

    m_slide                  = 1.0 - (params.frequency_slide * params.frequency_slide * params.frequency_slide * 0.01);
    m_frequency_acceleration = -params.frequency_acceleration * params.frequency_acceleration * params.frequency_acceleration * 0.000001;

    m_flanger_offset = params.flangerOffset * params.flangerOffset * 1020.0;
    if (params.flangerOffset < 0.0) {
        m_flanger_offset = -m_flanger_offset;
    }

    m_bitcrush_freq = 1.0 - js::pow(params.bitCrush, 1.0 / 3.0);

    // The JavaScript condition, waveType|0 == 0, is waveType|1 and always holds
    m_square_duty = 0.5 - (params.squareDuty * 0.5);
    m_duty_sweep  = -params.dutySweep * 0.00005;

    m_lp_filter_cutoff       = params.lpFilterCutoff * params.lpFilterCutoff * params.lpFilterCutoff * 0.1;
    m_lp_filter_delta_cutoff = 1.0 + (params.lpFilterCutoffSweep * 0.0001);
    m_lp_filter_damping      = (5.0 / (1.0 + (params.lpFilterResonance * params.lpFilterResonance * 20.0))) * (0.01 + m_lp_filter_cutoff);
    if (m_lp_filter_damping > 0.8) {
        m_lp_filter_damping = 0.8;
    }
    m_lp_filter_damping = 1.0 - m_lp_filter_damping;
    m_lp_filter_on      = params.lpFilterCutoff != 1.0;

    m_lp_filter_pos          = 0.0;
    m_lp_filter_delta_pos    = 0.0;
    m_hp_filter_pos          = 0.0;
    m_hp_filter_cutoff       = params.hpFilterCutoff * params.hpFilterCutoff * 0.1;
    m_hp_filter_delta_cutoff = 1.0 + (params.hpFilterCutoffSweep * 0.0003);

    // 0 does not repeat, 1 repeats 10 times a second
    m_param_reset_period_samples            = lerp(m_envelope_full_length_samples, c_sample_rate / 10.0, params.repeatSpeed);
    m_param_reset_current_timestamp_samples = 0.0;
}

void Bfxr_dsp::clamp_total_length()
{
    Bfxr_params& p          = m_params;
    const double total_time = p.attackTime + p.sustainTime + p.decayTime;
    if (total_time < c_min_length) {
        const double multiplier = c_min_length / total_time;
        p.attackTime  = p.attackTime * multiplier;
        p.sustainTime = p.sustainTime * multiplier;
        p.decayTime   = p.decayTime * multiplier;
    }
}

// The sine approximation, for a phase in 0 - 1
[[nodiscard]] auto fast_sine(const double phase) -> double
{
    const double pos        = (phase > 0.5) ? ((phase - 1.0) * 6.28318531) : (phase * 6.28318531);
    const double tempsample = (pos < 0.0)
        ? ((1.27323954 * pos) + (0.405284735 * pos * pos))
        : ((1.27323954 * pos) - (0.405284735 * pos * pos));
    return (tempsample < 0.0)
        ? ((0.225 * ((tempsample * -tempsample) - tempsample)) + tempsample)
        : ((0.225 * ((tempsample * tempsample) - tempsample)) + tempsample);
}

// The value of one overtone; tempphase is in 0 - period
auto Bfxr_dsp::oscillator(const double tempphase) const -> double
{
    const auto table_sample = [this, tempphase](const Akwf_table& table) -> double {
        const int sample_index = js::to_int32((tempphase * 256.0) / static_cast<double>(js::to_int32(m_period_temp))) % 256;
        return (js::read(table, static_cast<double>(sample_index)) / 32768.0) - 1.0;
    };

    switch (m_wave_type) {
        case 0: { // Square
            return ((tempphase / m_period_temp) < m_square_duty) ? 0.5 : -0.5;
        }
        case 1: { // Saw
            return 1.0 - ((tempphase / m_period_temp) * 2.0);
        }
        case 2: { // Sine
            return fast_sine(tempphase / m_period_temp);
        }
        case 3: { // White noise
            const int index = js::to_int32((tempphase * 32.0) / static_cast<double>(js::to_int32(m_period_temp))) % 32;
            return js::read(m_noise_buffer, static_cast<double>(index));
        }
        case 4: { // Triangle
            return js::abs(1.0 - ((tempphase / m_period_temp) * 2.0)) - 1.0;
        }
        case 5: { // Organ
            return table_sample(akwf_granular_0044);
        }
        case 6: { // Tan, detuned
            return js::tan((js::pi * tempphase) / m_period_temp);
        }
        case 7: { // Whistle: a sine and a quieter one at 20 times the frequency
            double value = 0.75 * fast_sine(tempphase / m_period_temp);
            value += 0.25 * fast_sine(js::mod(tempphase * 20.0, m_period_temp) / m_period_temp);
            return value;
        }
        case 8: { // Breaker
            const double amp = tempphase / m_period_temp;
            return js::abs(1.0 - (amp * amp * 2.0)) - 1.0;
        }
        case 9: { // Bitnoise
            return m_one_bit_noise;
        }
        case 10: { // FM synth
            return table_sample(akwf_fmsynth_0012);
        }
        case 11: { // Voice
            return table_sample(akwf_hvoice_0012);
        }
        default: {
            return 0.0;
        }
    }
}

auto Bfxr_dsp::generate_sound() -> std::vector<float>
{
    const double length = m_envelope_full_length_samples;
    // new Float32Array(length) truncates; it throws for an infinite length
    if (!js::is_finite(length)) {
        return {};
    }
    std::vector<float> buffer(static_cast<std::size_t>(length), 0.0f);

    bool         finished                  = false;
    std::int64_t last_nonzero_sample_index = -1;
    // The length has a fraction, so the last step can be one past the buffer
    for (std::size_t i = 0; static_cast<double>(i) < length; ++i) {
        if (finished) {
            return {}; // the JavaScript returns before it assigns this.buffer
        }

        // Repeats, partially resetting the sound parameters
        if (m_param_reset_period_samples != 0.0) {
            m_param_reset_current_timestamp_samples += 1.0;
            if (m_param_reset_current_timestamp_samples >= m_param_reset_period_samples) {
                m_param_reset_current_timestamp_samples = 0.0;
                partial_reset();
            }
        }

        m_pitch_jump_current_timestamp_samples += 1.0;
        if (m_pitch_jump_current_timestamp_samples >= m_pitch_jump_repeat_length_samples) {
            m_pitch_jump_current_timestamp_samples = 0.0;
            if (m_pitch_jump_reached) {
                m_frequency_period_samples /= m_pitch_jump_amount;
                m_pitch_jump_reached = false;
            }
            if (m_pitch_jump_2_reached) {
                m_frequency_period_samples /= m_pitch_jump_2_amount;
                m_pitch_jump_2_reached = false;
            }
        }

        if (!m_pitch_jump_reached) {
            if (m_pitch_jump_current_timestamp_samples >= m_pitch_jump_timestamp_sample) {
                m_pitch_jump_reached = true;
                m_frequency_period_samples *= m_pitch_jump_amount;
            }
        }

        if (!m_pitch_jump_2_reached) {
            if (m_pitch_jump_current_timestamp_samples >= m_pitch_jump_2_timestamp_sample) {
                m_frequency_period_samples *= m_pitch_jump_2_amount;
                m_pitch_jump_2_reached = true;
            }
        }

        // Acceleration and slide
        m_slide += m_frequency_acceleration;
        m_frequency_period_samples *= m_slide;

        // A frequency that gets too low stops the sound when a minimum was set
        if (m_frequency_period_samples > m_frequency_max_period_samples) {
            m_frequency_period_samples = m_frequency_max_period_samples;
            if (m_min_frequency > 0.0) {
                m_muted = true;
            }
        }

        m_period_temp = m_frequency_period_samples;

        if (m_vibrato_amplitude > 0.0) {
            m_vibrato_phase += m_vibrato_speed;
            m_period_temp = m_frequency_period_samples * (1.0 + (js::sin(m_vibrato_phase) * m_vibrato_amplitude));
        }

        m_period_temp = static_cast<double>(js::to_int32(m_period_temp));
        if (m_period_temp < 8.0) {
            m_period_temp = 8.0;
        }

        if (m_wave_type == 0) {
            m_square_duty += m_duty_sweep;
            if (m_square_duty < 0.0) {
                m_square_duty = 0.001;
            } else if (m_square_duty > 0.5) {
                m_square_duty = 0.5;
            }
        }

        // Stages of the volume envelope
        m_envelope_time += 1.0;
        if (m_envelope_time > m_attack_length_samples) {
            m_envelope_time = 0.0;
            switch (++m_envelope_stage) {
                case 1: m_attack_length_samples = m_envelope_length1; break;
                case 2: m_attack_length_samples = m_envelope_length2; break;
                default: break;
            }
        }

        switch (m_envelope_stage) {
            case 0: {
                m_envelope_volume = m_envelope_time * m_envelope_over_length0;
                break;
            }
            case 1: {
                m_envelope_volume = 1.0 + ((1.0 - (m_envelope_time * m_envelope_over_length1)) * 2.0 * m_sustain_punch);
                break;
            }
            case 2: {
                m_envelope_volume = 1.0 - (m_envelope_time * m_envelope_over_length2);
                break;
            }
            case 3: {
                m_envelope_volume = 0.0;
                finished          = true;
                break;
            }
            default: break;
        }

        if (m_flanger) {
            m_flanger_offset += m_flanger_delta_offset;
            m_flanger_int = js::to_int32(m_flanger_offset);
            if (m_flanger_int < 0) {
                m_flanger_int = static_cast<int>(0u - static_cast<std::uint32_t>(m_flanger_int));
            } else if (m_flanger_int > 1023) {
                m_flanger_int = 1023;
            }
        }

        if (m_filters && (m_hp_filter_delta_cutoff != 0.0)) {
            m_hp_filter_cutoff *= m_hp_filter_delta_cutoff;
            if (m_hp_filter_cutoff < 0.00001) {
                m_hp_filter_cutoff = 0.00001;
            } else if (m_hp_filter_cutoff > 0.1) {
                m_hp_filter_cutoff = 0.1;
            }
        }

        double super_sample = 0.0;
        for (int j = 0; j < 8; ++j) {
            // Cycles through the period
            m_phase += 1.0;
            if (m_phase >= m_period_temp) {
                m_phase = m_phase - m_period_temp;

                // New random noise for this period
                switch (m_wave_type) {
                    case 3: { // White noise
                        for (float& noise : m_noise_buffer) {
                            noise = js::fround((m_math_random() * 2.0) - 1.0);
                        }
                        break;
                    }
                    case 6: { // Tan
                        for (std::size_t n = 0; n < m_lo_res_noise_buffer.size(); ++n) {
                            m_lo_res_noise_buffer[n] = ((n % c_lo_res_noise_period) == 0)
                                ? js::fround((m_math_random() * 2.0) - 1.0)
                                : m_lo_res_noise_buffer[n - 1];
                        }
                        break;
                    }
                    case 9: { // Bitnoise: SN76489 periodic "white" noise, as in the BBC Micro
                        const int feed_bit = ((m_one_bit_noise_state >> 1) & 1) ^ (m_one_bit_noise_state & 1);
                        m_one_bit_noise_state = (m_one_bit_noise_state >> 1) | (feed_bit << 14);
                        m_one_bit_noise       = static_cast<double>(~m_one_bit_noise_state & 1) - 0.5;
                        break;
                    }
                    default: break;
                }
            }

            double sample            = 0.0;
            double overtone_strength = 1.0;
            for (int k = 0; static_cast<double>(k) <= m_overtones; ++k) {
                const double tempphase = js::mod(m_phase * static_cast<double>(k + 1), m_period_temp);
                sample += overtone_strength * oscillator(tempphase);
                overtone_strength *= (1.0 - m_overtone_falloff);
            }

            // Low and high pass filters
            if (m_filters) {
                const double lp_filter_old_pos = m_lp_filter_pos;
                m_lp_filter_cutoff *= m_lp_filter_delta_cutoff;
                if (m_lp_filter_cutoff < 0.0) {
                    m_lp_filter_cutoff = 0.0;
                } else if (m_lp_filter_cutoff > 0.1) {
                    m_lp_filter_cutoff = 0.1;
                }

                if (m_lp_filter_on) {
                    m_lp_filter_delta_pos += (sample - m_lp_filter_pos) * m_lp_filter_cutoff;
                    m_lp_filter_delta_pos *= m_lp_filter_damping;
                } else {
                    m_lp_filter_pos       = sample;
                    m_lp_filter_delta_pos = 0.0;
                }

                m_lp_filter_pos += m_lp_filter_delta_pos;

                m_hp_filter_pos += m_lp_filter_pos - lp_filter_old_pos;
                m_hp_filter_pos *= 1.0 - m_hp_filter_cutoff;
                sample = m_hp_filter_pos;
            }

            // Flanger
            if (m_flanger) {
                m_flanger_buffer[static_cast<std::size_t>(m_flanger_pos & 1023)] = js::fround(sample);
                sample += static_cast<double>(m_flanger_buffer[static_cast<std::size_t>((m_flanger_pos - m_flanger_int + 1024) & 1023)]);
                m_flanger_pos = (m_flanger_pos + 1) & 1023;
            }

            super_sample += sample;
        }

        // Clipping if too loud
        if (super_sample > 8.0) {
            super_sample = 8.0;
        } else if (super_sample < -8.0) {
            super_sample = -8.0;
        }

        // Bit crush
        m_bitcrush_phase += m_bitcrush_freq;
        if (m_bitcrush_phase > 1.0) {
            m_bitcrush_phase = 0.0;
            m_bitcrush_last  = super_sample;
        }
        const double multiplier = lerp(1.0, 50.0 * m_bitcrush_freq, js::sqrt(m_bitcrush_freq));
        m_bitcrush_freq = js::max(js::min(m_bitcrush_freq + (multiplier * m_bitcrush_freq_sweep), 1.0), 0.00001);
        super_sample    = m_bitcrush_last;

        // Averages the super samples and applies the volumes
        super_sample = m_master_volume * m_envelope_volume * super_sample * 0.125;

        // Compressor
        if (super_sample > 0.0) {
            super_sample = js::pow(super_sample, m_compression_factor);
        } else {
            super_sample = -js::pow(-super_sample, m_compression_factor);
        }

        if (m_muted) {
            // buffer.slice(0, i)
            if (i < buffer.size()) {
                buffer.resize(i);
            }
            break;
        }

        if (js::abs(super_sample) > 0.2e-2) {
            last_nonzero_sample_index = static_cast<std::int64_t>(i);
        }
        js::write(buffer, static_cast<double>(i), js::clamp(super_sample, -1.0, 1.0));
    }

    if (last_nonzero_sample_index < (static_cast<std::int64_t>(buffer.size()) - 1)) {
        // At least 11 samples, as far as the buffer has them
        last_nonzero_sample_index = (last_nonzero_sample_index > 10) ? last_nonzero_sample_index : 10;
        const std::size_t end = static_cast<std::size_t>(last_nonzero_sample_index + 1);
        if (end < buffer.size()) {
            buffer.resize(end);
        }
    }
    return buffer;
}

} // anonymous namespace

// js/synths/Bfxr.js

Bfxr::Bfxr()
    : Synth{"Bfxr"}
{
    add_generator("generate_sin",         [this](Random&)             { generate_sin(); });
    add_generator("generate_laser_shoot", [this](Random& math_random) { generate_laser_shoot(math_random); });
    add_generator("generate_explosion",   [this](Random& math_random) { generate_explosion(math_random); });
    add_generator("generate_powerup",     [this](Random& math_random) { generate_powerup(math_random); });
    add_generator("generate_hit_hurt",    [this](Random& math_random) { generate_hit_hurt(math_random); });
    add_generator("generate_jump",        [this](Random& math_random) { generate_jump(math_random); });
    add_generator("generate_blip_select", [this](Random& math_random) { generate_blip_select(math_random); });
}

void Bfxr::generate_sin()
{
    reset_params(Locks::respect);
    set_param("waveType", 1, Locks::respect);
}

void Bfxr::generate_laser_shoot(Random& math_random)
{
    reset_params(Locks::respect);
    set_param("waveType", js::to_int32(math_random() * 3.0), Locks::respect);
    if ((get_number("waveType") == 2.0) && (math_random() < 0.5)) {
        set_param("waveType", js::to_int32(math_random() * 2.0), Locks::respect);
    }

    if (math_random() < 0.33) {
        set_param("frequency_start", 0.1 + (math_random() * 0.5), Locks::respect);
        set_param("min_frequency_relative_to_starting_frequency", math_random() * 0.1, Locks::respect);
        set_param("frequency_slide", -0.35 - (math_random() * 0.3), Locks::respect);
    } else {
        set_param("frequency_start", 0.5 + (math_random() * 0.5), Locks::respect);
        const double start = get_number("frequency_start");
        set_param("min_frequency_relative_to_starting_frequency", start - 0.2 - (math_random() * 0.6), Locks::respect);

        if (get_number("min_frequency_relative_to_starting_frequency") < 0.2) {
            set_param("min_frequency_relative_to_starting_frequency", 0.2, Locks::respect);
        }

        set_param("frequency_slide", -0.15 - (math_random() * 0.2), Locks::respect);
    }

    // Below a start frequency of 0.15 there is no cutoff
    if (get_number("frequency_start") < 0.15) {
        set_param("min_frequency_relative_to_starting_frequency", 0, Locks::respect);
        set_param("frequency_slide", -0.1 - (math_random() * 0.1), Locks::respect);
    }

    if (math_random() < 0.5) {
        set_param("squareDuty", math_random() * 0.5, Locks::respect);
        set_param("dutySweep", math_random() * 0.2, Locks::respect);
    } else {
        set_param("squareDuty", 0.4 + (math_random() * 0.5), Locks::respect);
        set_param("dutySweep", -math_random() * 0.7, Locks::respect);
    }

    set_param("sustainTime", 0.1 + (math_random() * 0.2), Locks::respect);
    set_param("decayTime", math_random() * 0.4, Locks::respect);
    if (math_random() < 0.5) {
        set_param("sustainPunch", math_random() * 0.3, Locks::respect);
    }

    if (math_random() < 0.33) {
        set_param("flangerOffset", math_random() * 0.2, Locks::respect);
        set_param("flangerSweep", -math_random() * 0.2, Locks::respect);
    }

    if (math_random() < 0.5) {
        set_param("hpFilterCutoff", math_random() * 0.3, Locks::respect);
    }
}

void Bfxr::generate_explosion(Random& math_random)
{
    reset_params(Locks::respect);
    if (math_random() < 0.5) {
        set_param("waveType", 3, Locks::respect);
    } else {
        set_param("waveType", 9, Locks::respect);
    }

    if (math_random() < 0.5) {
        set_param("frequency_start", 0.1 + (math_random() * 0.4), Locks::respect);
        set_param("frequency_slide", -0.1 + (math_random() * 0.4), Locks::respect);
    } else {
        set_param("frequency_start", 0.2 + (math_random() * 0.7), Locks::respect);
        set_param("frequency_slide", -0.2 - (math_random() * 0.2), Locks::respect);
    }

    set_param("frequency_start", get_number("frequency_start") * get_number("frequency_start"), Locks::respect);

    if (math_random() < 0.2) {
        set_param("frequency_slide", 0.0, Locks::respect);
    }
    if (math_random() < 0.33) {
        set_param("repeatSpeed", 0.3 + (math_random() * 0.5), Locks::respect);
    }

    set_param("sustainTime", 0.1 + (math_random() * 0.3), Locks::respect);
    set_param("decayTime", math_random() * 0.5, Locks::respect);
    set_param("sustainPunch", 0.2 + (math_random() * 0.6), Locks::respect);

    if (math_random() < 0.5) {
        set_param("flangerOffset", -0.3 + (math_random() * 0.9), Locks::respect);
        set_param("flangerSweep", -math_random() * 0.3, Locks::respect);
    }

    if (math_random() < 0.33) {
        set_param("pitch_jump_onset_percent", 0.6 + (math_random() * 0.3), Locks::respect);
        set_param("pitch_jump_amount", 0.8 - (math_random() * 1.6), Locks::respect);
    }
}

void Bfxr::generate_powerup(Random& math_random)
{
    reset_params(Locks::respect);

    if (math_random() < 0.5) {
        set_param("waveType", 1, Locks::respect);
    } else {
        set_param("squareDuty", math_random() * 0.6, Locks::respect);
    }

    if (math_random() < 0.5) {
        set_param("frequency_start", 0.2 + (math_random() * 0.3), Locks::respect);
        set_param("frequency_slide", 0.1 + (math_random() * 0.4), Locks::respect);
        set_param("repeatSpeed", 0.4 + (math_random() * 0.4), Locks::respect);
    } else {
        set_param("frequency_start", 0.2 + (math_random() * 0.3), Locks::respect);
        set_param("frequency_slide", 0.05 + (math_random() * 0.2), Locks::respect);

        if (math_random() < 0.5) {
            set_param("vibratoDepth", math_random() * 0.7, Locks::respect);
            set_param("vibratoSpeed", math_random() * 0.6, Locks::respect);
        }
    }

    set_param("sustainTime", math_random() * 0.4, Locks::respect);
    set_param("decayTime", 0.1 + (math_random() * 0.4), Locks::respect);
}

void Bfxr::generate_hit_hurt(Random& math_random)
{
    reset_params(Locks::respect);
    set_param("waveType", select_random_wave_type({"White", "Bitnoise", "Saw", "Square", "Voice"}, math_random), Locks::respect);
    if (get_number("waveType") == 0.0) {
        set_param("squareDuty", math_random() * 0.6, Locks::ignore);
    }

    set_param("frequency_start", 0.2 + (math_random() * 0.6), Locks::respect);
    set_param("frequency_slide", -0.3 - (math_random() * 0.4), Locks::respect);

    set_param("sustainTime", math_random() * 0.1, Locks::respect);
    set_param("decayTime", 0.1 + (math_random() * 0.2), Locks::respect);

    if (math_random() < 0.5) {
        set_param("hpFilterCutoff", math_random() * 0.3, Locks::respect);
    }
}

void Bfxr::generate_jump(Random& math_random)
{
    reset_params(Locks::respect);

    set_param("waveType", select_random_wave_type({"Square", "Saw", "FMSyn"}, math_random), Locks::respect);
    set_param("squareDuty", math_random() * 0.6, Locks::respect);
    set_param("frequency_start", 0.3 + (math_random() * 0.3), Locks::respect);
    set_param("frequency_slide", 0.1 + (math_random() * 0.2), Locks::respect);

    set_param("sustainTime", 0.1 + (math_random() * 0.3), Locks::respect);
    set_param("decayTime", 0.1 + (math_random() * 0.2), Locks::respect);

    if (math_random() < 0.5) {
        set_param("hpFilterCutoff", math_random() * 0.3, Locks::respect);
    }
    if (math_random() < 0.5) {
        set_param("lpFilterCutoff", 1.0 - (math_random() * 0.6), Locks::respect);
    }
}

void Bfxr::generate_blip_select(Random& math_random)
{
    reset_params(Locks::respect);
    set_param("waveType", select_random_wave_type({"Square", "Saw", "FMSyn", "Whistle"}, math_random), Locks::respect);
    if (get_number("waveType") == 0.0) {
        set_param("squareDuty", math_random() * 0.6, Locks::respect);
    }

    set_param("frequency_start", 0.2 + (math_random() * 0.4), Locks::respect);

    set_param("sustainTime", 0.1 + (math_random() * 0.1), Locks::respect);
    set_param("decayTime", math_random() * 0.2, Locks::respect);
    set_param("hpFilterCutoff", 0.1, Locks::respect);
}

auto Bfxr::select_random_wave_type(const std::initializer_list<std::string_view> names, Random& math_random) -> int
{
    const std::size_t      pick = static_cast<std::size_t>(js::floor(math_random() * static_cast<double>(names.size())));
    const std::string_view name = names.begin()[pick];
    for (const Wave_type_index& entry : c_wave_type_indices) {
        if (entry.name == name) {
            return entry.index;
        }
    }
    return 0;
}

auto Bfxr::generate_random_centered_around_x(const double min, const double max, const double centre, Random& math_random) -> double
{
    // Above or below the centre, more often near it
    if (math_random() < 0.5) {
        const double r = js::pow(math_random(), 2.0);
        return centre + (r * (max - centre));
    } else {
        const double r = js::pow(math_random(), 2.0);
        return centre - (r * (centre - min));
    }
}

void Bfxr::randomize_params(Random& math_random)
{
    // Every name is known or was added by apply_params(), so writing one does not move the entries
    for (const Params::Entry& entry : get_params()) {
        const std::string& param = entry.name;
        if (is_lock_set(param)) {
            continue;
        }
        const double min         = param_min(param);
        const double max         = param_max(param);
        const double default_val = param_default(param).as_number();
        double       r           = math_random();
        for (const Randomization_power& power : c_randomization_power) {
            if (power.name == param) {
                r = js::pow(r, power.power);
                break;
            }
        }
        bool above = math_random() < 0.5;
        if (min == default_val) {
            above = true;
        }
        if (max == default_val) {
            above = false;
        }
        if (above) {
            write_param(param, default_val + ((max - default_val) * r));
        } else {
            write_param(param, default_val - ((default_val - min) * r));
        }
    }

    if (!is_lock_set("waveType")) {
        double count = 0.0;
        for (const double weight : c_wave_type_weights) {
            count += weight;
        }
        double r = math_random() * count;
        for (std::size_t i = 0; i < c_wave_type_weights.size(); ++i) {
            r -= c_wave_type_weights[i];
            if (r <= 0.0) {
                set_param("waveType", static_cast<double>(i), Locks::ignore);
                break;
            }
        }
    }

    if (math_random() < 0.5) {
        set_param("repeatSpeed", 0, Locks::respect);
    }

    set_param("min_frequency_relative_to_starting_frequency", 0, Locks::respect);
    set_param("compressionAmount", 0, Locks::respect);

    rectify_params(math_random);
}

void Bfxr::mutate_params(Random& math_random)
{
    // With a small probability, mutate the waveType
    if (math_random() < 0.1) {
        const double wave_count         = static_cast<double>(c_wave_type_indices.size());
        const double random_wave_offset = js::floor(math_random() * (wave_count - 1.0));
        const double random_wave_index  = js::mod(get_number("waveType") + random_wave_offset, wave_count);
        set_param("waveType", random_wave_index, Locks::respect);
        return;
    }
    Synth::mutate_params(math_random);
    rectify_params(math_random);
}

// Tidies up parameters that might make the sound inaudible or bad
void Bfxr::rectify_params(Random& math_random)
{
    double frequency_default = param_default("frequency_start").as_number();
    if (get_number("waveType") == 11.0) { // Voice
        frequency_default = 0.22;
    }
    set_param("frequency_start", generate_random_centered_around_x(0.0, 0.6, frequency_default, math_random), Locks::respect);

    if (!is_lock_set("sustainTime") && !is_lock_set("decayTime")) {
        if ((get_number("attackTime") + get_number("sustainTime") + get_number("decayTime")) < 0.2) {
            set_param("sustainTime", 0.2 + (math_random() * 0.3), Locks::ignore);
            set_param("decayTime", 0.2 + (math_random() * 0.3), Locks::ignore);
        }
    }
    // Punch in 0 - 1, small values more likely
    const double first  = math_random();
    const double second = math_random();
    const double r      = first * second;
    set_param("sustainPunch", r * r, Locks::respect);

    if (
        ((get_number("frequency_start") > 0.7) && (get_number("frequency_slide") > 0.2)) ||
        ((get_number("frequency_start") < 0.2) && (get_number("frequency_slide") < -0.05))
    ) {
        set_param("frequency_slide", -get_number("frequency_slide"), Locks::respect);
    }

    if ((get_number("lpFilterCutoff") < 0.1) && (get_number("lpFilterCutoffSweep") < 0.0)) {
        set_param("lpFilterCutoffSweep", -get_number("lpFilterCutoffSweep") + 0.2, Locks::respect);
    }

    // Duty values are at their defaults for the other wave types
    if (get_number("waveType") != 0.0) {
        set_param("squareDuty", param_default("squareDuty"), Locks::respect);
        set_param("dutySweep", param_default("dutySweep"), Locks::respect);
    } else {
        const double duty         = get_number("squareDuty");
        const double random_param = math_random();
        // Keeps the duty sweep from wiping out a high duty too often
        if ((duty > 0.7) && (random_param < 0.5)) {
            set_param("dutySweep", -math_random() * 0.5, Locks::respect);
        }
    }
}

auto Bfxr::param_is_disabled(const std::string_view name) const -> bool
{
    // squareDuty and dutySweep are for the square wave
    if (get_number("waveType") != 0.0) {
        if ((name == "squareDuty") || (name == "dutySweep")) {
            return true;
        }
    }
    if (name == "min_frequency_relative_to_starting_frequency") {
        if ((get_number("frequency_slide") >= 0.0) && (get_number("frequency_acceleration") >= 0.0)) {
            return true;
        }
    }
    return false;
}

auto Bfxr::render(Random& math_random) const -> std::vector<float>
{
    Bfxr_dsp dsp{
        get_params(),
        Frequency_limits{
            .min = param_min("frequency_start"),
            .max = param_max("frequency_start")
        },
        Frequency_limits{
            .min = param_min("min_frequency_relative_to_starting_frequency"),
            .max = param_max("min_frequency_relative_to_starting_frequency")
        },
        math_random
    };
    return dsp.generate_sound();
}

} // namespace erhe::bfxr
