#pragma once
#include <map>
#include <array>
#include <atomic>
#include <memory>
#include <juce_audio_processors/juce_audio_processors.h>
#include "Params.h"
#include "Presets.h"
#include "History.h"
#include "DSP/EQ.h"
#include "DSP/Voice.h"
#include "FxSlot.h"

class PhaseRemodulatorProcessor : public juce::AudioProcessor,
                              private juce::AsyncUpdater,
                              private juce::AudioProcessorValueTreeState::Listener
{
public:
    PhaseRemodulatorProcessor();
    ~PhaseRemodulatorProcessor() override;

    // ---- AudioProcessor
    void prepareToPlay (double sampleRate, int maxBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout&) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return "Phase Remodulator"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 6.0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}
    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;

    juce::AudioProcessorValueTreeState apvts;
    vd::PresetManager presets { apvts };
    vd::ParamHistory history { *this };

    // ---- information for the UI (all thread-safe)
    double getSampleRate_() const { return currentSr; }
    int getLatencyForUI() const { return totalLatency.load(); }
    float takeDryPeak()  { return dryPeak.exchange (0.f); }
    float takeWetPeak()  { return wetPeak.exchange (0.f); }
    float takeOutPeak()  { return outPeak.exchange (0.f); }
    float takeVoicePeak (int v) { return voices[(size_t) v].meter.exchange (0.f); }
    float takeInputPeak() { return inPeakUi.exchange (0.f); }
    float getPanGapDelta (int v) const { return panGapUi[(size_t) v].load(); }   // pan shift (-1..1 units) added by the Pan Gap
    // largest useful Pan Gap (%): the full width (200) divided by the number of active voices, rounded down
    int panGapMax() const { const int n = (int) activeVoices().size(); return n < 2 ? 100 : juce::jmin (100, (int) std::floor (200.0 / n)); }
    float getGapDelta (int v) const { return gapUi[(size_t) v].load(); }     // delay shift (ms) added by the Phase Gap
    float getLfoPhase() const { return lfoPhaseUi.load(); }                  // 0..1, for the little LFO display
    float getHostBpm() const { return bpmUi.load(); }                        // host tempo (120 when the host gives none)
    float getHmLfoPhase() const { return hmLfoPhaseUi.load(); }
    void requestWarp (float level);                                          // Humanize WARP click: level 1.0 .. 9.9 (one decimal), 10 = TRANS (message thread)
    bool delaySynced (int v) const { return *vp[(size_t) v].delaySync > 0.5f; }
    float voiceDelayMs (int v) const;                                       // base delay of a voice in ms (the note length when synced)
    float voiceReal (int v, vd::Group g) const;                              // value of a group parameter (synced delay: the note length in ms)
    void setVoiceReal (int v, vd::Group g, float real);                      // synced delay: snaps to the nearest available note
    float getMonoLossDb() const { return monoLossDb.load(); }                // level change when the output is folded to mono
    float getCorrelation() const { return corrUi.load(); }
    float getHumanizeEnvDb() const { return hmEnvDb.load(); }
    bool  getHumanizeLed() const { return hmLed.load(); }
    vd::FxSlot& fxSlot (int s) { return fxSlots[(size_t) s]; }
    void selectFx (int slot, int type);
    void moveFxSlot (int from, int to);                  // drag and drop: the slot moves, the ones in between shift                                      // menu choice: loads the effect, its default values and updates the reported latency
    void updateFxLatency();                                                  // message thread: plugin latency = engine latency + latency of the loaded effects
    vd::HumanizeOffsets getHumanizeOffsets (int v) const
    { return { hmUi[(size_t) v][0].load(), hmUi[(size_t) v][1].load(), hmUi[(size_t) v][2].load() }; }

    vd::VoiceValues readVoice (int v) const;
    vd::GlobalValues readGlobal() const;
    vd::EQParams readEQ() const;
    bool humanizeOn() const { return *pHmOn > 0.5f; }
    vd::Effective effectiveVoice (int v) const;

    // ---- group button logic (message thread)
    std::vector<int> activeVoices() const;
    void groupReset (vd::Group g);
    void groupRandom (vd::Group g);                                   // between the lowest and highest value currently set
    void groupRandom (vd::Group g, float lo, float hi);               // explicit range (real parameter units)
    void groupSpread (vd::Group g);                                                       // legacy: lowest..highest set value; pan ramps up, others random
    void groupSpread (vd::Group g, vd::SpreadMode mode, float lo, float hi);             // lo/hi in real parameter units
    std::pair<float, float> groupRange (vd::Group g) const;                               // lowest / highest value currently set on the active voices
    void groupSetAll (vd::Toggle t, bool on);
    void setAllVoicesOn (bool on);
    void setAllSync (bool on);
    bool allActiveHave (vd::Toggle t) const;
    bool isLinked (vd::Group g) const;
    void applyLinked (int sourceVoice, vd::Group g, float deltaReal, bool force = false);   // relative link (Alt+drag, or the link switch)
    float getReal (const juce::String& paramId) const;
    void setReal (const juce::String& paramId, float real);
    void setNormalisedWithGesture (const juce::String& paramId, float norm);

private:
    void parameterChanged (const juce::String& id, float) override;
    void handleAsyncUpdate() override;
    void reconfigureEngine();
    void processChunk (float* l, float* r, int n, int posInBlock);
    void warpValues (float level);
    void newHumanizeValues();
    void rollHumanize (double timeSec);                    // new random set for a gate trigger: by song position (TIMECODE) or from the running generator
    void rollKey (int64_t key);                            // TIMECODE: the set that belongs to one 20 ms position window
public:
    void rerollSeed();                                     // dice 1: a totally new set of values (new seed, forgets the per-position re-rolls)
    void rerollHere();                                     // dice 2 (TIMECODE): new values for the position that is in effect now
    void setHumanizeSeed (uint32_t s) { hmSeed.store (s); }
private:
    std::atomic<uint32_t> hmSeed { 1 };
    std::atomic<int> hmDiceRequest { 0 };
    std::atomic<int64_t> hmKey { 0 };
    std::map<int64_t, uint32_t> hmSalts; juce::SpinLock saltLock;
    double blockTimeSec = 0.0;

    struct VoicePtrs { std::atomic<float> *on, *level, *pan, *delay, *detune, *spreadEn, *driftEn, *shiftEn, *randEn, *delaySync, *delayNote; };
    std::array<VoicePtrs, vd::kVoices> vp {};
    std::atomic<float> *pDry, *pWet, *pOut, *pDryMute, *pWetMute, *pOutMute, *pLatency, *pSpread, *pDrift, *pShift,
        *pHmOn, *pHmStatic, *pHmAmount, *pHmPan, *pHmDelay, *pHmDetune, *pHmThr, *pHmTime,
        *pGap, *pPanGap, *pEqOn, *pLfoOn, *pLfoRate, *pLfoAmount, *pLfoShape, *pLfoPhase, *pLfoOff, *pHmLfoOff, *pLfoSync, *pLfoNote,
        *pHmMode, *pHmWarp, *pHmSync, *pHmLfoRate, *pHmLfoNote, *pHmLfoPhase, *pHmLfoShape;
    std::atomic<float> *pEq[5][4] {};   // [band][on,f,g,q]
    juce::AudioParameterFloat *inMeterParam = nullptr, *outMeterParam = nullptr;

    // ---- engine
    std::array<vd::Voice, vd::kVoices> voices;
    juce::SpinLock engineLock;
    bool prepared = false;
    double currentSr = 48000.0;
    int maxBlock = 512, reserveSamples = 0, dryMask = 0;
    std::atomic<int> totalLatency { 0 };
    int baseLatency = 0, fxLatency = 0;
    std::atomic<int> pendingLatencyMode { -1 };
    int activeLatencyMode = -1;

    std::vector<float> mono, wetL, wetR, eqTmpL, eqTmpR, dryBuf[2];
    float eqMix = 1.f;
    long dryW = 0;
    vd::WetEQ eq;
    std::array<vd::FxSlot, 3> fxSlots; std::vector<float> fxTmpL, fxTmpR, fxSendL, fxSendR;
    std::array<std::vector<float>, 6> fxBuf;                                  // output of each slot (L, R)
    std::array<std::vector<float>, 6> fxAlign; std::array<int, 3> fxAlignPos {};   // delay lines that line up the paths ending in the EQ
    std::array<std::atomic<float>*, 3> pFxInb {}, pFxOutb {};
public:
    vd::FxRoute fxRoute() const;                                              // current routing (message thread / UI)
private:
    int computeFxLatency() const { return fxRoute().total; }
    vd::LfoTable lfoTable;
    double lfoPhase = 0.0; std::atomic<float> lfoPhaseUi { 0.f };
    float dryG = 1.f, wetG = 1.f, outG = 1.f;

    // ---- humanize
    // tempo / song position (audio thread), tempo also for the UI
    std::atomic<float> bpmUi { 120.f };
    double blockPpq = 0.0; bool ppqValid = false;
    double hmLfoPhase = 0.0; std::atomic<float> hmLfoPhaseUi { 0.f };
    std::atomic<int> warpRequest { -1 };
    bool hmHaveValues = false; int hmLastMode = -1;
    juce::Random rng;
    bool hmWasOn = false, hmActive = false, hmArmed = true, prevPlaying = false;
    long hmBelow = 0;
    float hmEnv = 0.f, hmMs = 0.f;      // gate level = RMS (sqrt of the smoothed mean square)
    float hmTargetR[vd::kVoices][3] {}, hmSmoothR[vd::kVoices][3] {};
    std::atomic<float> hmUi[vd::kVoices][3];
    std::atomic<bool> hmLed { false };
    std::atomic<float> hmEnvDb { -100.f };

    std::atomic<float> gapUi[vd::kVoices], panGapUi[vd::kVoices];
    std::array<int, vd::kVoices> panOrder {};          // remembered voice order for the Pan Gap
    std::array<int, vd::kVoices> gapOrder {};          // remembered voice order for the Phase Gap (hysteresis: no flipping)
    double corrLR = 0.0, corrEnergy = 0.0;
    std::atomic<float> monoLossDb { 0.f }, corrUi { 1.f };

    // ---- meters
    std::atomic<float> dryPeak { 0.f }, wetPeak { 0.f }, outPeak { 0.f }, inPeakUi { 0.f };
    float inMeterDb = -100.f, outMeterDb = -100.f;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PhaseRemodulatorProcessor)
};
