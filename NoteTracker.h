#pragma once
// =====================================================================================================
// Suivi de note guitare / basse pour FreakOut (NINE HANDS | DSP), issu du detecteur d'Omi 1.0.13 et adapte au larsen :
//   1. coups de mediator : energie, aigus et 7 bandes a la fois, meme sur une corde qui sonne encore (toutes les 45 ms au plus) ;
//   2. hauteur : NSDF (McLeod) a fenetre propre a chaque periode, limitee a ce qui suit l'attaque (l'ancienne corde
//      ne trompe plus l'analyse) ; fondamentale faible des cordes graves corrigee ; precision au cent par les periodes multiples ;
//   3. power chords : double peigne fondamentale + quinte ; accords complets : partiel grave le plus fort du spectre
//      (comme la pedale d'origine, qui prend la note la plus grave de l'accord) ;
//   4. bruit de main ou de frette sur une note tenue : la vibration continue sans rupture -> ce n'est pas une nouvelle note ;
//   5. hammer-on, glisse : la nouvelle hauteur doit tenir ~25 ms ; tire et vibrato : suivi continu.
// Aucune allocation ni verrou apres prepare().
// =====================================================================================================
#include <cmath>
#include <cstring>
#include <algorithm>
#include <iterator>

namespace freakout
{
struct TrackBiquad
{
    float b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
    void set (double fs, double fc, double q, bool lp)
    {
        const double w = 2.0 * 3.14159265358979323846 * std::min (fc, fs * 0.45) / fs, c = std::cos (w), al = std::sin (w) / (2.0 * q), a0 = 1.0 + al;
        if (lp) { b0 = (float) ((1 - c) / 2 / a0); b1 = (float) ((1 - c) / a0); b2 = b0; }
        else    { b0 = (float) ((1 + c) / 2 / a0); b1 = (float) (-(1 + c) / a0); b2 = b0; }
        a1 = (float) (-2 * c / a0); a2 = (float) ((1 - al) / a0);
    }
    void reset() { z1 = z2 = 0; }
    float process (float x) { const float y = b0 * x + z1; z1 = b1 * x - a1 * y + z2; z2 = b2 * x - a2 * y; return y; }
};

// Attaques multibandes (110 Hz a 6,5 kHz) : montee de plusieurs bandes par rapport a leur maximum des 30 ms precedentes
struct PickDetector
{
    static constexpr int bands = 7, histLen = 40, gap = 4, memory = 30;
    struct Band { float b0 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0; float process (float x) { const float y = b0 * x + z1; z1 = -a1 * y + z2; z2 = -b0 * x - a2 * y; return y; } };

    void prepare (double sampleRate)
    {
        fs = (float) sampleRate; blockLen = std::max (1, (int) (0.001f * fs)); coef = 1.0f - std::exp (-1.0f / (0.0025f * fs));
        static const float fc[bands] = { 110.0f, 220.0f, 440.0f, 880.0f, 1760.0f, 3500.0f, 6500.0f };
        for (int i = 0; i < bands; ++i)
        {
            const double w = 2.0 * 3.14159265358979323846 * fc[i] / fs, al = std::sin (w) / 2.4, a0 = 1.0 + al;
            band[i].b0 = (float) (al / a0); band[i].a1 = (float) (-2.0 * std::cos (w) / a0); band[i].a2 = (float) ((1.0 - al) / a0);
        }
        reset();
    }
    void reset()
    {
        for (auto& b : band) b.z1 = b.z2 = 0.0f;
        for (int i = 0; i < bands; ++i) { energy[i] = block[i] = 0.0f; for (auto& v : hist[i]) v = 0.0f; }
        count = 0; pos = 0; age = 1 << 20; armed = true;
    }
    bool process (float x)
    {
        for (int i = 0; i < bands; ++i) { const float y = band[i].process (x); energy[i] += (y * y - energy[i]) * coef; block[i] = std::max (block[i], energy[i]); }
        if (age < (1 << 28)) ++age;
        if (++count < blockLen) return false;
        count = 0; pos = (pos + 1) % histLen;
        float sum = 0.0f;
        for (int i = 0; i < bands; ++i)
        {
            hist[i][pos] = block[i]; block[i] = energy[i];
            if (i < 2) continue;                                     // les deux bandes graves fluctuent trop avec la periode
            float mx = 0.0f;
            for (int k = gap; k < gap + memory; ++k) mx = std::max (mx, hist[i][(pos - k + histLen) % histLen]);
            sum += std::clamp (std::log10 ((hist[i][pos] + floorE) / (mx + floorE)), 0.0f, 1.2f);
        }
        const float score = sum / (float) (bands - 2);
        if (score < 0.6f * threshold) armed = true;
        if (armed && score > threshold && age > (int) (0.045f * fs)) { armed = false; age = 0; return true; }
        return false;
    }
    float floorE = 1.0e-6f;                                          // suit le niveau de jeu (guitare faible ou forte)
private:
    static constexpr float threshold = 0.12f;                        // montee moyenne : +1,2 dB sur les 5 bandes
    Band band[bands]; float energy[bands] {}, block[bands] {}, hist[bands][histLen] {};
    float fs = 48000.0f, coef = 0.0f; int blockLen = 48, count = 0, pos = 0, age = 1 << 20; bool armed = true;
};

//======================================================================================================
class NoteTracker
{
public:
    enum Event
    {
        none = 0,
        attack,        // coup de mediator net : la note en cours s'efface en attendant la nouvelle hauteur
        resumed,       // fausse alerte (bruit de main) : la note en cours continue
        noteOn,        // nouvelle note (ou meme note rejouee) : f0, chord
        slurred,       // hammer-on, pull-off, glisse : nouvelle hauteur sans attaque
        noPitch        // attaque sans hauteur (corde etouffee, percussion)
    };

    static constexpr int   ringSize = 4096;          // 0,5 s a 8 kHz
    static constexpr float fMin = 25.0f, fMax = 1600.0f;

    void prepare (double sampleRate)
    {
        fs = sampleRate;
        decim = std::max (1, (int) std::floor (fs / 8000.0));
        fsd = (float) (fs / decim);
        picks.prepare (fs);
        hp.set (fs, 20.0, 0.707, false); hfHp.set (fs, 1800.0, 0.707, false);
        const double qs[3] = { 0.5176, 0.7071, 1.9319 };              // Butterworth 6e ordre
        for (int i = 0; i < 3; ++i) lp[i].set (fs, 1500.0, qs[i], true);
        fastCoef = (float) std::exp (-1.0 / (0.004 * fs));
        relCoef  = (float) std::exp (-1.0 / (0.060 * fs));
        hfCoef   = (float) (1.0 - std::exp (-1.0 / (0.0015 * fs)));
        hfLen    = std::max (1, (int) (0.0025 * fs));
        reset();
    }

    void reset()
    {
        picks.reset(); hp.reset(); hfHp.reset(); for (auto& f : lp) f.reset();
        std::memset (ring, 0, sizeof (ring)); std::memset (nsdf, 0, sizeof (nsdf));
        std::fill (std::begin (hfHist), std::end (hfHist), 0.0f); std::fill (std::begin (enHist), std::end (enHist), 0.0f);
        writePos = decCount = hopCount = hfCount = frame = 0;
        env = fastE = hfE = hfBlock = enBlock = hfPrev = enPrev = 0.0f;
        onsetAge = 1 << 20; sinceOnset = 1 << 20;
        pending = sounding = chord = isChord = strongOnset = false;
        fNow = fRaw = slope = 0.0f; sameNote = false; miss = 0;
        f0 = period = 0.0f; clarity = 0.0f; candF = 0.0f; candCount = 0;
    }

    // la note en cours est finie (corde etouffee ou eteinte) : l'appelant l'a constate sur le niveau
    void endNote() { sounding = false; chord = false; candCount = 0; }

    Event push (float in, float gateAmp)
    {
        Event ev = none;
        const float a = std::abs (in);
        env = a > env ? a : env * relCoef;
        fastE = fastE * fastCoef + in * in * (1.0f - fastCoef);
        // energie, aigus ou plusieurs bandes au-dessus de leur maximum des 45 ms precedentes
        // (plus long que la periode de la corde la plus grave : une corde grave qui sonne ne declenche pas)
        const float h = hfHp.process (in);
        hfE += (h * h - hfE) * hfCoef;
        hfBlock = std::max (hfBlock, hfE); enBlock = std::max (enBlock, fastE);
        if (++hfCount >= hfLen)
        {
            hfCount = 0;
            for (int k = recent + 1; k > 0; --k) { hfHist[k] = hfHist[k - 1]; enHist[k] = enHist[k - 1]; }
            hfHist[0] = hfBlock; hfBlock = hfE; enHist[0] = enBlock; enBlock = fastE;
            hfPrev = enPrev = 0.0f;
            for (int k = 1; k <= recent; ++k) { hfPrev = std::max (hfPrev, hfHist[k]); enPrev = std::max (enPrev, enHist[k]); }
            picks.floorE = std::max (gateAmp * gateAmp * 0.5f, enPrev * 2.0e-4f);
        }
        const bool energyOnset = fastE > 1.7f * enPrev + gateAmp * gateAmp * 0.05f;
        const bool brightOnset = hfE > 2.0f * hfPrev + std::max (gateAmp * gateAmp * 0.02f, enPrev * 1.0e-4f);
        const bool bandsOnset  = picks.process (in);
        if (brightOnset || bandsOnset) hfAge = 0; else if (hfAge < (1 << 28)) ++hfAge;
        if (onsetAge < (1 << 28)) ++onsetAge;
        if ((energyOnset || brightOnset || bandsOnset) && env > gateAmp && onsetAge > (int) (0.045 * fs))
        {
            pending = true; onsetAge = 0; candCount = chordCount = 0;
            strongOnset = (energyOnset && (! chord || hfAge < (int) (0.008 * fs))) || ! sounding;
            sinceOnset = (int) (0.004f * fsd);                       // l'attaque a commence ~4 ms avant d'etre reconnue
            ev = strongOnset ? attack : none;
        }
        else if (pending && ! strongOnset && energyOnset && (! chord || hfAge < (int) (0.008 * fs)) && onsetAge < (int) (0.015 * fs)) { strongOnset = true; ev = attack; }

        float y = hp.process (in);
        for (auto& f : lp) y = f.process (y);
        if (++decCount < decim) return ev;
        decCount = 0;
        ring[writePos] = y;
        writePos = (writePos + 1) & (ringSize - 1);
        if (sinceOnset < (1 << 24)) ++sinceOnset;
        if (++hopCount < hop) return ev;
        hopCount = 0;
        ++frame;
        if (env < gateAmp * 0.4f) { if (pending && onsetAge > (int) (0.05 * fs)) { pending = false; return noPitch; } return ev; }
        if (pending) { const Event e = analysePending(); return e != none ? e : ev; }
        if (sounding && (motion > 0.0f || (frame & 1) == 0)) { const Event e = analyseHeld(); return e != none ? e : ev; }
        return ev;
    }

    float f0 = 0.0f;               // hauteur de la note (Hz), suivie en continu
    float fNow = 0.0f;             // hauteur a l'instant present : retard de la fenetre d'analyse compense (tires, vibrato, tige)
    float motion = 0.0f;           // 0 = note droite, 1 = tire, vibrato ou tige en cours
    bool  sameNote = false;        // dernier noteOn : meme note rejouee (tremolo au mediator)
    float secondsSinceOnset() const { return (float) onsetAge / (float) fs; }
    bool  chord = false;           // accord : f0 = sa note la plus grave
    float clarity = 0.0f;
    float fsd = 8000.0f;
    bool  isPending() const { return pending; }

private:
    static constexpr int hop = 16;                                    // une analyse toutes les 2 ms apres une attaque, 4 ms ensuite
    static constexpr int maxLag = 480;
    float at (int back) const { return ring[(writePos - 1 - back) & (ringSize - 1)]; }
    float rd (float p) const { const int i = (int) p; const float f = p - (float) i; const float a = at (i); return a + f * (at (i + 1) - a); }
    static float semis (float a, float b) { return 12.0f * std::log2 (a / b); }

    // ------------------------------------------------------------------ apres une attaque : trouver la nouvelle hauteur
    Event analysePending()
    {
        float f = 0.0f, clar = 0.0f;
        const float ms = (float) sinceOnset / fsd * 1000.0f;
        // accord ou note tenue dont seules les cordes battent entre elles (pas de coup de mediator, energie stable)
        if (sounding && ! strongOnset && ms > 24.0f)
        {
            float coh, ref, ratio; continuity (coh, ref, ratio);
            if (ratio < 1.12f && (chord || coh > ref - 0.03f) && ratio > 0.25f) { pending = false; return resumed; }
        }
        const bool ok = detect (f, clar, sinceOnset + 16, 0.0f);
        bool asChord = isChord;
        // une corde deja jouee sonne encore : root + quinte peut etre l'ancienne note plus la nouvelle, et non un accord
        if (ok && asChord && sounding && ! chord)
        {
            const float T = fsd / f, d = semis (f0, f);
            for (float r : { 2.0f / 3.0f, 0.5f, 1.0f })
            {
                if (std::abs (12.0f * std::log2 (r) + d) < 0.5f) continue;           // c'est l'ancienne note elle-meme
                const bool related = std::abs (d) < 0.5f || std::abs (d - 7.0f) < 0.5f || std::abs (d - 12.0f) < 0.5f;
                if (related && oldContinues (fsd / f0, T * r)) { f = fsd / (T * r); asChord = false; clar = std::max (clar, 0.9f); break; }
            }
        }
        // hauteur incertaine : accord complet -> triple peigne (fondamentale, quinte, tierce ou autre note)
        const bool unsure = ! ok || (! asChord && clar < 0.92f);
        if (unsure && ms > 38.0f && (! sounding || chord || ms > 60.0f))
        {
            const float r = chordRoot (sinceOnset + 8);
            if (r > 0.0f && ! (ok && std::abs (semis (r, f)) < 0.6f))
            {
                chordCount = std::abs (semis (r, chordF)) < 0.6f ? chordCount + 1 : 1; chordF = r;
                if (chordCount >= 2) return confirm (r, true);
                return none;
            }
        }
        if (ok && clar >= (asChord ? 0.80f : 0.72f))
        {
            // la meme note est peut-etre rejouee : attendre de voir passer sa periode avant de conclure a une note plus aigue
            const float d = sounding ? semis (f, f0) : 0.0f;
            const bool maybeSame = sounding && period > 0.0f && period + 2.0f > (float) lastTop && d > 1.0f && std::abs (d - 12.0f * std::round (d / 12.0f)) < 0.5f;
            if (! maybeSame)
            {
                if (candCount > 0 && std::abs (semis (f, candF)) < 0.45f) ++candCount; else candCount = 1;
                candF = f;
                const int need = clar >= 0.93f ? 2 : (clar >= 0.87f ? 3 : (f < 150.0f ? 9 : 5));
                if (candCount >= need && (! asChord || ms > 34.0f)) return confirm (f, asChord);
            }
            return none;
        }
        // melange avec la corde precedente : la retirer (peigne a sa periode) et chercher la nouvelle note dans ce qui reste
        if (sounding && ! chord && ms > 24.0f)
        {
            float f2 = 0.0f, c2 = 0.0f;
            if (detect (f2, c2, sinceOnset + 8, period) && c2 > 0.86f && std::abs (semis (f2, f0)) > 0.8f)
            {
                if (candCount > 0 && std::abs (semis (f2, candF)) < 0.45f) ++candCount; else candCount = 1;
                candF = f2;
                if (candCount >= 3) return confirm (f2, false);
                return none;
            }
        }
        // rien de periodique : partiel le plus grave parmi les plus forts
        if (ms > 125.0f && (frame & 3) == 0)
        {
            const float r = bassOfChord (std::min (sinceOnset - (int) (0.010f * fsd), 1400));
            if (r > 0.0f) return confirm (r, true);
        }
        if (ms > 220.0f) { pending = false; sounding = false; return noPitch; }
        return none;
    }

    Event confirm (float f, bool asChord)
    {
        pending = false; candCount = 0;
        sameNote = false;
        if (sounding)
        {
            float coh, ref, ratio; continuity (coh, ref, ratio);
            sameNote = std::abs (semis (f, fNow > 0.0f ? fNow : f0)) < 0.9f || std::abs (semis (f, f0)) < 0.7f;
            // meme hauteur : corde rejouee, ou simple bruit de main ? (la vibration continue-t-elle sans rupture ?)
            if (std::abs (semis (f, f0)) < 0.7f) { if (ratio < 1.12f && coh > std::min (0.955f, ref - 0.03f)) return resumed; }
            else if (! strongOnset && ratio < 0.10f) return resumed;  // reste d'une corde etouffee : pas une nouvelle note
        }
        if (sameNote && std::abs (semis (f, f0)) < 0.4f) { fRaw = f0; miss = 0; }     // meme note rejouee : la hauteur etablie, plus precise que celle de l'attaque, est gardee
        else setPitch (f);
        chord = asChord; sounding = true;
        return noteOn;
    }

    // ------------------------------------------------------------------ note tenue : tire, vibrato, legato
    Event analyseHeld()
    {
        float f = 0.0f, clar = 0.0f;
        hopSec = (float) (std::clamp (frame - lastFrame, 1, 8) * hop) / fsd; lastFrame = frame;
        const bool ok = detect (f, clar, 1 << 24, 0.0f);
        clarity = clar;
        envHist[envPos] = env; const float before = envHist[(envPos + 32 - 20) & 31]; envPos = (envPos + 1) & 31;
        const bool dying = env < 0.45f * before;                      // la corde s'eteint : ce qui reste (ronflette, bruit de main) n'est pas une note
        if (! ok || isChord) { candCount = 0; ++miss; if (miss > 6) { fNow = f0; slope = 0.0f; } return none; }
        const float d = semis (f, f0);
        // tire, vibrato, tige : la hauteur bouge sans rupture d'une analyse a l'autre, meme tres vite (jusqu'a 1 demi-ton par analyse)
        const bool smooth = std::abs (semis (f, fRaw > 0.0f ? fRaw * std::pow (2.0f, slope * hopSec / 12.0f) : f0)) < 0.55f + 0.35f * (float) std::min (miss, 3);
        if (std::abs (d) < 0.8f || smooth)
        {
            candCount = 0;
            if (chord) return none;
            if (clar < (std::abs (slope) > 8.0f ? 0.55f : 0.78f)) { ++miss; return none; }
            // filtre position + vitesse (alpha-beta) : suit une hauteur qui bouge sans trainer, puis l'avance de l'age de la mesure
            const float dt = hopSec * (float) (1 + miss);
            fRaw *= std::pow (2.0f, slope * dt / 12.0f);
            const float r = semis (f, fRaw);
            fRaw *= std::pow (2.0f, 0.6f * r / 12.0f);
            slope = std::clamp (slope + 0.25f * r / dt, -160.0f, 160.0f);
            miss = 0;
            // la main bouge-t-elle ? (maintenu ~120 ms : les extremes d'un vibrato ne sont pas un arret)
            const float mv = std::clamp ((std::abs (slope) - 2.5f) / 5.0f, 0.0f, 1.0f);
            motion = std::max (mv, motion - dt / 0.12f);
            f0 += (f - f0) * (0.10f + 0.40f * motion); period = fsd / f0;
            const float ahead = fRaw * std::pow (2.0f, std::clamp (slope * (lastDelay + 0.0015f), -1.0f, 1.0f) / 12.0f);
            fNow = f0 + (ahead - f0) * motion;
            return none;
        }
        ++miss;
        if (dying || clar < (chord ? 0.95f : 0.90f)) { candCount = 0; return none; }
        // la moitie ou le double de la periode sont souvent la meme corde dont le timbre change : exiger davantage
        const float ad = std::abs (d);
        const bool harmonicJump = std::abs (ad - 12.0f) < 0.6f || std::abs (ad - 19.0f) < 0.6f || std::abs (ad - 24.0f) < 0.6f;
        if (candCount > 0 && std::abs (semis (f, candF)) < 0.5f) ++candCount; else candCount = 1;
        candF = f;
        // periode commune a deux cordes qui sonnent ensemble (sous-multiple exact de la note) : ce n'est pas une nouvelle note
        const float q = f0 / f;
        if (q > 1.9f && std::abs (q - std::round (q)) < 0.02f * q) { if (chord || candCount < 70) return none; }
        const int need = (harmonicJump ? 14 : 6) * (chord ? 4 : 1);
        if (candCount < need) return none;
        candCount = 0; setPitch (f); chord = false;
        return slurred;
    }

    void setPitch (float f) { f0 = fNow = fRaw = f; period = fsd / f; slope = 0.0f; motion = 1.0f; miss = 0; lastFrame = frame; }

    // ------------------------------------------------------------------ NSDF a fenetre par decalage
    float nsdfAt (int tau, int end) const
    {
        const int w = window (tau), i0 = end - w;
        if (i0 - tau < 0) return 0.0f;
        const float* p = lin + i0; const float* q = p - tau;
        float r[4] {}, m[4] {};
        int i = 0;
        for (; i + 4 <= w; i += 4)
            for (int k = 0; k < 4; ++k) { const float a = p[i + k], b = q[i + k]; r[k] += a * b; m[k] += a * a + b * b; }
        for (; i < w; ++i) { r[0] += p[i] * q[i]; m[0] += p[i] * p[i] + q[i] * q[i]; }
        const float mm = m[0] + m[1] + m[2] + m[3];
        return mm > 1.0e-14f ? 2.0f * (r[0] + r[1] + r[2] + r[3]) / mm : 0.0f;
    }
    int window (int tau) const { return std::max ((int) ((pending || chord ? 0.011f : 0.005f) * fsd), (int) ((float) tau * (pending || chord ? 0.8f : 0.7f))); }

    // comb > 0 : analyse de ce qui reste une fois retiree une corde de periode comb
    bool detect (float& f, float& clar, int avail, float comb)
    {
        if (comb > 0.0f) avail -= (int) comb + 2;
        const int tauMin = std::max (3, (int) std::floor (fsd / fMax));
        const int tauMax = std::min (maxLag - 2, (int) std::ceil (fsd / fMin));
        const int need = std::min (ringSize - 1, (int) ((float) tauMax * 1.8f) + 12 + (int) (0.011f * fsd));
        if (comb > 0.0f) for (int i = 0; i < need; ++i) lin[need - 1 - i] = at (i) - rd ((float) i + comb);
        else             for (int i = 0; i < need; ++i) lin[need - 1 - i] = at (i);
        int top = tauMax;
        nsdf[0] = 1.0f;
        int computed = 0;
        for (int tau = 1; tau <= tauMax + 1; ++tau)
        {
            if (window (tau) + tau > avail) { top = std::min (tauMax, tau - 2); break; }
            nsdf[tau] = nsdfAt (tau, need); computed = tau;
        }
        for (int tau = computed + 1; tau <= tauMax + 1; ++tau) nsdf[tau] = 0.0f;
        lastTop = top; isChord = false;
        if (top < tauMin + 2) return false;

        int nKeys = 0, t = 1; float best = 0.0f;
        while (t <= top && nsdf[t] > 0.0f) ++t;
        while (t <= top)
        {
            while (t <= top && nsdf[t] <= 0.0f) ++t;
            int bi = -1; float bv = 0.0f;
            while (t <= top && nsdf[t] > 0.0f) { if (nsdf[t] > bv) { bv = nsdf[t]; bi = t; } ++t; }
            if (bi >= tauMin && (t <= top || top == tauMax) && nKeys < maxKeys)
            {
                if (bi < 90) bv = std::max (bv, nsdfFrac (refine (bi), need));       // periodes courtes : maximum pris entre deux echantillons
                keys[nKeys] = bi; keyV[nKeys++] = bv; best = std::max (best, bv);
            }
        }
        if (nKeys == 0 || best < 0.3f) return false;
        int sel = keys[0]; clar = keyV[0];
        for (int i = 0; i < nKeys; ++i) if (keyV[i] >= best * std::clamp (0.88f + 0.00625f * (float) (keys[i] - 28), 0.88f, 0.955f)) {      // medium / aigu : la fondamentale n'y est jamais faible
                 sel = keys[i]; clar = keyV[i]; break; }
        // fondamentale faible des cordes graves : periode double ou triple nettement plus coherente
        if (clar < 0.90f)
            for (int mult = 2; mult <= 3; ++mult)
            {
                const int c = sel * mult;
                if (c + 3 > top) break;
                int ci = c; float cv = nsdf[c];
                for (int d = -3; d <= 3; ++d) if (nsdf[c + d] > cv) { cv = nsdf[c + d]; ci = c + d; }
                if (cv > 0.85f && cv > clar + 0.10f) { sel = ci; clar = cv; break; }
            }
        float T = refine (sel); int span = sel;
        // precision : la meme note vue sur 2, 4, 8 periodes (erreur divisee d'autant)
        for (int m = 2; m <= 8; m *= 2)
        {
            const int c = (int) std::lround (T * (float) m);
            if (c + 2 > top || (! pending && motion > 0.0f && (float) c > 0.005f * fsd)) break;     // main qui bouge : mesure courte, donc recente
            int ci = c; for (int d = -1; d <= 1; ++d) if (nsdf[c + d] > nsdf[ci]) ci = c + d;
            if (nsdf[ci] < (pending ? 0.85f : 0.965f) * clar || nsdf[ci] < nsdf[ci - 1] || nsdf[ci] < nsdf[ci + 1]) break;
            T = refine (ci) / (float) m; span = ci;
        }
        lastDelay = 0.5f * (float) (window (span) + span) / fsd;      // age moyen de la mesure

        // power chord (fondamentale + quinte, avec ou sans octave)
        if (comb <= 0.0f && (clar < 0.95f || 2.0f * T < fsd / fMin))
        {
            float bestR = 1.0f, bestT = 0.0f;
            const float half = T * 0.5f;                              // la periode commune d'une quinte est celle de l'octave du dessous
            if (half >= (float) tauMin && clar > 0.70f && subharmonicOnly (T, avail, clar)) { bestR = 0.08f; bestT = half; }
            else if (half >= (float) tauMin)
            {
                const float r = chordResidue (half, avail);
                const float tol = 0.5f * (1.0f - std::min (1.0f, clar));
                if (r < 0.7f * tol + 0.035f) { bestR = r; bestT = half; }
                else if (T > fsd / 90.0f)                             // accord de trois notes et plus : sa periode commune est encore plus grave
                    for (float div : { 0.5f, 0.25f })
                        for (float th : thirds)
                            if (bestT <= 0.0f && T * div >= (float) tauMin && tripleResidue (T * div, th, avail) < 0.8f * tol + 0.02f) { bestR = 0.06f; bestT = T * div; }
            }
            if (bestT <= 0.0f && clar < 0.93f)
            {
                float t0 = (float) tauMax * 0.985f;
                for (int i = 0; i < 64 && t0 > fsd / 500.0f; ++i, t0 *= 0.971532f)    // quarts de ton
                { const float r = chordResidue (t0, avail); if (r < bestR) { bestR = r; bestT = t0; } }
                if (! (bestR < 0.13f && bestR < 0.35f * (1.0f - clar))) bestT = 0.0f;
                else
                    for (float d : { -0.014f, -0.007f, 0.007f, 0.014f }) { const float r = chordResidue (bestT * (1.0f + d), avail); if (r < bestR) { bestR = r; bestT *= 1.0f + d; } }
            }
            if (bestT > 0.0f)
                switch (chordKind (bestT, avail))
                {
                    case 1: bestT *= 0.5f; break;                     // quarte (quinte renversee) : la fondamentale est l'octave du dessus
                    case 2: bestT = 0.0f; break;                      // une seule note : la periode deja trouvee est la bonne
                    default: break;
                }
            if (bestT > 0.0f) { isChord = true; T = bestT; clar = std::max (clar, 1.0f - bestR); }
        }
        f = fsd / T;
        return f >= fMin && f <= fMax;
    }

    float nsdfFrac (float tau, int end) const                          // decalage fractionnaire (interpolation cubique)
    {
        const int w = window ((int) tau + 1), it = (int) tau; const float fr = tau - (float) it;
        if (end - w - it - 3 < 0) return 0.0f;
        // y(t - tau) entre t - it - 1 et t - it
        const float c0 = -fr * (fr - 1.0f) * (fr - 2.0f) / 6.0f, c1 = (fr + 1.0f) * (fr - 1.0f) * (fr - 2.0f) / 2.0f,
                    c2 = -(fr + 1.0f) * fr * (fr - 2.0f) / 2.0f, c3 = (fr + 1.0f) * fr * (fr - 1.0f) / 6.0f;
        float r = 0, m = 0;
        for (int i = end - w; i < end; ++i)
        {
            const float* q = lin + i - it; const float a = lin[i];
            const float b = (it > 0 ? c0 * q[1] : 0.0f) + c1 * q[0] + c2 * q[-1] + c3 * q[-2];
            r += a * b; m += a * a + b * b;
        }
        return m > 1.0e-14f ? 2.0f * r / m : 0.0f;
    }
    float refine (int t) const
    {
        const float a = nsdf[t - 1], b = nsdf[t], c = nsdf[t + 1], den = a - 2.0f * b + c;
        return (float) t + (std::abs (den) > 1.0e-9f ? std::clamp (0.5f * (a - c) / den, -0.5f, 0.5f) : 0.0f);
    }

    // energie restante apres deux peignes (periodes de la fondamentale et de la quinte), rapportee a l'attendu sans correlation
    float chordResidue (float T, int avail) const
    {
        const float q = T * 2.0f / 3.0f; const int w = std::max ((int) (0.010f * fsd), (int) (0.6f * T));
        if (w + (int) (T + q) + 3 > std::min (avail, ringSize - 4)) return 2.0f;
        float e = 0, m = 0;
        for (int i = 0; i < w; ++i)
        {
            const float a = at (i), b = rd ((float) i + T), c = rd ((float) i + q), d = rd ((float) i + T + q), y = a - b - c + d;
            e += y * y; m += a * a + b * b + c * c + d * d;
        }
        return m > 1.0e-14f ? e / m : 1.0f;
    }

    float lineMag (float per, int n) const                            // raie de periode per sur les n derniers echantillons
    {
        const float w = 6.2831853f / per, c = 2.0f * std::cos (w); float s1 = 0, s2 = 0;
        for (int i = 0; i < n; ++i) { const float s0 = at (n - 1 - i) + c * s1 - s2; s2 = s1; s1 = s0; }
        return std::sqrt (std::max (0.0f, s1 * s1 + s2 * s2 - c * s1 * s2));
    }
    // composantes 1/T, 1,5/T et 2/T (orthogonales sur deux periodes) : 0 = accord, 1 = pas de fondamentale en 1/T, 2 = la « quinte » est seule
    int chordKind (float T, int avail) const
    {
        const int n = (int) std::lround (2.0f * T);
        if (n + 2 > avail) return 0;
        const float m1 = lineMag (T, n), m15 = lineMag (T * 0.667420f, n), m2 = lineMag (T * 0.5f, n);
        if (std::max (m1, m2) < 0.15f * m15) return 2;
        return m1 < 0.17f * std::max (m2, m15) ? 1 : 0;
    }
    // T n'est que la periode commune d'un accord (rapports 2:3:4:5:6) : pas de fondamentale en 1/T (ni de 7e raie si la periode est nette)
    bool subharmonicOnly (float T, int avail, float clar) const
    {
        const int n = (int) std::lround (T) * (2.0f * T + 2.0f < (float) avail ? 2 : 1);
        if (n + 2 > avail || T < fsd / 220.0f) return false;
        const float m1 = lineMag (T, n), m2 = lineMag (T / 2.0f, n), m3 = lineMag (T / 3.0f, n), m7 = lineMag (T / 7.0f, n), mx = std::max (m2, m3);
        const float mAll = std::max ({ mx, lineMag (T / 4.0f, n), lineMag (T / 5.0f, n), lineMag (T / 6.0f, n) });
        if (m1 < 0.07f * mAll) return true;
        return m2 > 0.10f * mx && m3 > 0.10f * mx && m1 < 0.10f * mx && m7 < (clar < 0.92f ? 0.45f : 0.09f) * mx;
    }
    // accord de trois notes et plus : fondamentale, quinte et une troisieme note (tierce, quarte, septieme, neuvieme) retirees ensemble
    static constexpr float thirds[5] = { 0.793701f, 0.840896f, 0.749154f, 0.561231f, 0.890899f };     // +4, +3, +5, +10, +2 demi-tons
    float tripleResidue (float t0, float th, int avail) const
    {
        const float q = t0 * 0.667420f, u = t0 * th;
        const int w = std::max ((int) (0.012f * fsd), (int) (0.5f * t0));
        if ((float) w + t0 + q + u + 4.0f > (float) std::min (avail, ringSize - 8)) return 2.0f;
        float e = 0, m = 0;
        for (int n = 0; n < w; n += 2)
        {
            const float x = (float) n, s0 = at (n), s1 = rd (x + t0), s2 = rd (x + q), s3 = rd (x + u), s4 = rd (x + q + t0), s5 = rd (x + u + t0), s6 = rd (x + q + u), s7 = rd (x + t0 + q + u);
            const float y = s0 - s1 - s2 - s3 + s4 + s5 + s6 - s7;
            e += y * y; m += s0 * s0 + s1 * s1 + s2 * s2 + s3 * s3 + s4 * s4 + s5 * s5 + s6 * s6 + s7 * s7;
        }
        return m > 1.0e-14f ? e / m : 1.0f;
    }
    float chordRoot (int avail) const
    {
        float bestR = 1.0f, bestT = 0.0f, t0 = fsd / 440.0f;
        for (int i = 0; i < 86 && t0 < fsd / fMin; ++i, t0 *= 1.029302f)              // quarts de ton, de l'aigu vers le grave
            for (float th : thirds)
            {
                const float r = tripleResidue (t0, th, avail);
                if (r < 0.7f * bestR) { bestR = r; bestT = t0; }      // a qualite voisine, la fondamentale la plus aigue (jamais l'octave du dessous)
            }
        return bestR < 0.10f ? fsd / bestT : 0.0f;
    }

    // une fois la nouvelle note (periode Tn) retiree, l'ancienne corde (periode To) traverse-t-elle l'attaque sans rupture ?
    bool oldContinues (float To, float Tn) const
    {
        const int L = std::max (12, (int) (0.6f * To)), b0 = sinceOnset - 1 - (int) Tn - 8;
        if (b0 - L < 0) return false;
        const float k = std::ceil (((float) L + Tn + 16.0f) / To) * To;                // meme phase, entierement avant l'attaque
        if ((float) b0 + k + Tn + 4.0f > (float) ringSize) return false;
        float r = 0, m = 0;
        for (int i = 0; i < L; ++i)
        {
            const float p = (float) (b0 - i), a = rd (p) - rd (p + Tn), b = rd (p + k) - rd (p + k + Tn);
            r += a * b; m += a * a + b * b;
        }
        return m > 1.0e-14f && 2.0f * r / m > 0.45f;
    }

    // ce qui suit l'attaque ressemble-t-il a la vibration d'avant (coh), autant que d'habitude (ref : ressemblance entre deux periodes
    // d'avant l'attaque), et avec quelle energie (ratio apres / avant) ?
    void continuity (float& coh, float& ref, float& ratio) const
    {
        const float T = fsd / std::max (fMin, f0);
        const int S = std::min (sinceOnset + 6, 1600), P = std::max (8, (int) T), L = std::min (std::max (P, (int) (0.010f * fsd)), S);
        auto corr = [&] (int from, float lag)
        {
            float r = 0, m = 0;
            for (int i = 0; i < L; ++i) { const float a = at (from - 1 - i), b = rd ((float) (from - 1 - i) + lag); r += a * b; m += a * a + b * b; }
            return m > 1.0e-14f ? 2.0f * r / m : 0.0f;
        };
        coh = ref = 0.0f;
        const float k = std::ceil ((float) L / T) * T;
        for (float adj : { 0.99f, 1.0f, 1.01f }) { coh = std::max (coh, corr (S, k * adj)); ref = std::max (ref, corr (S + L, k * adj)); }
        const int E = std::max (P, (int) (0.012f * fsd));
        float e1 = 0, e0 = 0;
        for (int i = 0; i < E; ++i) { const float a = at (i), b = at (S + i); e1 += a * a; e0 += b * b; }
        ratio = (e1 + 1.0e-14f) / (e0 + 1.0e-14f);
    }

    // accord complet : analyse par quarts de ton des N derniers echantillons ; partiel le plus grave parmi les plus forts
    float bassOfChord (int N)
    {
        N = std::min (N, ringSize - 8);
        if (N < (int) (0.05f * fsd)) return 0.0f;
        float mx = 0.0f;
        const float dw = 6.2831853f / (float) (N - 1);
        // fenetre de Hann appliquee une fois, puis Goertzel par quart de ton
        const float cd = std::cos (dw), sd = std::sin (dw); float cw = 1.0f, sw = 0.0f;
        for (int i = 0; i < N; ++i) { lin[i] = at (N - 1 - i) * (0.5f - 0.5f * cw); const float c2 = cw * cd - sw * sd; sw = sw * cd + cw * sd; cw = c2; }
        for (int k = 0; k < gridN; ++k)
        {
            const float w = 6.2831853f * gridHz (k) / fsd, c = 2.0f * std::cos (w); float s1 = 0, s2 = 0;
            for (int i = 0; i < N; ++i) { const float s0 = lin[i] + c * s1 - s2; s2 = s1; s1 = s0; }
            grid[k] = std::sqrt (std::max (0.0f, s1 * s1 + s2 * s2 - c * s1 * s2)); mx = std::max (mx, grid[k]);
        }
        if (mx * 4.0f / (float) N < 1.0e-5f) return 0.0f;
        for (int k = 2; k < gridN - 2; ++k)
        {
            const float g = grid[k];
            if (g < 0.22f * mx || g < grid[k - 1] || g < grid[k + 1] || g < 1.15f * std::min (grid[k - 2], grid[k + 2])) continue;
            const float a = std::log (grid[k - 1] + 1e-12f), b = std::log (g), c = std::log (grid[k + 1] + 1e-12f), den = a - 2 * b + c;
            const float off = std::abs (den) > 1e-9f ? std::clamp (0.5f * (a - c) / den, -0.5f, 0.5f) : 0.0f;
            return gridHz (k) * std::pow (2.0f, off / 24.0f);
        }
        return 0.0f;
    }
    static constexpr int gridN = 112;                                 // 30 Hz a 740 Hz par quarts de ton
    static float gridHz (int k) { return 30.0f * std::pow (2.0f, (float) k / 24.0f); }

    double fs = 48000.0;
    PickDetector picks;
    TrackBiquad hp, hfHp, lp[3];
    static constexpr int recent = 18;                                 // x 2,5 ms = 45 ms
    float hfHist[recent + 2] {}, enHist[recent + 2] {}, hfE = 0, hfBlock = 0, hfPrev = 0, enPrev = 0, enBlock = 0;
    float env = 0, fastE = 0, fastCoef = 0.99f, relCoef = 0.999f, hfCoef = 0.01f;
    int   hfLen = 120, hfCount = 0, decim = 6, decCount = 0, hopCount = 0, writePos = 0, frame = 0;
    int   hfAge = 1 << 20, onsetAge = 1 << 20, sinceOnset = 1 << 20, lastTop = 0, candCount = 0;
    bool  pending = false, sounding = false, isChord = false, strongOnset = false;
    int   chordCount = 0, miss = 0, lastFrame = 0;
    float fRaw = 0.0f, slope = 0.0f, lastDelay = 0.0f, hopSec = 0.004f;
    float period = 0.0f, candF = 0.0f, chordF = 1.0f, envHist[32] {};
    int   envPos = 0;
    float ring[ringSize] {}, lin[ringSize] {}, nsdf[maxLag + 4] {}, grid[gridN] {};
    static constexpr int maxKeys = 64;
    int   keys[maxKeys] {};
    float keyV[maxKeys] {};
};
} // namespace freakout
