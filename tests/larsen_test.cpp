// g++ -O2 -std=c++17 tests/larsen_test.cpp -o larsen_test && ./larsen_test
// Qualite du larsen : justesse sur vibrato / tire, clics, silence, bypass exact, frequences d'echantillonnage, distance
#ifndef HDR
#define HDR "../FreakoutDSP.h"
#define NS freakout
#endif
#include HDR
#include <cstdio>
#include <vector>
#include <random>
using V = std::vector<float>; using namespace NS;
static V synth (double FS, double dur, double f, double vib, double bend, double t0 = 0.1, double mute = 1e9, float lv = 0.3f)
{
    V x ((size_t) (dur * FS)); double ph = 0; std::mt19937 r (3); std::normal_distribution<float> nd (0, 1);
    for (size_t i = 0; i < x.size(); ++i)
    {
        const double t = i / FS - t0; if (t < 0) { x[i] = 1e-5f * nd (r); continue; }
        double c = vib * std::sin (6.2831853 * 5.5 * std::max (0.0, t - 0.6)) * std::min (1.0, std::max (0.0, t - 0.6) * 3); if (bend) c += bend * std::clamp ((t - 0.8) / 0.3, 0.0, 1.0);
        ph += 6.283185307 * f * std::pow (2.0, c / 1200) / FS; double s = 0; for (int h = 1; h <= 12 && h * f < 8000; ++h) s += std::sin (h * ph + h) / h * std::exp (-t * (0.35 + 0.12 * h)); 
        double e = std::min (1.0, t / 0.002); if (t + t0 > mute) e *= std::exp (-(t + t0 - mute) / 0.012);
        x[i] = lv * (float) (s * e) * 0.6f + 0.03f * lv * nd (r) * (float) std::exp (-t / 0.004) + 1e-5f * nd (r);
    }
    return x;
}
static V run (V x, double FS, Params p, int bs = 128) { Engine* e = new Engine; e->prepare (FS, 1); for (size_t i = 0; i < x.size(); i += bs) { float* c[1] = { x.data() + i }; e->process (c, 1, (int) std::min<size_t> (bs, x.size() - i), p); } delete e; return x; }
int main()
{
    Params p; p.gain = 0.6f; p.onset = 0.3f; p.dry = false; p.type = third;
    for (double FS : { 44100.0, 48000.0, 96000.0, 192000.0 }) for (double f : { 82.41, 196.0, 440.0 })
    {
        const double vib = 35, bend = 200; V y = run (synth (FS, 3, f, vib, bend), FS, p);
        // frequence instantanee de la sortie : passages par zero, comparee a 3 f(t)
        double zs[64] {}, e2 = 0, mx = 0; int n = 0, k = 0;
        for (size_t i = (size_t) (0.6 * FS); i + 1 < y.size(); ++i) if (y[i] < 0 && y[i + 1] >= 0)
        { const double z = i + (-y[i]) / (y[i + 1] - y[i]); zs[k % 64] = z; const int m = 6; if (k >= m) { const double T = (z - zs[(k - m) % 64]) / m, t = (z - 0.5 * m * T) / FS - 0.1; double c = vib * std::sin (6.2831853 * 5.5 * std::max (0.0, t - 0.6)) * std::min (1.0, std::max (0.0, t - 0.6) * 3) + bend * std::clamp ((t - 0.8) / 0.3, 0.0, 1.0); const double err = 1200 * std::log2 (FS / T / (3 * f)) - c; e2 += err * err; mx = std::max (mx, std::abs (err)); ++n; } ++k; }
        std::printf ("fs %.0f  f %.1f : ecart de justesse %.2f cents rms, max %.1f\n", FS, f, std::sqrt (e2 / std::max (1, n)), mx);
    }
    const double FS = 48000;
    {   // clics : derivee seconde maximale rapportee a l'amplitude, au lancement, au changement de type, au bypass
        for (int ty = 0; ty < 7; ++ty) { Params q = p; q.type = ty; q.onset = 0.05f; V x = synth (FS, 2.0, 196, 0, 0); V a = synth (FS, 2.0, 262, 0, 0, 1.0); for (size_t i = 48000; i < x.size(); ++i) x[i] = a[i]; Engine* e = new Engine; e->prepare (FS, 1);
          for (size_t i = 0; i < x.size(); i += 64) { q.active = !(i > 30000 && i < 36000); q.type = i > 66000 ? (ty + 2) % 7 : ty; float* c[1] = { x.data() + i }; e->process (c, 1, (int) std::min<size_t> (64, x.size() - i), q); } delete e;
          double md = 0, a0 = 0; size_t w = 0; for (size_t i = 3; i < x.size(); ++i) { a0 = std::max (a0, (double) std::abs (x[i])); const double d = std::abs (x[i] - 3 * x[i - 1] + 3 * x[i - 2] - x[i - 3]); if (d > md) { md = d; w = i; } }
          std::printf ("type %d : derivee 3e max / crete = %.4f a %.3f s, crete %.2f\n", ty, md / a0, w / FS, a0); }
    }
    {   // coupure de la corde
        V y = run (synth (FS, 2.0, 110, 0, 0, 0.1, 1.2), FS, p); double pk = 0; for (int i = 50000; i < 57000; ++i) pk = std::max (pk, (double) std::abs (y[i])); int last = 0; for (size_t i = 57600; i < y.size(); ++i) if (std::abs (y[i]) > 0.1 * pk) last = (int) i; std::printf ("corde etouffee : larsen sous -20 dB apres %.0f ms\n", (last - 57600) / 48.0); }
    {   // bypass bit a bit
        V x = synth (FS, 1.0, 110, 0, 0); Params q = p; q.active = false; q.dry = true; V y = run (x, FS, q); int d = 0; for (size_t i = 0; i < x.size(); ++i) d += y[i] != x[i]; std::printf ("bypass : %d echantillons differents\n", d);
        Params q2 = p; q2.dry = true; V a = run (x, FS, q2, 1), b = run (x, FS, q2, 977); double m = 0; for (size_t i = 0; i < a.size(); ++i) m = std::max (m, (double) std::abs (a[i] - b[i])); std::printf ("blocs de 1 contre 977 : ecart max %.2e\n", m); }
    {   // niveau du larsen selon l'attaque et le registre
        for (double f : { 49., 82.4, 196., 440., 880. }) { Params q = p; q.type = first; q.gain = .5f; V x = synth (FS, 2, f, 0, 0), y = run (x, FS, q); double a = 0, b = 0; for (int i = 5000; i < 20000; ++i) a = std::max (a, (double) std::abs (x[i])); for (int i = 70000; i < 90000; ++i) b = std::max (b, (double) std::abs (y[i])); std::printf ("f %.0f crete seche %.3f larsen %.3f (%.1f dB)\n", f, a, b, 20 * std::log10 (b / a)); } }
}
