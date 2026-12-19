#pragma once
#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_dsp/juce_dsp.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace vm
{
constexpr int kGrid = 96;
constexpr float kPi = 3.14159265358979f;

inline float gridFreq (int i) { return 40.0f * std::pow (450.0f, (float) i / (float) (kGrid - 1)); }
inline float dbToLin (float db) { return std::pow (10.0f, db * 0.05f); }

struct Params
{
    float eqAmount = 1.0f;
    float cThr = 0.0f, cRatio = 1.0f, cAtk = 8.0f, cRel = 90.0f;
    float rvLevel = -60.0f, rvTime = 1.2f, rvPre = 20.0f, rvDamp = 0.45f;
    float dlTime = 300.0f, dlFb = 0.3f, dlLevel = -60.0f;
    float width = 1.0f, outGain = 0.0f, ceiling = -1.0f;
    bool eqOn = true, limOn = true;
};

struct DelayLine
{
    std::vector<float> b;
    int w = 0;
    void init (int maxDelay) { b.assign ((size_t) maxDelay + 2, 0.0f); w = 0; }
    inline void push (float x) { b[(size_t) w] = x; if (++w >= (int) b.size()) w = 0; }
    inline float read (int delay) const
    {
        int r = w - 1 - delay;
        while (r < 0) r += (int) b.size();
        return b[(size_t) r];
    }
};

struct Allpass
{
    std::vector<float> b;
    int w = 0;
    float g = 0.6f;
    void init (int len) { b.assign ((size_t) std::max (2, len), 0.0f); w = 0; }
    float process (float x)
    {
        const float d = b[(size_t) w];
        const float v = x + g * d;
        b[(size_t) w] = v;
        if (++w >= (int) b.size()) w = 0;
        return d - g * v;
    }
};

struct FDN
{
    static constexpr int N = 8;
    std::array<std::vector<float>, N> b;
    std::array<int, N> w {}, len {};
    std::array<float, N> g {}, lp {};
    float damp = 0.3f;

    void prepare (double sr)
    {
        static const int base[N] = { 1327, 1523, 1789, 1993, 2297, 2539, 2879, 3203 };
        for (int i = 0; i < N; ++i)
        {
            len[(size_t) i] = std::max (16, (int) std::lround ((double) base[i] * sr / 44100.0));
            b[(size_t) i].assign ((size_t) len[(size_t) i], 0.0f);
            w[(size_t) i] = 0;
            lp[(size_t) i] = 0.0f;
            g[(size_t) i] = 0.8f;
        }
    }
    void setRt (float rt, double sr)
    {
        rt = std::max (0.1f, rt);
        for (int i = 0; i < N; ++i)
            g[(size_t) i] = std::pow (10.0f, -3.0f * (float) len[(size_t) i] / ((float) sr * rt));
    }
    void process (float in, float& oL, float& oR)
    {
        static const float sg[N] = { 1, -1, 1, -1, -1, 1, -1, 1 };
        float v[N], t[N];
        for (int i = 0; i < N; ++i) v[i] = b[(size_t) i][(size_t) w[(size_t) i]];
        for (int i = 0; i < N; ++i)
        {
            lp[(size_t) i] = v[i] * (1.0f - damp) + lp[(size_t) i] * damp;
            t[i] = lp[(size_t) i] * g[(size_t) i];
        }
        for (int h = 1; h < N; h *= 2)
            for (int i = 0; i < N; i += h * 2)
                for (int j = i; j < i + h; ++j)
                {
                    const float a = t[j], c = t[j + h];
                    t[j] = a + c;
                    t[j + h] = a - c;
                }
        for (int i = 0; i < N; ++i)
        {
            b[(size_t) i][(size_t) w[(size_t) i]] = t[i] * 0.35355339f + in * 0.5f * sg[i];
            if (++w[(size_t) i] >= len[(size_t) i]) w[(size_t) i] = 0;
        }
        oL = 0.5f * (v[0] - v[2] + v[4] - v[6]);
        oR = 0.5f * (v[1] - v[3] + v[5] - v[7]);
    }
};

struct Reverb
{
    FDN fdn;
    DelayLine pre;
    Allpass ap1, ap2;
    float hp = 0.0f, hpCoef = 0.02f;
    int maxPre = 100;

    void prepare (double sr)
    {
        fdn.prepare (sr);
        maxPre = (int) (0.25 * sr);
        pre.init (maxPre + 4);
        ap1.init ((int) std::lround (142.0 * sr / 44100.0));
        ap2.init ((int) std::lround (107.0 * sr / 44100.0));
        hp = 0.0f;
        hpCoef = 1.0f - std::exp (-2.0f * kPi * 150.0f / (float) sr);
    }
    void setup (float rt, float damp, double sr)
    {
        fdn.setRt (rt, sr);
        fdn.damp = std::min (0.9f, std::max (0.0f, damp) * 0.85f);
    }
    void process (float in, int preSamples, float& l, float& r)
    {
        hp += hpCoef * (in - hp);
        const float x = in - hp;
        pre.push (x);
        float d = pre.read (std::min (std::max (0, preSamples), maxPre));
        d = ap2.process (ap1.process (d));
        fdn.process (d, l, r);
    }
};

struct PingPong
{
    DelayLine l, r;
    float lpL = 0.0f, lpR = 0.0f, lpc = 0.4f;
    void prepare (double sr)
    {
        l.init ((int) (1.7 * sr));
        r.init ((int) (1.7 * sr));
        lpL = lpR = 0.0f;
        lpc = 1.0f - std::exp (-2.0f * kPi * 4500.0f / (float) sr);
    }
    void process (float in, int d, float fb, float& oL, float& oR)
    {
        const float yl = l.read (d - 1), yr = r.read (d - 1);
        lpL += lpc * (yl - lpL);
        lpR += lpc * (yr - lpR);
        l.push (in + fb * lpR);
        r.push (fb * lpL);
        oL = yl;
        oR = yr;
    }
};

class Limiter
{
public:
    int la = 96;
    void prepare (double sr)
    {
        la = std::max (8, (int) (0.002 * sr));
        dL.assign ((size_t) la, 0.0f);
        dR = dL;
        gt.assign ((size_t) la, 1.0f);
        w = 0;
        g = 1.0f;
        atk = 1.0f - std::exp (-1.0f / (0.2f * (float) la));
        rel = 1.0f - std::exp (-1.0f / (0.08f * (float) sr));
    }
    void process (float& l, float& r, float ceilLin)
    {
        const float pk = std::max (std::abs (l), std::abs (r));
        float mn = gt[(size_t) w];
        gt[(size_t) w] = pk > ceilLin ? ceilLin / pk : 1.0f;
        for (float v : gt) mn = std::min (mn, v);
        const float ol = dL[(size_t) w], orr = dR[(size_t) w];
        dL[(size_t) w] = l;
        dR[(size_t) w] = r;
        if (++w >= la) w = 0;
        g += (mn - g) * (mn < g ? atk : rel);
        l = std::max (-ceilLin, std::min (ceilLin, ol * g));
        r = std::max (-ceilLin, std::min (ceilLin, orr * g));
    }
private:
    std::vector<float> dL, dR, gt;
    int w = 0;
    float g = 1.0f, atk = 0.1f, rel = 0.001f;
};

class SpectralEq
{
public:
    static constexpr int N = 2048;
    static constexpr int HOP = 512;

    SpectralEq() : fft (11) { init(); }

    void init()
    {
        win.resize ((size_t) N);
        for (int n = 0; n < N; ++n) win[(size_t) n] = std::sin (kPi * (float) n / (float) N);
        gain.assign ((size_t) N / 2 + 1, 1.0f);
        buf.assign ((size_t) 2 * N, 0.0f);
        std::vector<float> t ((size_t) 2 * N, 0.0f);
        t[100] = 1.0f;
        fft.performRealOnlyForwardTransform (t.data());
        fft.performRealOnlyInverseTransform (t.data());
        invScale = std::abs (t[100]) > 1.0e-6f ? 1.0f / t[100] : 1.0f;
        reset();
    }
    void reset()
    {
        for (auto& c : ch) { c.in.assign ((size_t) N, 0.0f); c.acc.assign ((size_t) N, 0.0f); c.pos = 0; c.cnt = 0; }
    }
    std::vector<float>& gains() { return gain; }

    float tick (int c, float x)
    {
        Ch& s = ch[(size_t) c];
        s.in[(size_t) s.pos] = x;
        const float y = s.acc[(size_t) s.pos];
        s.acc[(size_t) s.pos] = 0.0f;
        s.pos = (s.pos + 1) & (N - 1);
        if (++s.cnt >= HOP) { s.cnt = 0; frame (s); }
        return y;
    }

private:
    struct Ch { std::vector<float> in, acc; int pos = 0, cnt = 0; };

    void frame (Ch& s)
    {
        for (int n = 0; n < N; ++n)
            buf[(size_t) n] = s.in[(size_t) ((s.pos + n) & (N - 1))] * win[(size_t) n];
        std::fill (buf.begin() + N, buf.end(), 0.0f);
        fft.performRealOnlyForwardTransform (buf.data());
        for (int k = 0; k <= N / 2; ++k)
        {
            const float g = gain[(size_t) k];
            buf[(size_t) (2 * k)] *= g;
            buf[(size_t) (2 * k + 1)] *= g;
            if (k > 0 && k < N / 2)
            {
                buf[(size_t) (2 * (N - k))] *= g;
                buf[(size_t) (2 * (N - k) + 1)] *= g;
            }
        }
        fft.performRealOnlyInverseTransform (buf.data());
        const float sc = 0.5f * invScale;
        for (int n = 0; n < N; ++n)
            s.acc[(size_t) ((s.pos + n) & (N - 1))] += buf[(size_t) n] * win[(size_t) n] * sc;
    }

    juce::dsp::FFT fft;
    std::vector<float> win, gain, buf;
    float invScale = 1.0f;
    std::array<Ch, 2> ch;
};

class Chain
{
public:
    void prepare (double sampleRate)
    {
        sr = sampleRate;
        rev.prepare (sr);
        dly.prepare (sr);
        lim.prepare (sr);
        eq.init();
        gs = 0.0f;
        lastRt = -1.0f;
        lastDamp = -1.0f;
    }
    int latency() const { return SpectralEq::N + lim.la; }

    // curveDb: kGrid values (log grid 40 Hz..18 kHz). Anything else = flat.
    void setEq (const std::vector<float>& curveDb, float amount, double rate)
    {
        auto& g = eq.gains();
        const bool ok = (int) curveDb.size() == kGrid;
        for (int k = 0; k < (int) g.size(); ++k)
        {
            if (! ok) { g[(size_t) k] = 1.0f; continue; }
            const float f = (float) k * (float) rate / (float) SpectralEq::N;
            float db;
            if (f <= gridFreq (0)) db = curveDb[0];
            else if (f >= gridFreq (kGrid - 1)) db = curveDb[(size_t) kGrid - 1];
            else
            {
                const float pos = std::log (f / 40.0f) / std::log (450.0f) * (float) (kGrid - 1);
                const int i0 = std::min ((int) pos, kGrid - 2);
                const float fr = pos - (float) i0;
                db = curveDb[(size_t) i0] * (1.0f - fr) + curveDb[(size_t) i0 + 1] * fr;
            }
            g[(size_t) k] = dbToLin (db * amount);
        }
    }

    void process (float* L, float* R, int n, const Params& p)
    {
        const float atk = std::exp (-1.0f / (0.001f * std::max (0.1f, p.cAtk) * (float) sr));
        const float rel = std::exp (-1.0f / (0.001f * std::max (1.0f, p.cRel) * (float) sr));
        if (p.rvTime != lastRt || p.rvDamp != lastDamp)
        {
            rev.setup (p.rvTime, p.rvDamp, sr);
            lastRt = p.rvTime;
            lastDamp = p.rvDamp;
        }
        const float revG = p.rvLevel > -59.0f ? dbToLin (p.rvLevel) : 0.0f;
        const float dlyG = p.dlLevel > -59.0f ? dbToLin (p.dlLevel) : 0.0f;
        const int preS = (int) std::lround (p.rvPre * 0.001 * sr);
        const int dS = std::max (8, std::min ((int) std::lround (p.dlTime * 0.001 * sr), (int) (1.55 * sr)));
        const bool comp = p.cRatio > 1.001f;
        const float slope = 1.0f / std::max (1.0f, p.cRatio) - 1.0f;
        const float knee = 6.0f;
        const float fb = std::min (0.9f, std::max (0.0f, p.dlFb));

        for (int i = 0; i < n; ++i)
        {
            float l = L[i], r = R[i];
            if (comp)
            {
                const float pk = std::max (std::abs (l), std::abs (r));
                const float x = 20.0f * std::log10 (pk + 1.0e-9f);
                const float over = x - p.cThr;
                float gr;
                if (2.0f * over < -knee) gr = 0.0f;
                else if (2.0f * std::abs (over) <= knee) gr = slope * (over + knee * 0.5f) * (over + knee * 0.5f) / (2.0f * knee);
                else gr = slope * over;
                const float c = gr < gs ? atk : rel;
                gs = c * gs + (1.0f - c) * gr;
                const float gl = dbToLin (gs);
                l *= gl;
                r *= gl;
            }
            const float m = 0.5f * (l + r);
            float rl = 0.0f, rr = 0.0f, dl = 0.0f, dr = 0.0f;
            if (revG > 0.0f) rev.process (m, preS, rl, rr);
            if (dlyG > 0.0f) dly.process (m, dS, fb, dl, dr);
            l += revG * rl + dlyG * dl;
            r += revG * rr + dlyG * dr;
            const float mid = 0.5f * (l + r);
            const float side = 0.5f * (l - r) * p.width;
            L[i] = mid + side;
            R[i] = mid - side;
        }
        if (p.eqOn)
            for (int i = 0; i < n; ++i)
            {
                L[i] = eq.tick (0, L[i]);
                R[i] = eq.tick (1, R[i]);
            }
        const float og = dbToLin (p.outGain);
        const float ceilLin = dbToLin (p.ceiling);
        for (int i = 0; i < n; ++i)
        {
            float l = L[i] * og, r = R[i] * og;
            if (p.limOn) lim.process (l, r, ceilLin);
            L[i] = l;
            R[i] = r;
        }
    }

private:
    double sr = 44100.0;
    Reverb rev;
    PingPong dly;
    Limiter lim;
    SpectralEq eq;
    float gs = 0.0f, lastRt = -1.0f, lastDamp = -1.0f;
};
} // namespace vm
