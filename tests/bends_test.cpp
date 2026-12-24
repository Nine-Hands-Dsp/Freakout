// g++ -O2 -std=c++17 tests/bends_test.cpp -o bends_test && NOTES=<dossier des notes .f32, mono 48 kHz> ./bends_test   (DET=1 : detail par note ; TRK=1 : capteur seul)
// Tires, vibratos, tige de vibrato, tremolo au mediator : le larsen suit-il, sans repartir de zero ?
#ifndef HDR
#define HDR "../FreakoutDSP.h"
#define NS freakout
#endif
#include HDR
#include <cstdio>
#include <string>
#include <random>
#include <functional>
#include <map>
#include <cstdlib>
using V = std::vector<float>; using namespace NS; static const double FS = 48000;
static V load (const std::string& f) { V v; FILE* p = std::fopen (f.c_str(), "rb"); if (! p) return v; std::fseek (p, 0, SEEK_END); long n = std::ftell (p) / 4; std::rewind (p); v.resize (n); size_t r = std::fread (v.data(), 4, n, p); (void) r; std::fclose (p); float k = 0; for (float q : v) k = std::max (k, std::abs (q)); size_t a = 0; while (a < v.size() && std::abs (v[a]) < .04f * k) ++a; v.erase (v.begin(), v.begin() + (long) (a > 48 ? a - 48 : 0)); for (float& q : v) q /= k; return v; }
struct Smp { std::string n; V x; double hz; }; static std::vector<Smp> S;
static double f0of (const V& x, double g) { double b = -1, bt = 0; for (double c = -0.6; c <= 0.6; c += 0.01) { const double T = FS / (g * std::pow (2., c / 12)) * 8; double r = 0, a = 0, d = 0; for (int i = 0; i < 9000; ++i) { const double p = 12000 + i + T; const int k = (int) p; const double y = x[k] + (p - k) * (x[k + 1] - x[k]); r += x[12000 + i] * y; a += x[12000 + i] * x[12000 + i]; d += y * y; } r /= std::sqrt (a * d + 1e-20); if (r > b) { b = r; bt = c; } } return g * std::pow (2., bt / 12); }
using Curve = std::function<double (double)>;      // cents(t)
struct R { double lat = -1, rms = 0, pc = 0; int restarts = 0; float minLvl = 9; };
// la vraie note est relue a vitesse variable : hauteur et harmoniques suivent exactement la courbe
static R test (const Smp& s, const Curve& c, int type, double dur, const std::vector<double>& picks, float drive, FILE* dump = nullptr)
{
    const int N = (int) (dur * FS); V x (N, 0.f); std::mt19937 rng (4); std::normal_distribution<float> nd (0, 1); double pos = 0, ph = 0; std::vector<double> f (N, 0.); size_t k = 0;
    for (int i = 0; i < N; ++i) { const double t = i / FS; while (k < picks.size() && t >= picks[k]) { pos = 0; ++k; } float v = 0; if (k > 0) { const double r = std::pow (2., c (t - picks[0]) / 1200); const int q = (int) pos; if (q + 1 < (int) s.x.size()) v = s.x[q] + (float) (pos - q) * (s.x[q + 1] - s.x[q]); pos += r; f[i] = s.hz * r; }
        if (k < picks.size() && picks[k] - t < 0.006) v *= 0.35f; if (drive > 0) v = std::tanh (v * drive); x[i] = 0.3f * v + 3e-5f * nd (rng); } (void) ph;
    Engine* e = new Engine; e->prepare (FS, 1); Params p; p.type = type; p.gain = .6f; p.onset = .3f; p.dry = false; V y = x; std::vector<float> me (N), hh (N);
    for (int i = 0; i < N; i += 32) { float* ch[1] = { y.data() + i }; e->process (ch, 1, std::min (32, N - i), p); for (int j = i; j < std::min (N, i + 32); ++j) { me[j] = e->meter.load(); hh[j] = (float) std::max (1, e->shownHarmonic.load()); } } delete e;
    R o; const int a = (int) (picks[0] * FS); for (int i = a; i < N; ++i) if (me[i] > 0.02f) { o.lat = (i - a) / 48.; break; }
    // frequence instantanee de la sortie par passages par zero (moyenne sur ~12 ms), comparee a harmonique x f(t)
    std::vector<double> z; double e2 = 0; int n = 0, ok = 0; for (int i = a + (int) (0.25 * FS); i + 1 < N; ++i) if (y[i] < 0 && y[i + 1] >= 0) { z.push_back (i + (-y[i]) / (y[i + 1] - y[i])); const int m = std::max (1, (int) (0.012 * f[i] * hh[i])); if ((int) z.size() > m) { const double T = (z.back() - z[z.size() - 1 - m]) / m; const int mid = (int) (z.back() - .5 * m * T); if (f[mid] > 0) { const double er = 1200 * std::log2 (FS / T / (hh[mid] * f[mid])); ++n; if (std::abs (er) < 50) { ++ok; e2 += er * er; } } } }
    o.rms = std::sqrt (e2 / std::max (1, ok)); o.pc = 100. * ok / std::max (1, n); float top = 0; for (int i = a + (int) (0.2 * FS); i < N; ++i) { if (me[i] > top) top = me[i]; if (top > .8f && me[i] < .5f) { ++o.restarts; top = me[i]; } if (i > a + FS * .6) o.minLvl = std::min (o.minLvl, me[i]); }
    if (dump) for (int i = 0; i < N; i += 480) std::fprintf (dump, "%.2f %.1f %.2f %.0f\n", i / FS, f[i], me[i], hh[i]); return o;
}
int main()
{
    const std::string d = std::string (std::getenv ("NOTES") ? std::getenv ("NOTES") : ".") + "/";
    for (auto [n, m] : std::vector<std::pair<const char*, int>> { { "bass-electric_G1", 31 }, { "guitar-electric_E2", 40 }, { "guitar-electric_A2", 45 }, { "guitar-electric_Ds3", 51 }, { "guitar-electric_Fs3", 54 }, { "guitar-electric_C4", 60 }, { "guitar-electric_Fs4", 66 }, { "guitar-electric_A4", 69 }, { "guitar-electric_Ds5", 75 } }) { V x = load (d + n + ".f32"); if (x.size() < 60000) { std::printf ("manque %s\n", n); continue; } double g = 440 * std::pow (2., (m - 69) / 12.); S.push_back ({ n, x, f0of (x, g) }); }
    auto ramp = [] (double t, double t0, double d, double c) { const double u = std::clamp ((t - t0) / d, 0., 1.); return c * u * u * (3 - 2 * u); };
    auto vib = [] (double t, double t0, double hz, double c) { return t < t0 ? 0. : c * std::min (1., (t - t0) / .15) * std::sin (6.2831853 * hz * (t - t0)); };
    struct C { std::string n; Curve c; std::vector<double> p; }; std::vector<C> cs {
        { "note droite", [] (double) { return 0.; }, { .1 } },
        { "tire 1/2 ton lent", [=] (double t) { return ramp (t, .5, .4, 100); }, { .1 } }, { "tire 1 ton en 250 ms", [=] (double t) { return ramp (t, .5, .25, 200); }, { .1 } },
        { "tire 1 ton en 80 ms", [=] (double t) { return ramp (t, .5, .08, 200); }, { .1 } }, { "tire 2 tons en 300 ms", [=] (double t) { return ramp (t, .5, .3, 400); }, { .1 } },
        { "tire des l'attaque 1 ton", [=] (double t) { return ramp (t, .01, .12, 200); }, { .1 } }, { "pre-tire relache", [=] (double t) { return 200 - ramp (t, .4, .25, 200); }, { .1 } },
        { "tire + retour x2", [=] (double t) { return ramp (t, .4, .15, 200) - ramp (t, .7, .15, 200) + ramp (t, 1.0, .15, 200) - ramp (t, 1.3, .15, 200); }, { .1 } },
        { "vibrato 30 cents 5,5 Hz", [=] (double t) { return vib (t, .4, 5.5, 30); }, { .1 } }, { "vibrato large 80 cents 6 Hz", [=] (double t) { return vib (t, .4, 6, 80); }, { .1 } },
        { "vibrato des l'attaque 60 c", [=] (double t) { return vib (t, .02, 6, 60); }, { .1 } }, { "tige 150 cents 5 Hz", [=] (double t) { return vib (t, .4, 5, 150); }, { .1 } }, { "tige 250 cents 7 Hz", [=] (double t) { return vib (t, .4, 7, 250); }, { .1 } },
        { "plongeon tige 1 octave", [=] (double t) { return -ramp (t, .5, .8, 1200); }, { .1 } }, { "tire + vibrato au sommet", [=] (double t) { return ramp (t, .4, .2, 200) + vib (t, .8, 6, 50); }, { .1 } } };
    for (double r : { 8., 11., 14. }) { C c { "tremolo mediator " + std::to_string ((int) r) + "/s", [] (double) { return 0.; }, {} }; c.p.push_back (.1); for (double t = .8; t < 1.8; t += 1 / r) c.p.push_back (t); cs.push_back (c); }
    { C c { "attaques 8/s des le debut", [] (double) { return 0.; }, {} }; for (double t = .1; t < 1.9; t += 1 / 8.) c.p.push_back (t); cs.push_back (c); }
    if (std::getenv ("TRK")) { for (size_t ci : { 2, 3, 7, 8, 9, 11, 12, 14 }) { auto& c = cs[ci]; std::printf ("%-28s", c.n.c_str()); double tot = 0; for (auto& s : S) { const int N = (int) (2.2 * FS); double pos = 0; NoteTracker t; t.prepare (FS); double e2 = 0; int n = 0; float off = 0; int no = 0;
        for (int i = 0; i < N; ++i) { const double tt = i / FS - .1; float v = 0; double f = s.hz; if (tt >= 0) { const double r = std::pow (2., c.c (tt) / 1200); const int q = (int) pos; if (q + 1 < (int) s.x.size()) v = s.x[q] + (float) (pos - q) * (s.x[q + 1] - s.x[q]); pos += r; f = s.hz * r; } t.push (.3f * v, .001f); if (tt > .25 && i % 48 == 0 && t.f0 > 0) { const double er = 1200 * std::log2 (t.fNow / f); if (tt < .4) { off += er; ++no; } else { const double x = std::min (80., std::abs (er - off / std::max (1, no))); e2 += x * x; ++n; } } } const double r = std::sqrt (e2 / n); tot += r; std::printf (" %5.1f", r); } std::printf (" | %.1f\n", tot / 9); } return 0; }
    if (std::getenv ("DET")) { for (auto& c : cs) { std::printf ("%-28s", c.n.c_str()); for (auto& s : S) {
        // capteur seul : fNow contre la vraie hauteur
        const int N = (int) (2.2 * FS); double pos = 0; size_t k = 0; std::mt19937 rng (4); std::normal_distribution<float> nd (0, 1); NoteTracker t; t.prepare (FS); double e2 = 0; int n = 0, out = 0;
        for (int i = 0; i < N; ++i) { const double tt = i / FS; while (k < c.p.size() && tt >= c.p[k]) { pos = 0; ++k; } float v = 0; double f = 0; if (k > 0) { const double r = std::pow (2., c.c (tt - c.p[0]) / 1200); const int q = (int) pos; if (q + 1 < (int) s.x.size()) v = s.x[q] + (float) (pos - q) * (s.x[q + 1] - s.x[q]); pos += r; f = s.hz * r; } if (k < c.p.size() && c.p[k] - tt < .006) v *= .35f;
            t.push (.3f * v + 3e-5f * nd (rng), .001f); if (tt > .35 && i % 48 == 0 && t.f0 > 0) { const double er = 1200 * std::log2 (t.fNow / f); if (std::abs (er) < 60) { e2 += er * er; ++n; } else ++out; } }
        R r = test (s, c.c, 1, 2.2, c.p, 0); std::printf (" %4.1f/%2d>%4.1f/%2.0f", std::sqrt (e2 / std::max (1, n)), 100 * out / (n + out), r.rms, 100 - r.pc); } std::printf ("\n"); } return 0; }
    for (float dr : { 0.f, 8.f }) for (int ty : { 1, 3, 6 }) { std::printf ("--- %s, %s\n%-28s %8s %8s %8s %8s %8s\n", typeName (ty), dr > 0 ? "distorsion" : "clair", "", "depart", "suivi %", "cents", "reprises", "niv min"); double sp = 0, sr = 0, sc = 0; int k = 0;
        for (auto& c : cs) { R a; double lat = 0, latm = 0; a.minLvl = 0; int n = 0; for (auto& s : S) { R r = test (s, c.c, ty, 2.2, c.p, dr); lat += r.lat; latm = std::max (latm, r.lat); a.rms += r.rms; a.pc += r.pc; a.restarts += r.restarts; a.minLvl += r.minLvl; ++n; } std::printf ("%-28s %8.0f %8.1f %8.1f %8d %8.2f\n", c.n.c_str(), lat / n, a.pc / n, a.rms / n, a.restarts, a.minLvl / n); sp += a.pc / n; sr += a.restarts; sc += a.rms / n; ++k; }
        std::printf ("MOYENNE suivi %.1f %%, %.1f cents, %0.f reprises\n", sp / k, sc / k, sr); }
}
