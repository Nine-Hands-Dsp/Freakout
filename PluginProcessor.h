#pragma once
#include <cstring>

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_utils/juce_audio_utils.h>
#include <atomic>
#include "FreakoutDSP.h"
#include "NineHandsPresets.h"
#include "NineHandsSize.h"

//==============================================================================
// FREAKOUT (NINE HANDS | DSP) - generateur de larsen naturel.
// Moteur : FreakoutDSP.h (larsen) et NoteTracker.h (suivi de note). Historique : CHANGELOG.md.
//==============================================================================

struct FreakoutPreset
{
    const char* name;
    float gain, onset;      // 0..10 comme sur la pedale (5 = 12 h)
    int   type;             // 0 SUB, 1 1ST, 2 2ND, 3 3RD, 4 5TH, 5 NAT LOW, 6 NAT HI
    int   momentary;        // 1 = footswitch momentane
    int   dry;              // 1 = signal sec garde
};

class FreakoutAudioProcessor : public juce::AudioProcessor,
                               private juce::AsyncUpdater,
                               private juce::Timer
{
public:
    FreakoutAudioProcessor();
    ~FreakoutAudioProcessor() override = default;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout&) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return "FreakOut"; }
    bool acceptsMidi() const override  { return true; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.5; }

    static int getNumFactoryPresets();
    static const FreakoutPreset& getFactoryPreset (int index);
    int getNumPrograms() override { return getNumFactoryPresets(); }
    int getCurrentProgram() override;
    void setCurrentProgram (int index) override { applyFactoryPreset (index); }
    const juce::String getProgramName (int index) override { return getFactoryPreset (index).name; }
    void changeProgramName (int, const juce::String&) override {}
    void applyFactoryPreset (int index);

    void writePreset (juce::XmlElement&) const;        // presets du dossier choisi (NineHandsPresets.h)
    void readPreset (const juce::XmlElement&);

    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;

    juce::AudioProcessorValueTreeState apvts;
    static juce::AudioProcessorValueTreeState::ParameterLayout createLayout();
    void setParamValue (const juce::String& id, float plain);

    // anti-gel : pointeurs des parametres mis en cache au demarrage (aucune recherche par chaine dans processBlock)
    enum RawIndex { rGain, rOnset, rType, rMomentary, rDry, rActive, rSens, rMidiFs, rProx, numRaw };
    static constexpr const char* rawIds[numRaw] = { "gain", "onset", "type", "momentary", "dry", "active", "sensitivity", "midiFsMode", "proximity" };
    std::atomic<float>* rawPtr[numRaw] {};
    float rawAt (int i) const { return rawPtr[i]->load (std::memory_order_relaxed); }
    float raw (const char* id) const
    {
        for (int i = 0; i < numRaw; ++i)
            if (std::strcmp (id, rawIds[i]) == 0) return rawAt (i);
        return apvts.getRawParameterValue (id)->load();
    }

    static juce::StringArray typeNames()  { return { "SUB", "1ST", "2ND", "3RD", "5TH", "NAT LOW", "NAT HI" }; }
    static juce::StringArray sensNames()  { return { "Low", "Normal", "High" }; }

    // ---- informations pour la fenetre ----
    NineHandsSize::OwnSize ownSize;          // taille choisie pour cette fenêtre, enregistrée avec le projet
    std::atomic<int>   currentPreset { 0 };
    std::atomic<int>   presetCounter { 0 };
    NineHandsPresets::Library presets { JucePlugin_Name, [this] (juce::XmlElement& x) { writePreset (x); }, [this] (const juce::XmlElement& x) { readPreset (x); },
                                        [this] { currentPreset = NineHandsPresets::userIndex; ++presetCounter; }, [] (NineHandsPresets::Library& l) { l.importSlots (l.appData().getChildFile ("FreakOut").getChildFile ("UserPresets.xml")); } };
    std::atomic<int>   lastMidiCC { -1 }, midiCounter { 0 };
    std::atomic<float> meter { 0.0f };          // progression du larsen (echelle de LED)
    std::atomic<float> fbHz { 0.0f };           // frequence du larsen en cours
    std::atomic<int>   fbHarmonic { 0 };        // harmonique en cours (-1 = SUB)

    enum MidiMap                                // anciens CC d'usine (< v1.2.1), plus assignes par defaut
    {
        ccGain = 20, ccOnset = 21,
        ccType = 22,        // 0..127 -> 7 positions
        ccMomentary = 23,   // >= 64 : ON
        ccDry = 24,         // >= 64 : ON
        ccFootswitch = 25   // footswitch (effet on / off)
    };
    // commandes continues (pedale d'expression) : GAIN, ONSET, et PROXIMITY = distance guitare / ampli
    static constexpr int numKnobs = 3;
    static constexpr int knobLearn[numKnobs] = { 0, 1, 6 };                // index MIDI Learn (et file anti-gel) de chacune
    static constexpr int knobRaw[numKnobs]   = { rGain, rOnset, rProx };
    static constexpr float knobMax[numKnobs] = { 10.0f, 10.0f, 1.0f };
    static int knobOfLearn (int learn) { for (int k = 0; k < numKnobs; ++k) if (knobLearn[k] == learn) return k; return -1; }
    std::atomic<bool> proxInvert { false };      // pedale d'expression inversee (talon = pres de l'ampli)

    // v1.1 MIDI Learn : toutes les commandes de la facade (meme ordre que la file anti-gel queuedId)
    // v1.2.1 : aucun CC assigne par defaut (MIDI Learn uniquement) ; legacyCC = ancienne table d'usine (CC 20 a 25),
    // servant seulement a reconnaitre un ancien projet jamais modifie (table videe au chargement)
    enum LearnType { learnContinuous, learnToggle, learnSelector, learnFootswitch };
    struct LearnDef { const char* id; const char* name; int legacyCC; int type; int positions; };
    static constexpr int numLearn = 7;
    static const LearnDef& learnDef (int i);
    std::atomic<int> ccMap[numLearn];            // numero de CC de chaque commande, -1 = non assigne
    std::atomic<int> learnTarget { -1 };         // commande en attente d'un CC (-1 = pas de learn)
    std::atomic<int> lastLearned { -1 };         // derniere commande apprise (lue et remise a -1 par la fenetre)
    void clearMidiMap();                         // efface toutes les assignations (aucun CC par defaut)

private:
    void handleMidiMessage (const juce::MidiMessage& m, juce::int64 when);
    void setParamFromAudio (int queueIndex, float plain);
    void timerCallback() override;
    static constexpr int numQueued = 7;     // gain, onset, type, momentary, dry, active, proximity
    static const char* queuedId (int i);
    // valeur recue en MIDI : appliquee au son immediatement (au bon echantillon), puis transmise au DAW par le timer
    std::atomic<float> pendingValue[numQueued];
    std::atomic<juce::uint32> pendingSeq[numQueued], handledSeq[numQueued];
    bool  isPendingRt (int qi) const { return pendingSeq[qi].load (std::memory_order_acquire) != handledSeq[qi].load (std::memory_order_acquire); }
    float valueRt (int qi, int rawIndex) const { return isPendingRt (qi) ? pendingValue[qi].load (std::memory_order_relaxed) : rawAt (rawIndex); }
    void render (juce::AudioBuffer<float>&, int start, int num);
    void handleAsyncUpdate() override;
    float mapCC (int knob, float raw01);

    freakout::Engine engine;
    double sr = 48000.0;

    struct ExprRamp
    {
        bool  active = false;
        float value = 0.0f, target = 0.0f, step = 0.0f;
        int   left = 0;
        juce::int64 lastTime = 0;
        int   msb = -1;
        float lo = 1.0f, hi = 0.0f;
    } ramps[numKnobs];
    juce::int64 sampleClock = 0;
    int prevFsCC = 0;
    std::atomic<int> pendingPreset { -1 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (FreakoutAudioProcessor)
};
