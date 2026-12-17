#pragma once
#include <vector>
#include <complex>
#include <cmath>
#include <algorithm>

struct Analyzer
{
    double sr = 44100, chroma[12] = {};
    float gate = 0.005f, minBpm = 70, maxBpm = 180;
    size_t keySize = 8192, silent = 0;
    std::vector<float> keyBuf, beatBuf, previous, onsets;

    static void fft (std::vector<std::complex<float>>& a)
    {
        const size_t n = a.size();
        for (size_t i = 1, j = 0; i < n; ++i)
        {
            size_t bit = n >> 1;
            for (; j & bit; bit >>= 1) j ^= bit;
            j ^= bit;
            if (i < j) std::swap (a[i], a[j]);
        }
        for (size_t len = 2; len <= n; len <<= 1)
        {
            const auto step = std::polar (1.0f, -6.2831853f / (float) len);
            for (size_t i = 0; i < n; i += len)
            {
                std::complex<float> w (1.0f, 0.0f);
                for (size_t k = 0; k < len / 2; ++k, w *= step)
                {
                    auto u = a[i + k], v = a[i + k + len / 2] * w;
                    a[i + k] = u + v;
                    a[i + k + len / 2] = u - v;
                }
            }
        }
    }

    static std::vector<float> spectrum (const float* x, size_t n)
    {
        std::vector<std::complex<float>> a (n);
        for (size_t i = 0; i < n; ++i)
            a[i] = x[i] * (0.5f - 0.5f * std::cos (6.2831853f * (float) i / (float) n));
        fft (a);
        std::vector<float> m (n / 2);
        for (size_t i = 0; i < n / 2; ++i) m[i] = std::abs (a[i]);
        return m;
    }

    void reset (double sampleRate)
    {
        sr = sampleRate;
        keySize = sr > 50000 ? 16384 : 8192;
        std::fill (chroma, chroma + 12, 0.0);
        keyBuf.clear(); beatBuf.clear(); previous.clear(); onsets.clear();
        silent = 0;
    }

    static float rms (const float* x, size_t n)
    {
        double s = 0;
        for (size_t i = 0; i < n; ++i) s += x[i] * x[i];
        return (float) std::sqrt (s / (double) n);
    }

    void push (const float* x, size_t n)
    {
        for (size_t i = 0; i < n; ++i)
        {
            keyBuf.push_back (x[i]);
            beatBuf.push_back (x[i]);
            if (keyBuf.size() == keySize) { keyFrame(); keyBuf.erase (keyBuf.begin(), keyBuf.begin() + (long) keySize / 2); }
            if (beatBuf.size() == 1024)   { beatFrame(); beatBuf.erase (beatBuf.begin(), beatBuf.begin() + 512); }
        }
    }

    void keyFrame()
    {
        if (rms (keyBuf.data(), keySize) < gate) return;
        auto m = spectrum (keyBuf.data(), keySize);
        double frame[12] = {}, total = 0;
        for (size_t i = 2; i + 1 < m.size(); ++i)
        {
            const double f = (double) i * sr / (double) keySize;
            if (f < 55 || f > 2000 || m[i] <= m[i - 1] || m[i] < m[i + 1]) continue;
            const double d = m[i - 1] - 2.0 * m[i] + m[i + 1];
            const double shift = d != 0 ? 0.5 * (m[i - 1] - m[i + 1]) / d : 0;
            const double note = 69 + 12 * std::log2 ((f + shift * sr / (double) keySize) / 440.0);
            const int pc = ((int) std::lround (note) % 12 + 12) % 12;
            frame[pc] += m[i];
            total += m[i];
        }
        if (total > 0)
            for (int i = 0; i < 12; ++i) chroma[i] += frame[i] / total;
    }

    void beatFrame()
    {
        silent = rms (beatBuf.data(), 1024) < gate ? silent + 512 : 0;
        if ((double) silent > 2 * sr) { previous.clear(); return; }
        auto m = spectrum (beatBuf.data(), 1024);
        float flux = 0;
        for (size_t i = 0; i < m.size(); ++i)
        {
            m[i] = std::log1p (m[i]);
            if (! previous.empty()) flux += std::max (0.0f, m[i] - previous[i]);
        }
        previous = m;
        onsets.push_back (flux);
        const size_t limit = (size_t) (60 * sr / 512);
        if (onsets.size() > limit) onsets.erase (onsets.begin());
    }

    // devuelve 0..23 (0-11 mayor, 12-23 menor) o -1 si no hay datos
    int key (float& confidence) const
    {
        static const double major[12] = { 6.35,2.23,3.48,2.33,4.38,4.09,2.52,5.19,2.39,3.66,2.29,2.88 };
        static const double minor[12] = { 6.33,2.68,3.52,5.38,2.60,3.53,2.54,4.75,3.98,2.69,3.34,3.17 };
        double sum = 0;
        for (double c : chroma) sum += c;
        confidence = 0;
        if (sum < 3) return -1;
        double best = -2, second = -2;
        int result = -1;
        for (int k = 0; k < 24; ++k)
        {
            const double* p = k < 12 ? major : minor;
            double mp = 0, xy = 0, xx = 0, yy = 0;
            for (int i = 0; i < 12; ++i) mp += p[i] / 12;
            for (int i = 0; i < 12; ++i)
            {
                const double x = chroma[(i + k) % 12] - sum / 12, y = p[i] - mp;
                xy += x * y; xx += x * x; yy += y * y;
            }
            const double r = xy / std::sqrt (xx * yy + 1e-12);
            if (r > best) { second = best; best = r; result = k; }
            else if (r > second) second = r;
        }
        confidence = (float) std::min (1.0, std::max (0.0, best) * 0.6 + (best - second) * 4);
        return result;
    }

    float bpm() const
    {
        const double rate = sr / 512;
        const size_t n = onsets.size();
        if ((double) n < 6 * rate) return 0;
        double mean = 0;
        for (float v : onsets) mean += v;
        mean /= (double) n;
        auto acf = [&] (size_t lag)
        {
            double s = 0;
            for (size_t i = lag; i < n; ++i) s += (onsets[i] - mean) * (onsets[i - lag] - mean);
            return s / (double) (n - lag);
        };
        const size_t lo = (size_t) (60 * rate / maxBpm), hi = (size_t) std::ceil (60 * rate / minBpm);
        double best = 0;
        size_t lagBest = 0;
        for (size_t l = lo; l <= hi; ++l)
        {
            const double octave = std::log2 (60 * rate / (double) l / 120.0);
            const double s = (acf (l) + 0.5 * acf (2 * l)) * std::exp (-0.5 * octave * octave);
            if (s > best) { best = s; lagBest = l; }
        }
        if (lagBest == 0) return 0;
        // afina usando 4 pulsos seguidos
        size_t fine = 4 * lagBest;
        for (size_t l = 4 * lagBest - 4; l <= 4 * lagBest + 4; ++l)
            if (acf (l) > acf (fine)) fine = l;
        const double a = acf (fine - 1), b = acf (fine), c = acf (fine + 1), d = a - 2 * b + c;
        const double lag = ((double) fine + (d != 0 ? 0.5 * (a - c) / d : 0)) / 4;
        return (float) (60 * rate / lag);
    }
};
