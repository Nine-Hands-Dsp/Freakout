#pragma once
// =====================================================================================================
// FREAKOUT (NINE HANDS | DSP) - moteur de larsen « naturel » (d'apres le fonctionnement de la DigiTech FreqOut)
//
// Principe (aucun schema publie : pedale entierement numerique, reproduite d'apres le manuel et les tests) :
//   1. NoteTracker.h trouve chaque note des son attaque (~20 ms dans les mediums), de 25 Hz a 1,6 kHz, accords compris
//      (comme la pedale, c'est alors la note la plus grave qui larsene) ;
//   2. choix de l'harmonique selon TYPE : SUB (octave en dessous), 1ST (unisson), 2ND, 3RD, 5TH (5 x la frequence),
//      NAT LOW / NAT HI (partiel « gagnant » selon l'attaque, le micro, la tonalite et la distance a l'ampli ; il redescend
//      quand la note vieillit) ;
//   3. un oscillateur verrouille en phase (PLL sur le signal analytique du partiel isole) reprend exactement le
//      partiel de la corde (vibrato, tire, inharmonicite) puis le fait « gonfler » de facon exponentielle
//      (croissance lineaire en dB, saturation douce en haut) : c'est le partiel qui se met a larsener ;
//   4. ONSET = temps pour atteindre la pleine intensite, GAIN = niveau du larsen (relatif a l'attaque de la note),
//      PROXIMITY = distance guitare / ampli : gain de la boucle, donc vitesse de montee, intensite et harmonique ;
//      trop loin, le gain de boucle passe sous 1 et le larsen s'eteint, comme devant un vrai ampli ;
//   5. le larsen tient tant que la corde vibre ; corde etouffee ou nouvelle note -> il retombe et se reconstruit ;
//      un bruit de main ou de frette ne le coupe pas.
// Aucune allocation, aucun verrou dans process() ; tout est dimensionne dans prepare().
// =====================================================================================================
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>
#include <algorithm>
#include <atomic>
#include "NoteTracker.h"

namespace freakout
{
constexpr float pi = 3.14159265358979f;
constexpr float twoPi = 6.28318530717959f;

inline float dbToLin (float db) { return std::pow (10.0f, db * 0.05f); }
inline float linToDb (float l)  { return 20.0f * std::log10 (std::max (l, 1.0e-9f)); }
inline float wrapPi (float a)
{
    while (a >  pi) a -= twoPi;
    while (a < -pi) a += twoPi;
    return a;
}

enum Type { sub = 0, first, second, third, fifth, natLow, natHigh, numTypes };
inline const char* typeName (int t)
{
    static const char* n[numTypes] = { "SUB", "1ST", "2ND", "3RD", "5TH", "NAT LOW", "NAT HI" };
    return n[std::clamp (t, 0, numTypes - 1)];
}

struct Params
{
    float gain  = 0.5f;     // 0..1 (potard, 12 h = 0.5)
    float onset = 0.5f;     // 0..1
    int   type  = natHigh;
    bool  dry   = true;     // DRY ON : la guitare reste ; OFF : larsen seul (effet « EBow »)
    bool  active = true;    // effet enclenche (footswitch)
    int   sensitivity = 1;  // 0 = basse, 1 = normale, 2 = haute (seuil de declenchement)
    float proximity = 1.0f; // 1 = tout pres de l'ampli (reglages des potards), 0 = loin : le larsen s'eteint
    bool  momentary = false;// MOMENTARY ON + DRY OFF : le signal sec ne passe jamais, meme footswitch relache (manuel)
};

//------------------------------------------------------------------------------------------------------
// petits filtres
//------------------------------------------------------------------------------------------------------
struct Biquad
{
    float b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
    void lowpass (float fs, float f, float q)
    {
        const float w = twoPi * f / fs, c = std::cos (w), al = std::sin (w) / (2.0f * q), a0 = 1.0f + al;
        b0 = (1.0f - c) * 0.5f / a0; b1 = (1.0f - c) / a0; b2 = b0; a1 = -2.0f * c / a0; a2 = (1.0f - al) / a0;
    }
    void highpass (float fs, float f, float q)
    {
        const float w = twoPi * f / fs, c = std::cos (w), al = std::sin (w) / (2.0f * q), a0 = 1.0f + al;
        b0 = (1.0f + c) * 0.5f / a0; b1 = -(1.0f + c) / a0; b2 = b0; a1 = -2.0f * c / a0; a2 = (1.0f - al) / a0;
    }
    void reset() { z1 = z2 = 0; }
    float process (float x)
    {
        const float y = b0 * x + z1;
        z1 = b1 * x - a1 * y + z2;
        z2 = b2 * x - a2 * y;
        return y;
    }
};

// filtre d'etat (TPT) : passe-bande a gain unite au centre, frequence modifiable sans clic
struct SVF
{
    float g = 0.1f, k = 0.1f, a1 = 0, a2 = 0, a3 = 0, ic1 = 0, ic2 = 0;
    void set (float fs, float f, float q)
    {
        f = std::clamp (f, 5.0f, fs * 0.45f);
        g = std::tan (pi * f / fs); k = 1.0f / q;
        a1 = 1.0f / (1.0f + g * (g + k)); a2 = g * a1; a3 = g * a2;
    }
    void reset() { ic1 = ic2 = 0; }
    float bandpass (float x)
    {
        const float v3 = x - ic2, v1 = a1 * ic1 + a2 * v3, v2 = ic2 + a2 * ic1 + a3 * v3;
        ic1 = 2.0f * v1 - ic1; ic2 = 2.0f * v2 - ic2;
        return v1 * k;            // gain unite au centre
    }
};

// paire de filtres passe-tout en quadrature (Olli Niemitalo) : 90 degres +/- 0,7 de 25 Hz a 20 kHz
struct Hilbert
{
    static constexpr double cI[4] = { 0.4021921162426, 0.8561710882420, 0.9722909545651, 0.9952884791278 };
    static constexpr double cQ[4] = { 0.6923878,       0.9360654322959, 0.9882295226860, 0.9987488452737 };
    float xi[4][2] {}, yi[4][2] {}, xq[4][2] {}, yq[4][2] {}, qDelay = 0;
    void reset() { std::memset (this, 0, sizeof (*this)); }
    void process (float x, float& outI, float& outQ)
    {
        float vi = x, vq = x;
        for (int s = 0; s < 4; ++s)
        {
            const float ai = (float) (cI[s] * cI[s]), aq = (float) (cQ[s] * cQ[s]);
            const float yI = ai * (vi + yi[s][1]) - xi[s][1];
            xi[s][1] = xi[s][0]; xi[s][0] = vi; yi[s][1] = yi[s][0]; yi[s][0] = yI; vi = yI;
            const float yQ = aq * (vq + yq[s][1]) - xq[s][1];
            xq[s][1] = xq[s][0]; xq[s][0] = vq; yq[s][1] = yq[s][0]; yq[s][0] = yQ; vq = yQ;
        }
        outI = vi;
        outQ = qDelay; qDelay = vq;      // branche Q retardee d'un echantillon
    }
    // dephasage de la branche I a la pulsation w (rad / echantillon) : sert a remettre l'oscillateur en phase avec le sec
    static float phaseI (float w)
    {
        double re = 1.0, im = 0.0;
        const double c2 = std::cos (2.0 * w), s2 = -std::sin (2.0 * w);      // z^-2
        for (double c : cI)
        {
            const double a = c * c;
            const double nr = a - c2, ni = -s2;          // a - z^-2
            const double dr = 1.0 - a * c2, di = -a * s2; // 1 - a z^-2
            const double den = dr * dr + di * di;
            const double hr = (nr * dr + ni * di) / den, hi = (ni * dr - nr * di) / den;
            const double tr = re * hr - im * hi, ti = re * hi + im * hr;
            re = tr; im = ti;
        }
        return (float) std::atan2 (im, re);
    }
};

// bruit lisse (micro-respiration du larsen)
struct SmoothNoise
{
    uint32_t s = 12345u;
    float a = 0, b = 0, t = 0, rate = 0.0001f;
    float rnd() { s = s * 1664525u + 1013904223u; return (float) ((s >> 8) & 0xFFFF) / 32768.0f - 1.0f; }
    void init (float fs, float hz, uint32_t seed) { s = seed; rate = hz / fs; a = rnd(); b = rnd(); t = 0; }
    float next()
    {
        t += rate;
        if (t >= 1.0f) { t -= 1.0f; a = b; b = rnd(); }
        const float u = t * t * (3.0f - 2.0f * t);
        return a + (b - a) * u;
    }
};

//------------------------------------------------------------------------------------------------------
// Partiels de la corde (modes naturels) : anneau a ~24 kHz, Goertzel fenetre de Hann sur ~43 ms, jusqu'a 8 kHz
//------------------------------------------------------------------------------------------------------
struct PartialMeter
{
    static constexpr int ringSize = 2048, N = 1024;
    void prepare (float fs_)
    {
        decim = std::max (1, (int) std::floor (fs_ / 22000.0f)); fsd = fs_ / (float) decim;
        aa1.lowpass (fs_, std::min (9000.0f, fsd * 0.42f), 0.54f); aa2.lowpass (fs_, std::min (9000.0f, fsd * 0.42f), 1.31f);
        for (int i = 0; i < N; ++i) hann[i] = 0.5f - 0.5f * std::cos (twoPi * (float) i / (float) (N - 1));
        reset();
    }
    void reset() { aa1.reset(); aa2.reset(); std::memset (ring, 0, sizeof (ring)); pos = cnt = 0; }
    void push (float x) { const float y = aa2.process (aa1.process (x)); if (++cnt >= decim) { cnt = 0; ring[pos] = y; pos = (pos + 1) & (ringSize - 1); } }
    float amp (float hz) const
    {
        if (hz <= 0.0f || hz >= fsd * 0.42f) return 0.0f;
        const float w = twoPi * hz / fsd, c = 2.0f * std::cos (w); float s1 = 0, s2 = 0;
        for (int i = 0; i < N; ++i) { const float s0 = ring[(pos - N + i) & (ringSize - 1)] * hann[i] + c * s1 - s2; s2 = s1; s1 = s0; }
        return 4.0f * std::sqrt (std::max (0.0f, s1 * s1 + s2 * s2 - c * s1 * s2)) / (float) N;
    }
    Biquad aa1, aa2; float ring[ringSize] {}, hann[N] {}, fsd = 24000.0f; int pos = 0, cnt = 0, decim = 2;
};

//------------------------------------------------------------------------------------------------------
// Voix de larsen : oscillateur verrouille sur un partiel de la corde, enveloppe de « floraison »
//------------------------------------------------------------------------------------------------------
struct Voice
{
    enum Stage { idle, bloom, release };
    Stage stage = idle;
    float fs = 48000.0f;
    float lockHz = 220.0f;        // frequence du partiel suivi
    float ratio = 1.0f;           // frequence de sortie / partiel suivi (0,5 pour SUB)
    int   harmonic = 1;           // harmonique de la note (affichage, mode naturel)
    float wNom = 0.0f, integ = 0.0f, theta = 0.0f, phi = 0.0f, psi = 0.0f;
    float mag = 0.0f;             // amplitude lissee du partiel dans la corde
    float levelDb = -40.0f;       // floraison : niveau virtuel (dB), monte lineairement jusqu'a +6 dB
    float rateDb = 50.0f;         // dB / s
    float out = 0.0f;             // amplitude effective (lineaire, 0..~1 x cible)
    float relCoef = 0.999f, relGain = 1.0f;
    float bandQ = 10.0f;
    int   ctrl = 0;
    SVF bp;
    Hilbert hil;
    SmoothNoise flutter, drift;

    void start (float hz, float r, int h, float startDb, float rate, uint32_t seed, bool chord)
    {
        lockHz = hz; ratio = r; harmonic = h;
        stage = bloom; levelDb = startDb; rateDb = rate;
        relGain = 1.0f; integ = 0.0f;
        wNom = wTarget = twoPi * lockHz / fs;
        glideCoef = 1.0f - std::exp (-1.0f / (0.022f * fs));
        spacing = lockHz / (float) std::max (1, h); inChord = chord;
        follow (1.0f);
        bp.reset(); hil.reset(); bp.set (fs, lockHz, bandQ);
        psi = Hilbert::phaseI (wNom);
        mag = 0.0f; ctrl = 0;
        theta = 0.0f; phi = 0.0f; primed = false; slip = 0.0f; slipCoef = std::exp (-1.0f / (0.060f * fs));
        fadeIn = 0.0f; age = 0;
        fadeStep = 1.0f / (0.025f * fs);         // entree en fondu (25 ms) : jamais de clic, meme quand la voix part fort
        flutter.init (fs, 2.6f, seed * 7u + 3u);
        drift.init (fs, 0.7f, seed * 13u + 11u);
    }
    // suivi du capteur de hauteur : tires, vibrato, tige (3 ms) ou legato (22 ms) ; le reste (inharmonicite) est tenu par la PLL
    void retune (float hz, bool glide = false)
    {
        lockHz = hz;
        wTarget = twoPi * hz / fs;
        glideCoef = 1.0f - std::exp (-1.0f / ((glide ? 0.022f : 0.003f) * fs));
        if (glide) integ = 0.0f;
    }
    // note droite : filtre etroit, larsen pur et stable ; main qui bouge : filtre et PLL larges, aucun retard ; accord : partiels voisins ecartes
    void follow (float motion)
    {
        // corde grave : le filtre, forcement etroit, est en retard sur la main -> le capteur de hauteur mene, la PLL ne fait que confirmer
        lock = 1.0f - motion * std::clamp (1.25f - 0.0045f * spacing, 0.0f, 0.92f);
        const float width = inChord ? 7.0f : std::clamp ((0.20f + 0.20f * motion) * spacing, 8.0f, 30.0f + 60.0f * motion);
        bandQ = std::clamp (lockHz / width, 1.6f, 45.0f);
        pllW = twoPi * (inChord ? 10.0f : 12.0f + 16.0f * motion) / fs;
    }
    void repick() { slip = 1.0f; }                   // corde rejouee : sa phase saute, le larsen la rejoint en douceur
    void startRelease (float seconds)
    {
        if (stage == idle) return;
        const float c = std::exp (-1.0f / (std::max (0.005f, seconds) * fs));
        if (stage != release || c < relCoef) relCoef = c;
        stage = release;
    }

    // x : guitare (mono, filtree) ; target : amplitude du larsen a pleine intensite ; floorAmp : bruit de fond
    float process (float x, float target, float floorAmp, bool natural)
    {
        amp = 0.0f;
        if (stage == idle) return 0.0f;

        if (std::abs (wNom - wTarget) > 0.0f)
        {
            wNom += (wTarget - wNom) * glideCoef;
            if (std::abs (wTarget - wNom) < 1.0e-7f) wNom = wTarget;
        }
        // isole le partiel suivi et en tire la phase instantanee (signal analytique)
        if (++ctrl >= 32)
        {
            ctrl = 0;
            const float w = std::clamp (wNom + integ, wNom * 0.85f, wNom * 1.18f);
            bp.set (fs, w * fs / twoPi, bandQ);
            psi = Hilbert::phaseI (w);
        }
        const float b = bp.bandpass (x);
        float I, Q;
        hil.process (b, I, Q);
        const float m = std::sqrt (I * I + Q * Q);
        mag += (m - mag) * (m > mag ? 0.02f : 0.004f);

        // confiance du verrouillage : partiel bien au-dessus du bruit
        const float snr = mag / std::max (floorAmp, 1.0e-6f);
        const float conf = std::clamp ((snr - 2.0f) / 6.0f, 0.0f, 1.0f);
        const float thetaB = std::atan2 (Q, I) - psi;
        // calage initial de la phase sur le partiel (seulement pendant l'entree en fondu, ensuite la PLL corrige en douceur)
        ++age;
        if (! primed && conf > 0.4f && fadeIn <= 0.0f) { theta = thetaB; phi = theta * ratio; primed = true; }

        // PLL du 2e ordre (bande 12 a 28 Hz selon le mouvement, 10 Hz dans un accord) ; en roue libre quand le partiel disparait
        const float e = wrapPi (thetaB - theta);
        const float kp = 1.6f * pllW * lock, ki = 0.35f * pllW * pllW * lock * lock;
        slip *= slipCoef;
        const float pull = wNom * 0.020f * (1.0f - 0.88f * slip);     // jamais de miaulement quand la phase de la corde saute
        const float want = kp * e * conf, prop = std::clamp (want, -pull, pull);
        // l'integrale ne tient que l'ecart fixe (inharmonicite, accord) ; gelee quand la correction sature
        if (std::abs (want) <= pull) integ += ki * e * conf * (1.0f - slip);
        const float lim = wNom * (inChord ? 0.025f : 0.010f);
        integ = std::clamp (integ, -lim, lim);
        // micro-derive tres faible quand on est en roue libre (un vrai larsen n'est jamais fige)
        const float wander = (1.0f - conf) * wNom * 0.0012f * drift.next();
        const float w = wNom + integ + prop + wander;
        theta = wrapPi (theta + w);
        phi = wrapPi (phi + w * ratio);

        // floraison : croissance exponentielle (lineaire en dB) jusqu'a +6 dB virtuels, saturation douce
        if (stage == bloom)
        {
            levelDb = std::clamp (levelDb + rateDb / fs, -46.0f, 6.0f);     // rateDb < 0 : trop loin de l'ampli, le larsen s'eteint
            const float a = dbToLin (levelDb);
            out = std::tanh (a) * (1.0f / 0.9640276f);
        }
        else
        {
            relGain *= relCoef;
            if (relGain < 1.0e-4f) { stage = idle; out = 0.0f; return 0.0f; }
        }
        // l'entree en fondu attend le calage de phase (au plus 25 ms) : aucun saut de phase audible
        if (fadeIn < 1.0f && (primed || (float) age > 0.025f * fs)) fadeIn = std::min (1.0f, fadeIn + fadeStep);
        const float fi = fadeIn * fadeIn * (3.0f - 2.0f * fadeIn);
        const float lvl = out * relGain * fi;

        // timbre : quasi sinusoidal au debut, s'enrichit (2e / 3e harmoniques) quand le larsen sature
        const float sat = std::min (1.0f, out * out);
        // harmoniques coupees en douceur avant la moitie de la frequence d'echantillonnage : aucun repliement
        const float fOut = w * ratio / twoPi;
        const float k2 = std::clamp ((0.46f - 2.0f * fOut) * 14.0f, 0.0f, 1.0f), k3 = std::clamp ((0.46f - 3.0f * fOut) * 14.0f, 0.0f, 1.0f);
        const float c2 = (natural ? 0.12f : 0.09f) * sat, c3 = 0.05f * sat;
        const float co = std::cos (phi), si = std::sin (phi);
        const float co2 = 2.0f * co * co - 1.0f, si2 = 2.0f * si * co, co3 = co * co2 - si * si2, si3 = si * co2 + co * si2;
        float s = co + k2 * c2 * (co2 * 0.900447f - si2 * 0.434966f) + k3 * c3 * (co3 * 0.453596f - si3 * 0.891207f);
        s *= 1.0f / (1.0f + 0.6f * (c2 + c3));
        const float breath = 1.0f + 0.035f * flutter.next() * sat;
        amp = lvl * breath * target;
        return s * amp;
    }

    float progressDb() const    // niveau atteint par rapport a la pleine intensite (pour l'echelle de LED)
    {
        if (stage == idle) return -60.0f;
        return linToDb (std::max (out * relGain, 1.0e-6f));
    }
    float spacing = 100.0f, lock = 1.0f; bool inChord = false;
    float pllW = 0.0016f, slip = 0.0f, slipCoef = 0.9995f;
    float amp = 0.0f;             // amplitude de sortie en cours (limiteur commun)
    float rateMul = 1.0f;         // vitesse propre a cette voix (reprise apres un changement d'harmonique)
    bool primed = false;
    float fadeIn = 1.0f, fadeStep = 0.001f, wTarget = 0.0f, glideCoef = 0.001f;
    int age = 0;
};

//------------------------------------------------------------------------------------------------------
// Moteur complet
//------------------------------------------------------------------------------------------------------
class Engine
{
public:
    void prepare (double sampleRate, int /*numChannels*/)
    {
        fs = (float) sampleRate;
        tracker.prepare (sampleRate);
        partials.prepare (fs);
        inHp.highpass (fs, 22.0f, 0.707f);
        outHp.highpass (fs, 18.0f, 0.707f);
        for (auto& v : voices) { v.fs = fs; v.stage = Voice::idle; }
        rmsLen  = std::clamp ((int) std::round (0.02f * fs / 32.0f), 2, rmsMax);
        histLen = std::clamp ((int) std::ceil (0.2f * fs / 32.0f) + 2, 4, histMax);
        auto coef = [this] (float sec) { return 1.0f - std::exp (-1.0f / (sec * fs)); };
        kFastA = coef (0.0003f); kFastR = coef (0.030f);
        kSlowA = coef (0.005f);  kSlowR = coef (0.060f);
        kDuckDn = coef (0.008f); kDuckUp = coef (0.020f); kLimR = coef (0.050f);
        reset();
    }
    void reset()
    {
        tracker.reset(); partials.reset(); inHp.reset(); outHp.reset();
        for (auto& v : voices) v.stage = Voice::idle;
        envFast = envSlow = 0; notePeak = 0; noteAlive = false; noteAge = 0;
        std::fill (std::begin (rmsRing), std::end (rmsRing), 0.0f);
        std::fill (std::begin (rmsHist), std::end (rmsHist), 0.0f);
        rmsPos = histPos = ctrlCount = 0; rmsNow = blockEnergy = 0.0f;
        noteF0 = 0; dryGain = 1.0f; fbGain = 0.0f; targetSm = 0.0f; duck = duckTarget = 1.0f; limEnv = 0.0f;
        main = -1; natTimer = 0; dwell = 0; wasEngaged = false; engageKick = typeChanged = false; lastType = -1;
        meter.store (0.0f); shownHarmonic.store (0); shownHz.store (0.0f);
    }

    void process (float* const* io, int numCh, int n, const Params& p)
    {
        const float gateAmp = dbToLin (p.sensitivity == 0 ? -50.0f : (p.sensitivity == 2 ? -68.0f : -60.0f));
        // GAIN : niveau du larsen par rapport a l'attaque de la note (12 h ~ -4 dB, a fond +6 dB)
        const float prox = std::clamp (p.proximity, 0.0f, 1.0f), away = 1.0f - prox;
        const float gainLin = 2.0f * std::pow (std::clamp (p.gain, 0.0f, 1.0f), 1.6f) * dbToLin (-15.0f * away);
        // ONSET : 30 ms a 6 s pour atteindre la pleine intensite (12 h ~ 0,42 s), -40 dB -> +6 dB
        const float onsetSec = 0.03f * std::pow (200.0f, std::clamp (p.onset, 0.0f, 1.0f));
        const float loop = 1.0f - 1.55f * away;                     // gain de boucle : < 0 au-dela des deux tiers du recul, le larsen s'eteint
        const float rate = loop >= 0.0f ? loop * 46.0f / onsetSec : loop * std::clamp (46.0f / onsetSec, 40.0f, 160.0f);
        const bool engaged = p.active;
        const float fbTarget = engaged ? 1.0f : 0.0f;
        const float dryTarget = (p.dry || (! engaged && ! p.momentary)) ? 1.0f : 0.0f;
        const float smooth = 1.0f - std::exp (-1.0f / (0.012f * fs));
        const float smoothSlow = 1.0f - std::exp (-1.0f / (0.035f * fs));

        // mise en route / coupure du larsen
        if (engaged && ! wasEngaged) engageKick = true;
        if (! engaged && wasEngaged) for (auto& v : voices) v.startRelease (0.06f);
        wasEngaged = engaged;
        if (p.type != lastType && lastType >= 0 && engaged && noteAlive) typeChanged = true;
        lastType = p.type;

        for (int i = 0; i < n; ++i)
        {
            float xin = 0.0f;
            for (int c = 0; c < numCh; ++c) xin += io[c][i];
            xin /= (float) std::max (1, numCh);
            if (! (std::abs (xin) < 16.0f)) xin = 0.0f;              // valeur aberrante d'un plugin place avant : ignoree par l'analyse
            const float x = inHp.process (xin);

            blockEnergy += x * x;
            const float ax = std::abs (x);
            envFast += (ax - envFast) * (ax > envFast ? kFastA : kFastR);
            envSlow += (ax - envSlow) * (ax > envSlow ? kSlowA : kSlowR);
            partials.push (x);

            if (const auto ev = tracker.push (x, gateAmp); ev != NoteTracker::none) onNoteEvent (ev, p, rate, engaged);
            if (++ctrlCount >= 32) { ctrlCount = 0; control (p, gateAmp, rate, engaged); }

            // cible du larsen (relative a l'attaque de la note), lissee (pedale d'expression)
            const float tgt = std::min (0.95f, notePeak * gainLin);
            targetSm += (tgt - targetSm) * smoothSlow;
            dryGain = std::abs (dryTarget - dryGain) < 1.0e-5f ? dryTarget : dryGain + (dryTarget - dryGain) * smooth;
            fbGain  = std::abs (fbTarget - fbGain) < 1.0e-5f ? fbTarget : fbGain + (fbTarget - fbGain) * smooth;
            duck += (duckTarget - duck) * (duckTarget < duck ? kDuckDn : kDuckUp);

            float fb = 0.0f;
            bool alive = false;
            const float floorAmp = std::max (1.0e-5f, notePeak * 0.0015f);
            for (auto& v : voices)
                if (v.stage != Voice::idle) { fb += v.process (x, targetSm, floorAmp, p.type >= natLow); ampSum += v.amp; alive = true; }
            // limiteur sur l'enveloppe connue des voix : le timbre reste intact (aucune distorsion ajoutee)
            limEnv = std::max (ampSum, limEnv + (ampSum - limEnv) * kLimR); ampSum = 0.0f;
            if (limEnv > 0.6f) fb *= (0.6f + 0.35f * std::tanh ((limEnv - 0.6f) / 0.35f)) / limEnv;
            fb = (alive || tail > 0) ? outHp.process (fb * duck) * fbGain : 0.0f;
            if (alive) tail = (int) (0.2f * fs); else if (tail > 0 && --tail == 0) outHp.reset();

            for (int c = 0; c < numCh; ++c)
                io[c][i] = io[c][i] * dryGain + fb;                  // effet coupe : signal sec identique au bit pres
        }

        // echelle de LED : progression du larsen principal (centre = effet actif)
        float meterNow = 0.0f;
        if (main >= 0) meterNow = std::clamp ((voices[main].progressDb() + 30.0f) / 30.0f, 0.0f, 1.0f);
        meter.store (engaged ? meterNow : 0.0f, std::memory_order_relaxed);
    }

    // pour la fenetre
    std::atomic<float> meter { 0.0f };
    std::atomic<int>   shownHarmonic { 0 };
    std::atomic<float> shownHz { 0.0f };

private:
    // ---------------------------------------------------------------- evenements du suivi de note
    void onNoteEvent (NoteTracker::Event ev, const Params& p, float rate, bool engaged)
    {
        switch (ev)
        {
            case NoteTracker::attack:                                // coup de mediator : la hauteur decidera (nouvelle note, ou meme note rejouee)
                peakHold = envFast; peakAge = 0.0f; break;
            case NoteTracker::resumed:                               // bruit de main : rien n'a change
                duckTarget = 1.0f; break;
            case NoteTracker::noPitch:
                duckTarget = 1.0f;
                noteAlive = false;
                for (auto& v : voices) v.startRelease (0.05f);
                break;
            case NoteTracker::noteOn:
                if (engaged && tracker.sameNote && noteAlive && main >= 0 && voices[main].stage == Voice::bloom && p.type == lastType) { repick(); break; }
                noteF0 = tracker.f0; noteAlive = true; noteAge = 0.0f;
                notePeak = std::max (peakAge < 0.3f ? peakHold : 0.0f, envFast);
                newNoteRandomness();
                duckTarget = 1.0f;
                if (engaged) launch (p, -40.0f, 1.0f, 0.045f);
                else for (auto& v : voices) v.startRelease (0.045f);
                break;
            case NoteTracker::slurred:
                noteF0 = tracker.f0;
                if (! noteAlive) { noteAlive = true; noteAge = 0.0f; notePeak = std::max (notePeak * 0.5f, envFast); }
                if (engaged) slur (p, rate);
                break;
            default: break;
        }
    }

    // meme note rejouee (tremolo au mediator, croches sur une corde qui sonne) : la boucle guitare / ampli n'est pas rompue, le larsen
    // continue de monter ou de tenir. Si la corde s'eteignait avant le coup (palm mute), il recule d'autant et ne s'installe pas
    void repick()
    {
        auto& v = voices[main];
        const float since = std::min (0.09f, tracker.secondsSinceOnset()) + 0.010f;
        const float drop = linToDb ((rmsPast (since + 0.045f) + 1.0e-7f) / (rmsPast (since) + 1.0e-7f)) * (0.08f / 0.045f);      // vitesse de chute juste avant le coup, en dB par 80 ms
        const float back = std::clamp (8.0f * (drop - 6.0f), 0.0f, 46.0f);                                                   // corde etouffee (palm mute) : le larsen repart de bas
        v.levelDb = std::max (-40.0f, v.levelDb - back);
        v.repick();
        notePeak = 0.5f * (notePeak + std::max (peakAge < 0.3f ? peakHold : 0.0f, envFast));
        duckTarget = 1.0f;
        if (noteAge > 0.6f) newNoteRandomness();                      // NAT : apres un long sustain, une autre harmonique peut prendre le dessus
        noteAge = 0.0f;
        noteF0 = tracker.f0;
    }

    float rmsPast (float sec) const
    {
        const int k = std::clamp ((int) std::round (sec * fs / 32.0f), 1, histLen - 1);
        return rmsHist[(histPos - 1 - k + histLen * 4) % histLen];
    }

    // changement de note sans attaque (legato, hammer-on) : le larsen glisse et se reforme en partie
    void slur (const Params& p, float)
    {
        if (main >= 0 && voices[main].stage == Voice::bloom && p.type != natLow && p.type != natHigh)
        {
            auto& v = voices[main];
            const int h = std::max (1, v.harmonic);
            v.retune (noteF0 * (float) h, true);
            v.levelDb = std::max (-40.0f, std::min (v.levelDb, 6.0f) - 5.0f);
            v.rateMul = 1.6f;
            shownHz.store (v.lockHz * v.ratio);
        }
        else
        {
            float startDb = -40.0f;
            if (main >= 0 && voices[main].stage == Voice::bloom) startDb = std::max (-40.0f, voices[main].levelDb - 10.0f);
            launch (p, startDb, 1.6f, 0.08f);
        }
    }

    int harmonicFor (const Params& p) const
    {
        switch (p.type)
        {
            case sub:    return 0;
            case first:  return 1;
            case second: return 2;
            case third:  return 3;
            case fifth:  return 5;
            default:     return chooseNatural (p, -1);
        }
    }

    // NAT LOW / NAT HI : le partiel qui « gagne » depend de son energie dans la corde (attaque, micro, tonalite),
    // d'une courbe de resonance de la boucle, de la distance a l'ampli (phase de l'onde qui revient sur la corde),
    // et d'un peu de hasard par note (comme un vrai larsen)
    int chooseNatural (const Params& p, int current) const
    {
        static const int candLow[] = { 1, 2, 3, 4 };
        static const int candHigh[] = { 1, 2, 3, 4, 5, 6, 8 };
        const bool hi = p.type == natHigh;
        const int* cand = hi ? candHigh : candLow;
        const int nc = hi ? 7 : 4;
        const float away = 1.0f - std::clamp (p.proximity, 0.0f, 1.0f);
        // le centre de resonance descend quand la note vieillit (les aigus s'eteignent avant les graves) et quand on s'eloigne
        const float centre = hi ? std::max (330.0f, 1150.0f * std::pow (2.0f, -0.32f * noteAge - 1.2f * away)) : 300.0f;
        const float metres = 0.3f + 2.2f * away;
        int best = cand[0];
        float bestScore = -1.0f, curScore = 0.0f;
        for (int k = 0; k < nc; ++k)
        {
            const int h = cand[k];
            const float hz = noteF0 * (float) h;
            if (hz > 7000.0f || hz < 35.0f) continue;
            const float amp = partials.amp (hz);
            const float oct = std::log2 (hz / centre);
            float w = std::exp (-0.5f * oct * oct / (1.15f * 1.15f));
            static const float prefLow[9]  = { 0, 1.0f, 1.15f, 0.9f, 0.75f, 0, 0, 0, 0 };
            static const float prefHigh[9] = { 0, 0.45f, 0.8f, 1.0f, 1.0f, 0.9f, 0.85f, 0, 0.7f };
            w *= hi ? prefHigh[h] : prefLow[h];
            // en phase, l'onde de l'ampli entretient la corde ; en opposition, elle la freine (sans effet tout pres : reglage d'origine)
            const float depth = std::min (0.75f, 2.5f * away);
            w *= 1.0f - depth * (0.5f - 0.5f * std::cos (twoPi * hz * (metres - 0.3f) / 343.0f));
            const float score = std::pow (amp + 1.0e-7f, 0.8f) * w * noteRand[h];
            if (score > bestScore) { bestScore = score; best = h; }
            if (h == current) curScore = score;
        }
        if (current > 0)
        {
            const float hyst = hi ? 1.35f : 1.9f;
            if (bestScore < curScore * hyst) return current;
        }
        return best;
    }

    void launch (const Params& p, float startDb, float rateMul, float fadeOld)
    {
        if (noteF0 <= 0.0f) return;
        int h = harmonicFor (p);
        float ratio = 1.0f, lockHz;
        if (h == 0)
        {
            // SUB : octave en dessous ; trop grave pour etre entendu -> unisson
            if (noteF0 * 0.5f < 25.0f) { h = 1; lockHz = noteF0; }
            else { lockHz = noteF0; ratio = 0.5f; }
        }
        else
        {
            // harmonique trop aigue (notes tres hautes) : on redescend d'un cran
            while (h > 1 && noteF0 * (float) h > 8500.0f) h = h == 5 ? 3 : h - 1;
            lockHz = noteF0 * (float) h;
        }
        startVoice (lockHz, ratio, h, startDb, rateMul, fadeOld);
        natTimer = 0; dwell = 0;
    }

    void startVoice (float lockHz, float ratio, int h, float startDb, float rateMul, float fadeOld)
    {
        for (auto& v : voices) if (v.stage != Voice::idle) v.startRelease (fadeOld);
        // voix libre, sinon celle qui s'est le plus eteinte (jamais la voix principale en cours)
        int slot = -1;
        float lowest = 1.0e9f;
        for (int k = 0; k < numVoices; ++k)
        {
            if (voices[k].stage == Voice::idle) { slot = k; break; }
            const float l = voices[k].out * voices[k].relGain;
            if (k != main && l < lowest) { lowest = l; slot = k; }
        }
        if (slot < 0) slot = (main + 1) % numVoices;
        voices[slot].start (lockHz, ratio, h, startDb, 0.0f, ++seedCounter, tracker.chord);
        voices[slot].rateMul = rateMul;
        main = slot;
        shownHarmonic.store (ratio < 1.0f ? -1 : h);
        shownHz.store (lockHz * ratio);
    }

    void newNoteRandomness()
    {
        for (int h = 0; h < 9; ++h)
        {
            rng = rng * 1664525u + 1013904223u;
            noteRand[h] = 0.62f + 0.76f * (float) ((rng >> 9) & 0xFFFF) / 65535.0f;
        }
    }

    // ---------------------------------------------------------------- controle (toutes les 32 echantillons)
    void control (const Params& p, float gateAmp, float rate, bool engaged)
    {
        const float dt = 32.0f / fs;
        // RMS glissant sur ~20 ms
        rmsRing[rmsPos] = blockEnergy; blockEnergy = 0.0f;
        rmsPos = (rmsPos + 1) % rmsLen;
        float esum = 0.0f;
        for (int k = 0; k < rmsLen; ++k) esum += rmsRing[k];
        rmsNow = std::sqrt (esum / (32.0f * (float) rmsLen));
        rmsHist[histPos] = rmsNow;
        histPos = (histPos + 1) % histLen;
        peakAge += dt;
        if (tracker.isPending() && tracker.secondsSinceOnset() > 0.050f) duckTarget = 0.25f;     // hauteur toujours inconnue : le larsen s'efface
        if (tracker.isPending()) { if (peakAge < 0.09f) peakHold = std::max (peakHold, envFast); }
        if (noteAlive)
        {
            noteAge += dt;
            if (noteAge < 0.06f) notePeak = std::max (notePeak, std::min (envFast, 1.5f * notePeak));
            // corde etouffee : chute rapide du RMS (> 18 dB en 80 ms) ; un declin naturel est bien plus lent
            const float prev = rmsPast (0.08f);
            const bool muted = noteAge > 0.05f && prev > gateAmp * 0.7f && rmsNow < prev * 0.125f;
            // corde eteinte : sous le seuil, ou 56 dB sous l'attaque
            const bool dead = envSlow < std::max (gateAmp * 0.35f, notePeak * 0.0016f);
            if (muted || dead)
            {
                noteAlive = false; tracker.endNote();
                for (auto& v : voices) v.startRelease (muted ? 0.04f : 0.35f);
            }
        }

        // effet enclenche en cours de note (footswitch, mode momentane) : le larsen part de la note qui sonne
        if (engageKick)
        {
            engageKick = false;
            if (noteAlive && noteF0 > 0.0f) launch (p, -40.0f, 1.0f, 0.05f);
        }
        // TYPE tourne pendant que ca larsene : passage sur la nouvelle harmonique
        if (typeChanged)
        {
            typeChanged = false;
            if (noteAlive && noteF0 > 0.0f && engaged)
                launch (p, main >= 0 ? std::max (-40.0f, voices[main].levelDb - 6.0f) : -40.0f, 1.5f, 0.09f);
        }

        // tires, glissandos, vibrato : la voix suit la hauteur (le verrouillage de phase fait le detail) ;
        // ONSET et PROXIMITY agissent en direct sur la montee
        if (noteAlive && ! tracker.isPending()) noteF0 = tracker.f0;
        if (main >= 0 && voices[main].stage == Voice::bloom)
        {
            auto& v = voices[main];
            if (noteAlive && ! tracker.isPending() && noteF0 > 0.0f)
            {
                const float want = tracker.fNow * (float) std::max (1, v.harmonic);
                if (std::abs (want / v.lockHz - 1.0f) > 0.0004f) v.retune (want);
                const float shown = shownHz.load (std::memory_order_relaxed), nowHz = noteF0 * (float) std::max (1, v.harmonic) * v.ratio;
                if (shown <= 0.0f || std::abs (nowHz / shown - 1.0f) > 0.03f) shownHz.store (nowHz, std::memory_order_relaxed);   // tire : la note affichee suit
            }
            v.follow (tracker.motion);
            v.rateDb = rate >= 0.0f ? rate * v.rateMul : rate;
        }

        // modes naturels : le larsen peut sauter sur un autre partiel en cours de note
        if (engaged && noteAlive && (p.type == natLow || p.type == natHigh) && main >= 0
            && voices[main].stage == Voice::bloom && noteF0 > 0.0f && ! tracker.isPending())
        {
            natTimer += dt; dwell += dt;
            const float minDwell = p.type == natHigh ? 0.35f : 0.6f;
            if (natTimer > 0.025f && dwell > minDwell)
            {
                natTimer = 0.0f;
                const int cur = voices[main].harmonic;
                const int nh = chooseNatural (p, cur);
                if (nh != cur && nh * noteF0 < 8500.0f)
                {
                    // l'ancien partiel decroit pendant que le nouveau prend le dessus
                    const float startDb = std::max (-40.0f, std::min (voices[main].levelDb, 6.0f) - 14.0f);
                    startVoice (noteF0 * (float) nh, 1.0f, nh, startDb, 2.0f, 0.14f);
                    dwell = 0.0f;
                }
            }
        }
        if (main >= 0 && voices[main].stage == Voice::idle) main = -1;
    }

    float fs = 48000.0f;
    NoteTracker tracker;
    PartialMeter partials;
    Biquad inHp, outHp;
    static constexpr int numVoices = 4;
    Voice voices[numVoices];
    int main = -1, tail = 0;
    float envFast = 0, envSlow = 0, notePeak = 0, noteAge = 0, peakHold = 0, peakAge = 0;
    bool noteAlive = false, wasEngaged = false, engageKick = false, typeChanged = false;
    int lastType = -1;
    static constexpr int rmsMax = 160, histMax = 1400;                // jusqu'a 192 kHz
    float rmsRing[rmsMax] {}, rmsHist[histMax] {};
    int rmsLen = 30, histLen = 302, rmsPos = 0, histPos = 0, ctrlCount = 0;
    float rmsNow = 0.0f, blockEnergy = 0.0f, noteF0 = 0;
    float dryGain = 1.0f, fbGain = 0.0f, targetSm = 0.0f, duck = 1.0f, duckTarget = 1.0f, limEnv = 0.0f, ampSum = 0.0f;
    float kFastA = 0.07f, kFastR = 0.0007f, kSlowA = 0.004f, kSlowR = 0.0003f, kDuckDn = 0.003f, kDuckUp = 0.001f, kLimR = 0.0004f;
    float natTimer = 0, dwell = 0;
    float noteRand[9] = { 1, 1, 1, 1, 1, 1, 1, 1, 1 };
    uint32_t rng = 0x9E3779B9u, seedCounter = 1;
};
} // namespace freakout
