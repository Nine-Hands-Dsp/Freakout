// g++ -O2 -std=c++17 tests/suivi_test.cpp -o suivi_test && NOTES=<dossier des notes .f32, mono 48 kHz> ./suivi_test
// (notes : echantillons guitar-electric / bass-electric de github.com/nbrosowsky/tonejs-instruments, convertis par ffmpeg -f f32le -ac 1 -ar 48000)
// Banc d'essai du suivi et du larsen : vraies notes de guitare / basse (echantillons), melodies rapides, accords, bruits, tires, vibratos
#ifndef HDR
#define HDR "../FreakoutDSP.h"
#endif
#ifndef NS
#define NS freakout
#endif
#include HDR
#include <cstdio>
#include <string>
#include <vector>
#include <random>
#include <chrono>
#include <map>
#include <cstdlib>
#include <cstring>
using V = std::vector<float>;
static const double FS = 48000.0;
static double hz (double m) { return 440.0 * std::pow (2.0, (m - 69) / 12.0); }
struct Smp { double midi; V x; };
static std::vector<Smp> gtr, bass;
static V load (const std::string& f) { V v; FILE* p = std::fopen (f.c_str(), "rb"); if (! p) return v; std::fseek (p, 0, SEEK_END); long n = std::ftell (p) / 4; std::rewind (p); v.resize (n); size_t r = std::fread (v.data(), 4, n, p); (void) r; std::fclose (p); return v; }
static double measuredMidi (const V& x, double guess)      // hauteur reelle de l'echantillon (autocorrelation autour de la valeur attendue)
{
    const double f0 = hz (guess); double best = -1, bt = 0; const int off = 12000, W = 12000;
    for (double c = -0.6; c <= 0.6; c += 0.02)
    {
        const double T = FS / (f0 * std::pow (2.0, c / 12)) * 4; double r = 0, a = 0, b = 0;
        for (int i = 0; i < W; ++i) { const double p = off + i + T; const int k = (int) p; const double fr = p - k, y = x[k] * (1 - fr) + x[k + 1] * fr; r += x[off + i] * y; a += x[off + i] * x[off + i]; b += y * y; }
        r /= std::sqrt (a * b + 1e-20); if (r > best) { best = r; bt = c; }
    }
    return guess + bt;
}
static void loadAll()
{
    const char* names[] = { "C", "Cs", "D", "Ds", "E", "F", "Fs", "G", "Gs", "A", "As", "B" };
    for (int g = 0; g < 2; ++g) for (int o = 1; o <= 6; ++o) for (int n = 0; n < 12; ++n)
    {
        V x = load (std::string (std::getenv ("NOTES") ? std::getenv ("NOTES") : ".") + "/" + (g ? "guitar-electric_" : "bass-electric_") + names[n] + std::to_string (o) + ".f32");
        if (x.empty()) continue;
        float pk = 0; for (float v : x) pk = std::max (pk, std::abs (v));
        size_t a = 0; while (a < x.size() && std::abs (x[a]) < 0.04f * pk) ++a;
        x.erase (x.begin(), x.begin() + (long) (a > 48 ? a - 48 : 0)); for (float& v : x) v /= pk;
        const double nominal = 12 * (o + 1) + n;
        double m = measuredMidi (x, nominal); // certains echantillons sont nommes a l'octave ecrite
        (g ? gtr : bass).push_back ({ m, x });
    }
}
static const Smp& nearest (const std::vector<Smp>& b, double m) { const Smp* s = &b[0]; for (auto& k : b) if (std::abs (k.midi - m) < std::abs (s->midi - m)) s = &k; return *s; }
static void addNote (V& out, double t, double midi, double dur, float vel, const std::vector<Smp>& bank, float rel = 0.012f)
{
    const Smp& s = nearest (bank, midi); const double r = std::pow (2.0, (midi - s.midi) / 12); const int a = (int) (t * FS), n = (int) (dur * FS);
    for (int i = 0; i < n + (int) (rel * FS) && a + i < (int) out.size(); ++i)
    {
        const double p = i * r; const int k = (int) p; if (k + 1 >= (int) s.x.size()) break; const float fr = (float) (p - k);
        float e = 1; if (i > n) e = std::max (0.0f, 1.0f - (float) (i - n) / (rel * (float) FS));
        out[a + i] += vel * e * (s.x[k] * (1 - fr) + s.x[k + 1] * fr);
    }
}
struct Ev { double t, midi; bool chg; };      // hauteur attendue a partir de t (chg : note differente de la precedente)
struct Sc { std::string grp; V x; std::vector<Ev> ev; bool chord = false; };
struct Agg { int n = 0, ok = 0, never = 0, wrongLaunch = 0; double lat = 0; std::vector<double> lats; double tOk = 0, tTot = 0; int cuts = 0; };
static float shape (float v, float d) { return d <= 0 ? v : std::tanh (v * d) / std::tanh (d); }
static void run (const Sc& s, Agg& A, float level, float drive, float noise, int type = 1, V* dump = nullptr)
{
    V x = s.x; float pk = 0; for (float v : x) pk = std::max (pk, std::abs (v)); std::mt19937 rng (5); std::normal_distribution<float> nd (0, 1);
    for (size_t i = 0; i < x.size(); ++i) x[i] = level * (shape (x[i] / pk, drive) + noise * (nd (rng) * 0.5f + std::sin (6.2831853f * 50 * i / (float) FS)));
    NS::Engine e; e.prepare (FS, 1); NS::Params p; p.type = type; p.gain = 0.6f; p.onset = 0.2f; p.dry = false; p.active = true;
    const int B = 32; std::vector<float> sh (x.size() / B + 1), me (x.size() / B + 1);
    for (size_t i = 0; i + B <= x.size(); i += B) { float* c[1] = { x.data() + i }; e.process (c, 1, B, p); sh[i / B] = e.shownHz.load(); me[i / B] = e.meter.load(); }
    for (size_t k = 0; k < s.ev.size(); ++k)
    {
        const double t0 = s.ev[k].t, t1 = k + 1 < s.ev.size() ? s.ev[k + 1].t : x.size() / FS - (s.ev.size() < 6 ? 0.42 : 0.02); if (s.ev[k].midi <= 0) continue;
        auto good = [&] (float f) { if (f <= 0) return false; double c = 12 * std::log2 (f / hz (s.ev[k].midi)); if (s.chord) { for (double q : { 0., 7., 12., 19., 24. }) if (std::abs (c - q) < 0.6) return true; return false; } return std::abs (c) < 0.6; };
        const int a = (int) (t0 * FS / B), b = (int) (t1 * FS / B); int first = -1; for (int i = a; i < b; ++i) if (good (sh[i])) { first = i; break; }
        ++A.n; if (first < 0) ++A.never; else if (s.ev[k].chg) A.lats.push_back ((first - a) * B * 1000.0 / FS);
        const int st = (int) ((t0 + 0.06) * FS / B); for (int i = st; i < b; ++i) { A.tTot += 1; if (good (sh[i]) && me[i] > 0.0f) A.tOk += 1; }
        float mx = 0; for (int i = st; i < b; ++i) { if (me[i] > mx) mx = me[i]; else if (mx > 0.8f && me[i] < 0.4f) { ++A.cuts; mx = me[i]; } }
        float last = 0; for (int i = a; i < b; ++i) if (sh[i] != last) { if (i > a && ! good (sh[i])) ++A.wrongLaunch; last = sh[i]; }
    }
    if (dump) *dump = x;
}
int main (int argc, char** argv)
{
    loadAll(); if (argc > 5) for (auto* b : { &gtr, &bass }) for (auto& s : *b) std::printf ("%.2f ", s.midi); 
    std::vector<Sc> sc; std::mt19937 rng (11); std::uniform_real_distribution<double> ud (0, 1);
    auto mk = [&] (const char* g, double len) { Sc s; s.grp = g; s.x.assign ((size_t) (len * FS), 0.0f); return s; };
    // notes tenues, toute l'etendue
    for (int m = 40; m <= 86; m += 2) { Sc s = mk ("1 tenues guitare E2-D6", 2.6); addNote (s.x, 0.2, m, 2.2, 1, gtr); s.ev = { { 0.2, (double) m, true } }; sc.push_back (s); }
    for (int m = 26; m <= 39; ++m) { Sc s = mk ("2 tenues graves D1-D#2 (7/8 cordes, basse)", 2.6); addNote (s.x, 0.2, m, 2.2, 1, m < 33 ? bass : (m & 1 ? bass : gtr)); s.ev = { { 0.2, (double) m, true } }; sc.push_back (s); }
    // melodies
    for (int k = 0; k < 6; ++k) for (double st : { 0.25, 0.125, 0.09 })
    {
        Sc s = mk (st > 0.2 ? "3 melodie croches 120" : st > 0.1 ? "4 doubles croches 120" : "5 doubles croches 167", 0.3 + 24 * st); double m = 52 + k * 4, prev = 0; const int sc_[7] = { 0, 2, 3, 5, 7, 8, 10 };
        for (int i = 0; i < 24; ++i) { m = 45 + k * 4 + sc_[rng() % 7] + 12 * (int) (rng() % 2); addNote (s.x, 0.2 + i * st, m, st * 0.97, 0.6f + 0.4f * (float) ud (rng), gtr); s.ev.push_back ({ 0.2 + i * st, m, m != prev }); prev = m; } sc.push_back (s);
    }
    for (int k = 0; k < 4; ++k) { Sc s = mk ("6 riff grave G1-G2 doubles 120", 0.3 + 24 * 0.125); double prev = 0; const int rf[8] = { 31, 31, 34, 31, 36, 38, 31, 41 }; for (int i = 0; i < 24; ++i) { double m = rf[(i * (k + 1)) % 8]; addNote (s.x, 0.2 + i * 0.125, m, 0.12, 0.8f, bass); s.ev.push_back ({ 0.2 + i * 0.125, m, m != prev }); prev = m; } sc.push_back (s); }
    // cordes qui continuent de sonner sous la note suivante
    for (int k = 0; k < 6; ++k) { Sc s = mk ("7 notes sur corde qui sonne encore", 3.2); for (int i = 0; i < 6; ++i) { const int st7[6][6] = { { 0, 5, 10, 15, 3, 8 }, { 0, 7, 12, 3, 10, 5 }, { 0, 3, 7, 12, 8, 4 }, { 0, 12, 7, 2, 14, 9 }, { 0, 4, 9, 5, 1, 12 }, { 12, 8, 5, 3, 0, 7 } }; double m = 45 + k * 2 + st7[k][i]; addNote (s.x, 0.2 + i * 0.45, m, 0.6, 0.9f, gtr, 0.05f); s.ev.push_back ({ 0.2 + i * 0.45, m, true }); } sc.push_back (s); }
    // legato (hammer / slide) : meme corde, l'attaque de la deuxieme note est supprimee
    for (int k = 0; k < 8; ++k) { Sc s = mk ("8 legato sans attaque", 2.6); double m = 50 + k * 2, d = 1 + k % 5; V a (s.x.size()), b (s.x.size()); addNote (a, 0.2, m, 0.8, 1, gtr, 0.01f); addNote (b, 0.7, m + d, 1.6, 0.9f, gtr); for (size_t i = 0; i < a.size(); ++i) { double t = i / FS; float g = (float) std::clamp ((t - 1.0) / 0.01, 0.0, 1.0); s.x[i] = t < 1.0 ? a[i] : a[i] * (1 - g) + b[i] * g; } s.ev = { { 0.2, m, true }, { 1.0, m + d, true } }; sc.push_back (s); }
    // accords
    const std::vector<std::vector<int>> ch = { { 0, 7 }, { 0, 7, 12 }, { 0, 7, 12, 16, 19 }, { 0, 7, 12, 15, 19 }, { 0, 7, 10, 16 } };
    for (int r : { 31, 33, 36, 40, 43, 45, 48, 52 }) for (size_t c = 0; c < ch.size(); ++c) { Sc s = mk (c < 2 ? "9 power chords" : "A accords complets", 2.4); s.chord = true; for (size_t i = 0; i < ch[c].size(); ++i) addNote (s.x, 0.2 + 0.006 * i, r + ch[c][i], 2.0, 0.6f, r + ch[c][i] < 40 ? bass : gtr); s.ev = { { 0.2, (double) r, true } }; sc.push_back (s); }
    // bruits de main / de frette pendant une note tenue : ne doit pas casser le larsen
    for (int k = 0; k < 10; ++k) { Sc s = mk ("B bruit de frette sur note tenue", 2.8); double m = 40 + k * 3; addNote (s.x, 0.2, m, 2.4, 1, gtr); std::normal_distribution<float> nd (0, 1); float lp = 0; for (int q = 0; q < 3; ++q) for (int i = 0; i < 2400; ++i) { lp += 0.35f * (nd (rng) - lp); s.x[(size_t) ((1.0 + 0.5 * q) * FS) + i] += 0.05f * lp * std::exp (-i / 500.0f) * std::min (1.0f, i / 60.0f); } s.ev = { { 0.2, m, true } }; sc.push_back (s); }
    // cordes etouffees (chk) : aucune note attendue
    struct Cond { const char* n; float lv, dr, ns; } cond[] = { { "direct -9 dB", 0.35f, 0, 0.0005f }, { "faible -27 dB + ronflette", 0.045f, 0, 0.004f }, { "distorsion", 0.35f, 12, 0.0005f } };
    
#ifdef TRACE
    { const std::string g = argv[1]; const int want = std::atoi (argv[2]); const auto& c = cond[std::atoi (argv[3])]; int q = 0;
      for (auto& s : sc) if (s.grp.rfind (g, 0) == 0) { if (q++ >= want + 1 || q <= (want < 0 ? 0 : want)) { if (want >= 0) continue; }
        V x = s.x; float pk = 0; for (float v : x) pk = std::max (pk, std::abs (v)); std::mt19937 r5 (5); std::normal_distribution<float> nd (0, 1);
        NS::NoteTracker t; t.prepare (FS); std::printf ("== %s\n", s.grp.c_str()); size_t k = 0;
        for (size_t i = 0; i < x.size(); ++i) { const float v = c.lv * (shape (x[i] / pk, c.dr) + c.ns * (nd (r5) * 0.5f + std::sin (6.2831853f * 50 * i / (float) FS)));
          while (k < s.ev.size() && s.ev[k].t * FS <= i) { if (argc < 5) std::printf ("  %.3f JOUE %.1f\n", s.ev[k].t, s.ev[k].midi); ++k; }
          const auto e = t.push (v, 0.001f); const bool bad = (e == 3 || e == 4) && k > 0 && std::abs (69 + 12 * std::log2 (t.f0 / 440) - s.ev[k-1].midi) > 0.6; if (e && (argc < 5 || bad)) { const char* n[] = { "", "attack", "resumed", "noteOn", "slurred", "noPitch" }; std::printf ("  %.3f %-8s %.2f clar %.2f %s\n", i / FS, n[e], t.f0 > 0 ? 69 + 12 * std::log2 (t.f0 / 440) : 0, bad ? s.ev[k-1].midi : (double) t.clarity, t.chord ? "accord" : ""); } } }
      return 0; }
#endif
    double okAll = 0, totAll = 0;
    for (auto& c : cond)
    {
        std::map<std::string, Agg> m; for (auto& s : sc) run (s, m[s.grp], c.lv, c.dr, c.ns);
        std::printf ("--- %s\n%-46s %5s %7s %7s %7s %6s %6s %6s\n", c.n, "", "notes", "juste%", "med ms", "p90 ms", "ratees", "faux", "coupes");
        for (auto& [g, a] : m) { std::sort (a.lats.begin(), a.lats.end()); const double md = a.lats.empty() ? 0 : a.lats[a.lats.size() / 2], p9 = a.lats.empty() ? 0 : a.lats[(size_t) (a.lats.size() * 0.9)]; std::printf ("%-46s %5d %7.1f %7.1f %7.1f %6d %6d %6d\n", g.c_str(), a.n, 100 * a.tOk / std::max (1.0, a.tTot), md, p9, a.never, a.wrongLaunch, a.cuts); okAll += a.tOk; totAll += a.tTot; }
    }
    std::printf ("TOTAL juste %.2f %%\n", 100 * okAll / totAll);
    // temps de calcul
    { Sc& s = sc[5]; V x; auto t0 = std::chrono::steady_clock::now(); Agg a; for (int i = 0; i < 4; ++i) run (s, a, 0.35f, 0, 0.0005f, 6); const double el = std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count(); std::printf ("CPU %.2f %% d'un coeur (NAT HI, 48 kHz)\n", 100 * el / (4 * s.x.size() / FS)); }
}
