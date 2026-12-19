#pragma once
#include "DSP.h"
#include <functional>

namespace vm
{
// ---------------------------------------------------------------- helpers
struct Bq
{
    double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
    double tick (double x)
    {
        const double y = b0 * x + z1;
        z1 = b1 * x - a1 * y + z2;
        z2 = b2 * x - a2 * y;
        return y;
    }
};

inline void makeK (double fs, Bq& s1, Bq& s2)
{
    const double pi = 3.14159265358979323846;
    {
        const double f0 = 1681.974450955533, G = 3.999843853973347, Q = 0.7071752369554196;
        const double K = std::tan (pi * f0 / fs), Vh = std::pow (10.0, G / 20.0), Vb = std::pow (Vh, 0.4996667741545416);
        const double a0 = 1.0 + K / Q + K * K;
        s1.b0 = (Vh + Vb * K / Q + K * K) / a0;
        s1.b1 = 2.0 * (K * K - Vh) / a0;
        s1.b2 = (Vh - Vb * K / Q + K * K) / a0;
        s1.a1 = 2.0 * (K * K - 1.0) / a0;
        s1.a2 = (1.0 - K / Q + K * K) / a0;
    }
    {
        const double f0 = 38.13547087602444, Q = 0.5003270373238773;
        const double K = std::tan (pi * f0 / fs);
        const double a0 = 1.0 + K / Q + K * K;
        s2.b0 = 1.0; s2.b1 = -2.0; s2.b2 = 1.0;
        s2.a1 = 2.0 * (K * K - 1.0) / a0;
        s2.a2 = (1.0 - K / Q + K * K) / a0;
    }
}

inline float pct (std::vector<float> v, float q)
{
    if (v.empty()) return 0.0f;
    std::sort (v.begin(), v.end());
    return v[(size_t) std::lround (q * (float) (v.size() - 1))];
}

inline std::vector<float> makeMid (const juce::AudioBuffer<float>& b, int n)
{
    std::vector<float> m ((size_t) n);
    const float* l = b.getReadPointer (0);
    const float* r = b.getReadPointer (b.getNumChannels() > 1 ? 1 : 0);
    for (int i = 0; i < n; ++i) m[(size_t) i] = 0.5f * (l[i] + r[i]);
    return m;
}

inline float sideMidDb (const juce::AudioBuffer<float>& b, int n)
{
    const float* l = b.getReadPointer (0);
    const float* r = b.getReadPointer (b.getNumChannels() > 1 ? 1 : 0);
    double M = 0, S = 0;
    for (int i = 0; i < n; ++i)
    {
        const double m = 0.5 * (l[i] + r[i]), s = 0.5 * (l[i] - r[i]);
        M += m * m;
        S += s * s;
    }
    return std::max (-60.0f, (float) (10.0 * std::log10 ((S + 1.0e-12) / (M + 1.0e-12))));
}

inline float integratedLufs (const juce::AudioBuffer<float>& b, int n, double sr)
{
    const int hop = std::max (1, (int) (0.1 * sr));
    const int nSeg = n / hop;
    if (nSeg < 4) return -70.0f;
    std::vector<double> seg ((size_t) nSeg, 0.0);
    for (int c = 0; c < std::min (2, b.getNumChannels()); ++c)
    {
        Bq s1, s2;
        makeK (sr, s1, s2);
        const float* x = b.getReadPointer (c);
        for (int sIdx = 0; sIdx < nSeg; ++sIdx)
        {
            double acc = 0;
            for (int i = 0; i < hop; ++i)
            {
                const double y = s2.tick (s1.tick ((double) x[sIdx * hop + i]));
                acc += y * y;
            }
            seg[(size_t) sIdx] += acc;
        }
    }
    std::vector<double> z;
    for (int j = 0; j + 4 <= nSeg; ++j)
        z.push_back ((seg[(size_t) j] + seg[(size_t) j + 1] + seg[(size_t) j + 2] + seg[(size_t) j + 3]) / (4.0 * hop));
    const double absThr = std::pow (10.0, (-70.0 + 0.691) / 10.0);
    double acc = 0; int cnt = 0;
    for (double v : z) if (v > absThr) { acc += v; ++cnt; }
    if (cnt == 0) return -70.0f;
    const double relThr = acc / cnt * 0.1;
    double acc2 = 0; int cnt2 = 0;
    for (double v : z) if (v > absThr && v > relThr) { acc2 += v; ++cnt2; }
    if (cnt2 == 0) return -70.0f;
    return (float) (-0.691 + 10.0 * std::log10 (acc2 / cnt2));
}

// distribution of 100 ms RMS levels (dB) over the voiced part
inline void rmsStats (const std::vector<float>& mid, double sr, float& p10, float& p50, float& p95)
{
    const int fl = std::max (1, (int) (0.1 * sr)), hop = std::max (1, fl / 2);
    std::vector<float> v;
    for (int s = 0; s + fl <= (int) mid.size(); s += hop)
    {
        double e = 0;
        for (int i = 0; i < fl; ++i) e += (double) mid[(size_t) (s + i)] * mid[(size_t) (s + i)];
        v.push_back (10.0f * std::log10 ((float) (e / fl) + 1.0e-12f));
    }
    if (v.empty()) { p10 = p50 = p95 = -100.0f; return; }
    const float top = pct (v, 0.98f);
    std::vector<float> g;
    for (float x : v) if (x > top - 35.0f) g.push_back (x);
    p10 = pct (g, 0.10f);
    p50 = pct (g, 0.50f);
    p95 = pct (g, 0.95f);
}

// average spectrum (dB) on a log grid, normalised so that 300 Hz - 3 kHz averages 0 dB
inline std::vector<float> spectrumGrid (const std::vector<float>& mid, double sr)
{
    constexpr int N = 2048, HOP = 1024;
    std::vector<float> out ((size_t) kGrid, 0.0f);
    const int total = (int) mid.size();
    if (total < N * 2) return out;
    juce::dsp::FFT fft (11);
    std::vector<float> win ((size_t) N);
    for (int n = 0; n < N; ++n) win[(size_t) n] = 0.5f - 0.5f * std::cos (2.0f * kPi * (float) n / (float) N);
    const int nFr = (total - N) / HOP + 1;
    std::vector<float> fdb ((size_t) nFr);
    for (int f = 0; f < nFr; ++f)
    {
        double e = 0;
        const float* x = mid.data() + (size_t) f * HOP;
        for (int i = 0; i < N; ++i) e += (double) x[i] * x[i];
        fdb[(size_t) f] = 10.0f * std::log10 ((float) (e / N) + 1.0e-12f);
    }
    const float gate = pct (fdb, 0.9f) - 25.0f;
    std::vector<double> pw ((size_t) N / 2 + 1, 0.0);
    std::vector<float> buf ((size_t) 2 * N);
    int used = 0;
    for (int f = 0; f < nFr; ++f)
    {
        if (fdb[(size_t) f] < gate) continue;
        const float* x = mid.data() + (size_t) f * HOP;
        for (int i = 0; i < N; ++i) buf[(size_t) i] = x[i] * win[(size_t) i];
        std::fill (buf.begin() + N, buf.end(), 0.0f);
        fft.performRealOnlyForwardTransform (buf.data());
        for (int k = 0; k <= N / 2; ++k)
        {
            const double re = buf[(size_t) (2 * k)], im = buf[(size_t) (2 * k + 1)];
            pw[(size_t) k] += re * re + im * im;
        }
        ++used;
    }
    if (used == 0) return out;
    const double df = sr / N;
    for (int gi = 0; gi < kGrid; ++gi)
    {
        const double fc = gridFreq (gi);
        int kLo = (int) std::ceil (fc * 0.8909 / df), kHi = (int) std::floor (fc * 1.1225 / df);
        kLo = std::max (1, kLo);
        kHi = std::min (N / 2 - 1, kHi);
        double P = 0;
        if (kHi < kLo)
        {
            const int k = std::min (N / 2 - 1, std::max (1, (int) std::lround (fc / df)));
            P = pw[(size_t) k];
        }
        else
        {
            for (int k = kLo; k <= kHi; ++k) P += pw[(size_t) k];
            P /= (double) (kHi - kLo + 1);
        }
        out[(size_t) gi] = (float) (10.0 * std::log10 (P / used + 1.0e-20));
    }
    double s = 0; int c = 0;
    for (int gi = 0; gi < kGrid; ++gi)
        if (gridFreq (gi) >= 300.0f && gridFreq (gi) <= 3000.0f) { s += out[(size_t) gi]; ++c; }
    const float m = c > 0 ? (float) (s / c) : 0.0f;
    for (auto& v : out) v -= m;
    return out;
}

inline std::vector<float> energy5 (const std::vector<float>& mid, double sr)
{
    const int fl = std::max (1, (int) std::lround (sr * 0.005));
    const int nf = (int) mid.size() / fl;
    std::vector<float> e ((size_t) nf);
    for (int k = 0; k < nf; ++k)
    {
        double s = 0;
        for (int i = 0; i < fl; ++i) s += (double) mid[(size_t) (k * fl + i)] * mid[(size_t) (k * fl + i)];
        e[(size_t) k] = (float) (s / fl);
    }
    return e;
}

inline std::vector<float> env10dB (const std::vector<float>& e5)
{
    std::vector<float> e;
    for (size_t k = 0; k + 1 < e5.size(); k += 2)
        e.push_back (std::max (-100.0f, 10.0f * std::log10 (0.5f * (e5[k] + e5[k + 1]) + 1.0e-12f)));
    return e;
}

struct Decay { bool ok = false; float depth = 0, drop = 0; };

// how fast the level falls after a note ends (a fingerprint of reverb tail / room)
inline Decay decayMetric (const std::vector<float>& e)
{
    Decay d;
    const int n = (int) e.size();
    if (n < 100) return d;
    const float mx = *std::max_element (e.begin(), e.end());
    std::vector<float> depths, drops;
    for (int t = 2; t < n - 45; ++t)
    {
        const size_t u = (size_t) t;
        if (e[u] >= e[u - 1] && e[u] >= e[u + 1] && e[u] > mx - 25.0f && e[u + 4] < e[u] - 5.0f)
        {
            float after = -200.0f;   // only clean phrase ends: nothing new starts in the next 400 ms
            for (size_t k = u + 8; k <= u + 40; ++k) after = std::max (after, e[k]);
            if (after > e[u] - 3.0f) continue;
            depths.push_back (e[u + 30] - e[u]);
            drops.push_back (e[u + 10] - e[u + 40]);
            t += 10;
        }
    }
    if (depths.size() < 3) return d;
    d.depth = pct (depths, 0.5f);
    d.drop = pct (drops, 0.5f);
    d.ok = true;
    return d;
}

inline std::vector<float> envAutocorr (const std::vector<float>& e5, int maxLag = 200)
{
    std::vector<float> r ((size_t) maxLag + 1, 0.0f);
    const int n = (int) e5.size();
    if (n < maxLag * 3) return r;
    std::vector<float> a ((size_t) n);
    double mean = 0;
    for (int i = 0; i < n; ++i) { a[(size_t) i] = std::sqrt (e5[(size_t) i]); mean += a[(size_t) i]; }
    mean /= n;
    double den = 0;
    for (auto& v : a) { v -= (float) mean; den += (double) v * v; }
    if (den < 1.0e-12) return r;
    r[0] = 1.0f;
    for (int l = 1; l <= maxLag; ++l)
    {
        double s = 0;
        for (int i = 0; i + l < n; ++i) s += (double) a[(size_t) i] * a[(size_t) (i + l)];
        r[(size_t) l] = (float) (s / den);
    }
    return r;
}

struct DelayEst { bool found = false; float timeMs = 300, fb = 0.3f, lvlDb = -60; };

inline DelayEst estimateDelay (const std::vector<float>& rRef, const std::vector<float>& rRaw)
{
    DelayEst e;
    const int L = (int) rRef.size() - 1;
    if (L < 50 || rRaw.size() != rRef.size()) return e;
    std::vector<float> d ((size_t) L + 1, 0.0f);
    for (int l = 0; l <= L; ++l) d[(size_t) l] = rRef[(size_t) l] - rRaw[(size_t) l];
    auto det = [&] (int l)
    {
        float m = 0; int c = 0;
        for (int k = l - 12; k <= l + 12; ++k) if (k >= 8 && k <= L) { m += d[(size_t) k]; ++c; }
        return d[(size_t) l] - (c > 0 ? m / (float) c : 0.0f);
    };
    float best = 0; int bl = 0;
    for (int l = 12; l <= L; ++l) { const float v = det (l); if (v > best) { best = v; bl = l; } }
    if (best < 0.06f) return e;
    float p2 = 0;
    if (2 * bl <= L) p2 = std::max (0.0f, det (2 * bl));
    e.found = true;
    e.timeMs = (float) bl * 5.0f;
    e.fb = (2 * bl <= L) ? std::min (0.6f, std::max (0.1f, p2 / best)) : 0.2f;
    e.lvlDb = std::min (-6.0f, std::max (-26.0f, -30.0f + 100.0f * best));
    return e;
}

// second delay detector: looks for a re-rise of level shortly after a phrase ends
inline DelayEst estimateDelayBumps (const std::vector<float>& e)
{
    DelayEst out;
    const int n = (int) e.size();
    if (n < 200) return out;
    const float mx = *std::max_element (e.begin(), e.end());
    std::vector<float> lags, lvls;
    int events = 0;
    for (int t = 2; t < n - 110; ++t)
    {
        const size_t u = (size_t) t;
        if (! (e[u] >= e[u - 1] && e[u] >= e[u + 1] && e[u] > mx - 20.0f && e[u + 4] < e[u] - 5.0f)) continue;
        ++events;
        float mnv = 1.0e9f;
        for (size_t k = u + 8; k <= u + 100; ++k)
        {
            mnv = std::min (mnv, e[k - 1]);
            if (e[k] - mnv > 4.0f && e[k] >= e[k - 1] && e[k] >= e[k + 1] && e[k] < e[u] - 3.0f)
            {
                lags.push_back ((float) (k - u) * 10.0f);
                lvls.push_back (e[k] - e[u]);
                break;
            }
        }
        t += 10;
    }
    if (events < 4 || lags.size() < 4) return out;
    // find the lag cluster (+-25 ms) with the most members
    float bestLag = 0; int bestCnt = 0;
    for (float c : lags)
    {
        int cnt = 0;
        for (float l : lags) if (std::abs (l - c) <= 25.0f) ++cnt;
        if (cnt > bestCnt) { bestCnt = cnt; bestLag = c; }
    }
    if (bestCnt < 4 || (float) bestCnt < 0.4f * (float) events) return out;
    std::vector<float> members, ml;
    for (size_t i = 0; i < lags.size(); ++i)
        if (std::abs (lags[i] - bestLag) <= 25.0f) { members.push_back (lags[i]); ml.push_back (lvls[i]); }
    out.found = true;
    out.timeMs = pct (members, 0.5f);
    out.lvlDb = std::min (-6.0f, std::max (-26.0f, pct (ml, 0.5f)));
    out.fb = 0.3f;
    return out;
}

struct Feat
{
    float lufs = -70, peakDb = -100, p10 = -100, p50 = -100, p95 = -100, sideMid = -60;
    std::vector<float> spec, ac, env;
    Decay dec;
};

inline Feat analyse (const juce::AudioBuffer<float>& st, int n, double sr)
{
    Feat f;
    const auto mid = makeMid (st, n);
    float pk = 0;
    for (int c = 0; c < st.getNumChannels(); ++c) pk = std::max (pk, st.getMagnitude (c, 0, n));
    f.peakDb = 20.0f * std::log10 (pk + 1.0e-9f);
    rmsStats (mid, sr, f.p10, f.p50, f.p95);
    f.lufs = integratedLufs (st, n, sr);
    f.sideMid = sideMidDb (st, n);
    f.spec = spectrumGrid (mid, sr);
    const auto e5 = energy5 (mid, sr);
    f.env = env10dB (e5);
    f.dec = decayMetric (f.env);
    f.ac = envAutocorr (e5);
    return f;
}

inline juce::AudioBuffer<float> toStereo (const juce::AudioBuffer<float>& in, int n)
{
    juce::AudioBuffer<float> o (2, n);
    o.copyFrom (0, 0, in, 0, 0, n);
    o.copyFrom (1, 0, in, in.getNumChannels() > 1 ? 1 : 0, 0, n);
    return o;
}

inline juce::AudioBuffer<float> runChain (const juce::AudioBuffer<float>& in, double sr, const Params& p,
                                          const std::vector<float>* eqCurve)
{
    Chain c;
    c.prepare (sr);
    if (eqCurve != nullptr) c.setEq (*eqCurve, p.eqAmount, sr);
    juce::AudioBuffer<float> out;
    out.makeCopyOf (in);
    const int n = out.getNumSamples();
    for (int pos = 0; pos < n;)
    {
        const int b = std::min (4096, n - pos);
        c.process (out.getWritePointer (0) + pos, out.getWritePointer (1) + pos, b, p);
        pos += b;
    }
    return out;
}

// ---------------------------------------------------------------- the matcher
struct MatchResult
{
    bool ok = false;
    juce::String message;
    Params p;
    std::vector<float> eq;
};

using Progress = std::function<void (float, const juce::String&)>;

inline MatchResult runMatch (const juce::AudioBuffer<float>& refIn, int refN, double refSr,
                             const juce::AudioBuffer<float>& rawIn, int rawN, double rawSr,
                             const Progress& prog, const std::function<bool()>& cancelled)
{
    juce::ScopedNoDenormals noDenormals;
    MatchResult R;
    if (refN < (int) (refSr * 3) || rawN < (int) (rawSr * 3))
    {
        R.message = "Audio is too short (need at least 3 seconds of each).";
        return R;
    }
    const auto ref = toStereo (refIn, refN);
    const int rawLen = std::min (rawN, (int) (rawSr * 50.0));
    const auto raw = toStereo (rawIn, rawLen);

    prog (0.08f, "Analysing the reference...");
    const Feat fRef = analyse (ref, refN, refSr);
    prog (0.15f, "Analysing the raw vocal...");
    const Feat fRaw = analyse (raw, rawLen, rawSr);
    if (cancelled()) { R.message = "Cancelled."; return R; }

    Params P;
    P.eqOn = false;
    P.limOn = false;

    // 1) dynamics
    prog (0.22f, "Matching compression...");
    P.cThr = fRaw.p50 + 3.0f;
    const float refUp = fRef.p95 - fRef.p50;
    float bestR = 1.0f, bestE = 1.0e9f;
    for (float r : { 1.0f, 1.5f, 2.0f, 3.0f, 4.0f, 6.0f, 8.0f, 12.0f })
    {
        Params q = P;
        q.cRatio = r;
        const auto o = runChain (raw, rawSr, q, nullptr);
        float a, b, c;
        rmsStats (makeMid (o, rawLen), rawSr, a, b, c);
        const float e = std::abs ((c - b) - refUp);
        if (e < bestE) { bestE = e; bestR = r; }
    }
    P.cRatio = bestR;
    if (bestR <= 1.01f) { P.cRatio = 1.0f; P.cThr = 0.0f; }
    if (cancelled()) { R.message = "Cancelled."; return R; }

    // 2) delay / echo (found first, because an echo also fills the gaps the reverb search looks at)
    prog (0.32f, "Looking for delay / echo...");
    DelayEst de = estimateDelayBumps (fRef.env);
    if (! de.found) de = estimateDelay (fRef.ac, fRaw.ac);
    if (de.found) { P.dlTime = de.timeMs; P.dlFb = de.fb; P.dlLevel = de.lvlDb; }
    else P.dlLevel = -60.0f;

    // 3) reverb (closed loop on the "how the tail decays" fingerprint)
    prog (0.42f, "Matching reverb / depth...");
    const auto compOut = runChain (raw, rawSr, P, nullptr);            // compression + delay, no reverb
    Params noDelay = P;
    noDelay.dlLevel = -60.0f;
    const auto compOnly = runChain (raw, rawSr, noDelay, nullptr);
    const auto sumMid = makeMid (compOut, rawLen);                      // what the reverb gets added to
    const auto dryMid = makeMid (compOnly, rawLen);                     // what feeds the reverb
    P.rvPre = 25.0f;
    P.rvDamp = 0.45f;
    float bestRt = 1.2f, bestLvl = -28.0f;
    bool reverbMeasured = false;
    if (fRef.dec.ok)
    {
        const float rts[] = { 0.4f, 0.7f, 1.0f, 1.4f, 2.0f, 2.8f, 3.8f };
        const float lvls[] = { -60.0f, -42.0f, -36.0f, -31.0f, -26.0f, -22.0f, -18.0f, -14.0f, -10.0f, -6.0f, -3.0f };
        const int fl = std::max (1, (int) std::lround (rawSr * 0.01));
        const int nFr = rawLen / fl;
        std::vector<float> wet ((size_t) rawLen), env ((size_t) nFr);
        float bestJ = 1.0e9f;
        for (float rt : rts)
        {
            Reverb rv;
            rv.prepare (rawSr);
            rv.setup (rt, P.rvDamp, rawSr);
            const int pre = (int) std::lround (P.rvPre * 0.001 * rawSr);
            for (int i = 0; i < rawLen; ++i)
            {
                float l, r;
                rv.process (dryMid[(size_t) i], pre, l, r);
                wet[(size_t) i] = 0.5f * (l + r);
            }
            for (float lvl : lvls)
            {
                const float g = lvl <= -59.0f ? 0.0f : dbToLin (lvl);
                for (int k = 0; k < nFr; ++k)
                {
                    double e = 0;
                    for (int j = 0; j < fl; ++j)
                    {
                        const size_t idx = (size_t) (k * fl + j);
                        const float v = sumMid[idx] + g * wet[idx];
                        e += (double) v * v;
                    }
                    env[(size_t) k] = std::max (-100.0f, 10.0f * std::log10 ((float) (e / fl) + 1.0e-12f));
                }
                const Decay d = decayMetric (env);
                if (! d.ok) continue;
                const float J = std::abs (d.depth - fRef.dec.depth) + 0.7f * std::abs (d.drop - fRef.dec.drop);
                if (J < bestJ) { bestJ = J; bestRt = rt; bestLvl = lvl; reverbMeasured = true; }
            }
            if (cancelled()) { R.message = "Cancelled."; return R; }
        }
    }
    P.rvTime = bestRt;
    P.rvLevel = bestLvl;

    // 4) stereo width
    prog (0.65f, "Matching stereo width...");
    {
        const auto o = runChain (raw, rawSr, P, nullptr);
        const float outSM = sideMidDb (o, rawLen);
        P.width = std::min (2.0f, std::max (0.0f, dbToLin (fRef.sideMid - outSM)));
    }

    // 5) tonal balance (EQ curve from the processed signal, not the dry one)
    prog (0.75f, "Matching tone / EQ...");
    std::vector<float> curve ((size_t) kGrid, 0.0f);
    {
        const auto o = runChain (raw, rawSr, P, nullptr);
        const auto outSpec = spectrumGrid (makeMid (o, rawLen), rawSr);
        for (int i = 0; i < kGrid; ++i)
            curve[(size_t) i] = std::min (9.0f, std::max (-15.0f, fRef.spec[(size_t) i] - outSpec[(size_t) i]));
        for (int pass = 0; pass < 2; ++pass)
        {
            auto c2 = curve;
            for (int i = 0; i < kGrid; ++i)
            {
                const float a = curve[(size_t) std::max (0, i - 1)], b = curve[(size_t) i], c = curve[(size_t) std::min (kGrid - 1, i + 1)];
                c2[(size_t) i] = 0.25f * a + 0.5f * b + 0.25f * c;
            }
            curve = c2;
        }
    }
    P.eqAmount = 1.0f;

    // 6) loudness
    prog (0.88f, "Matching loudness...");
    P.eqOn = true;
    P.limOn = false;
    {
        const auto o = runChain (raw, rawSr, P, &curve);
        const float l3 = integratedLufs (o, rawLen, rawSr);
        P.outGain = std::min (30.0f, std::max (-30.0f, fRef.lufs - l3));
    }
    P.ceiling = std::min (-0.3f, std::max (-12.0f, fRef.peakDb));
    P.limOn = true;
    for (int it = 0; it < 2; ++it)
    {
        const auto o = runChain (raw, rawSr, P, &curve);
        const float l4 = integratedLufs (o, rawLen, rawSr);
        P.outGain = std::min (30.0f, std::max (-30.0f, P.outGain + std::min (6.0f, std::max (-6.0f, fRef.lufs - l4))));
    }

    P.eqOn = true;
    P.limOn = true;
    R.p = P;
    R.eq = curve;
    R.ok = true;
    R.message = juce::String ("Done. Ref ") + juce::String (fRef.lufs, 1) + " LUFS | comp "
                + juce::String (P.cRatio, 1) + ":1 | reverb " + juce::String (P.rvTime, 1) + " s @ "
                + juce::String (P.rvLevel, 0) + " dB"
                + (reverbMeasured ? "" : " (default)") + " | delay "
                + (de.found ? juce::String (P.dlTime, 0) + " ms" : juce::String ("none")) + " | width "
                + juce::String (P.width, 2);
    return R;
}
} // namespace vm
