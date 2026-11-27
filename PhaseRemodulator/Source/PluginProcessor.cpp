#include "PluginProcessor.h"
#include "PluginEditor.h"

using namespace juce;

namespace
{
constexpr int kStaticSeed = 12345;
}

PhaseRemodulatorProcessor::PhaseRemodulatorProcessor()
    : AudioProcessor (BusesProperties().withInput ("Input", AudioChannelSet::stereo(), true)
                                       .withOutput ("Output", AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PhaseRemodulator", vd::createParameterLayout())
{
    auto raw = [this] (const String& pid) { auto* p = apvts.getRawParameterValue (pid); jassert (p != nullptr); return p; };
    for (int v = 0; v < vd::kVoices; ++v)
        vp[(size_t) v] = { raw (vd::id::voice (v, vd::id::on)), raw (vd::id::voice (v, vd::id::level)), raw (vd::id::voice (v, vd::id::pan)),
                           raw (vd::id::voice (v, vd::id::delay)), raw (vd::id::voice (v, vd::id::detune)),
                           raw (vd::id::voice (v, vd::id::spreadEn)), raw (vd::id::voice (v, vd::id::driftEn)),
                           raw (vd::id::voice (v, vd::id::shiftEn)), raw (vd::id::voice (v, vd::id::randEn)),
                           raw (vd::id::voice (v, vd::id::delaySync)), raw (vd::id::voice (v, vd::id::delayNote)) };
    pDry = raw (vd::id::dry); pWet = raw (vd::id::wet); pOut = raw (vd::id::out);
    pDryMute = raw (vd::id::dryMute); pWetMute = raw (vd::id::wetMute); pOutMute = raw (vd::id::outMute);
    pLatency = raw (vd::id::latency);
    pSpread = raw (vd::id::spread); pDrift = raw (vd::id::drift); pShift = raw (vd::id::shift);
    pHmOn = raw (vd::id::hmOn); pHmStatic = raw (vd::id::hmStatic); pHmAmount = raw (vd::id::hmAmount);
    pHmPan = raw (vd::id::hmPan); pHmDelay = raw (vd::id::hmDelay); pHmDetune = raw (vd::id::hmDetune);
    pHmThr = raw (vd::id::hmThr); pHmTime = raw (vd::id::hmTime);
    pEqOn = raw (vd::id::eqOn); pGap = raw (vd::id::phaseGap); pPanGap = raw (vd::id::panGap);
    pLfoOn = raw (vd::id::lfoOn); pLfoRate = raw (vd::id::lfoRate); pLfoAmount = raw (vd::id::lfoAmount);
    pLfoShape = raw (vd::id::lfoShape); pLfoPhase = raw (vd::id::lfoPhase); pLfoOff = raw (vd::id::lfoOffset); pHmLfoOff = raw (vd::id::hmLfoOffset); pLfoSync = raw (vd::id::lfoSync); pLfoNote = raw (vd::id::lfoNote);
    pHmMode = raw (vd::id::hmMode); pHmWarp = raw (vd::id::hmWarp); pHmSync = raw (vd::id::hmSync); pHmLfoRate = raw (vd::id::hmLfoRate); pHmLfoNote = raw (vd::id::hmLfoNote);
    pHmLfoPhase = raw (vd::id::hmLfoPhase); pHmLfoShape = raw (vd::id::hmLfoShape);

    const char* bands[5] = { "hp", "b1", "b2", "b3", "lp" };
    for (int b = 0; b < 5; ++b)
    {
        pEq[b][0] = raw (vd::id::eq (bands[b], "on")); pEq[b][1] = raw (vd::id::eq (bands[b], "f"));
        if (b >= 1 && b <= 3) { pEq[b][2] = raw (vd::id::eq (bands[b], "g")); pEq[b][3] = raw (vd::id::eq (bands[b], "q")); }
    }
    inMeterParam = dynamic_cast<AudioParameterFloat*> (apvts.getParameter (vd::id::inMeter));
    outMeterParam = dynamic_cast<AudioParameterFloat*> (apvts.getParameter (vd::id::outMeter));
    for (auto& row : hmUi) for (auto& x : row) x.store (0.f);
    for (auto& x : gapUi) x.store (0.f);
    for (auto& x : panGapUi) x.store (0.f);
    for (int i = 0; i < vd::kVoices; ++i) panOrder[(size_t) i] = i;
    for (int i = 0; i < vd::kVoices; ++i) gapOrder[(size_t) i] = i;
    hmSeed.store ((uint32_t) Random::getSystemRandom().nextInt64());              // every plugin instance gets its own seed (kept in the project)
    rng.setSeed ((int64) hmSeed.load());
    apvts.addParameterListener (vd::id::latency, this);
    for (int s = 0; s < 3; ++s) { pFxInb[(size_t) s] = apvts.getRawParameterValue (vd::id::fx (s, "inb")); pFxOutb[(size_t) s] = apvts.getRawParameterValue (vd::id::fx (s, "outb")); fxSlots[(size_t) s].bind (apvts, s); apvts.addParameterListener (vd::id::fx (s, "type"), this); }
    presets.markClean();
    history.reset();
}

PhaseRemodulatorProcessor::~PhaseRemodulatorProcessor()
{
    apvts.removeParameterListener (vd::id::latency, this);
    for (int s = 0; s < 3; ++s) apvts.removeParameterListener (vd::id::fx (s, "type"), this);
    cancelPendingUpdate();
}

bool PhaseRemodulatorProcessor::isBusesLayoutSupported (const BusesLayout& l) const
{
    if (l.getMainOutputChannelSet() != AudioChannelSet::stereo()) return false;
    return l.getMainInputChannelSet() == AudioChannelSet::stereo() || l.getMainInputChannelSet() == AudioChannelSet::mono();
}

// ------------------------------------------------------------------------------------------------ engine setup
void PhaseRemodulatorProcessor::prepareToPlay (double sr, int blockSize)
{
    currentSr = sr; maxBlock = jmax (64, blockSize);
    reserveSamples = (int) std::lround (vd::kLfoReserveMs * 0.001 * sr);
    mono.assign ((size_t) maxBlock, 0.f); wetL.assign ((size_t) maxBlock, 0.f); wetR.assign ((size_t) maxBlock, 0.f);
    eqTmpL.assign ((size_t) maxBlock, 0.f); eqTmpR.assign ((size_t) maxBlock, 0.f); eqMix = *pEqOn > 0.5f ? 1.f : 0.f;
    eq.prepare (sr);
    for (auto& b : fxBuf) b.assign ((size_t) maxBlock, 0.f);
    for (auto& b : fxAlign) b.assign (1024, 0.f);
    fxTmpL.assign ((size_t) maxBlock, 0.f); fxTmpR.assign ((size_t) maxBlock, 0.f); fxSendL.assign ((size_t) maxBlock, 0.f); fxSendR.assign ((size_t) maxBlock, 0.f);
    for (auto& f : fxSlots) f.rebuild (sr, true);
    lfoPhase = 0.0; hmLfoPhase = 0.0; dryG = wetG = outG = -1.f;       // -1 = snap to target on first block
    hmEnv = 0.f; hmMs = 0.f; hmBelow = 0; hmArmed = true; hmLed = false; prevPlaying = false;
    rng.setSeed ((int64) hmSeed.load());
    for (auto& row : hmSmoothR) for (auto& x : row) x = 0.f;
    reconfigureEngine();
}

void PhaseRemodulatorProcessor::parameterChanged (const String& paramID, float)
{
    if (paramID == vd::id::latency || paramID.startsWith ("fx")) triggerAsyncUpdate();
}

void PhaseRemodulatorProcessor::handleAsyncUpdate()
{
    if ((int) *pLatency != activeLatencyMode) reconfigureEngine();
    for (auto& f : fxSlots) f.rebuild (currentSr, false);
    updateFxLatency();
}

void PhaseRemodulatorProcessor::selectFx (int slot, int type)
{
    fxSlots[(size_t) slot].selectType (type);
    updateFxLatency();
}

void PhaseRemodulatorProcessor::moveFxSlot (int from, int to)
{
    if (from == to || from < 0 || to < 0 || from > 2 || to > 2) return;
    static const char* names[] = { "type", "mode", "mix", "bypass", "inb", "outb", "level", "p0", "p1", "p2", "p3", "p4", "p5", "p6", "p7", "p8" };
    constexpr int nn = (int) (sizeof (names) / sizeof (names[0]));
    float saved[3][nn];
    for (int s = 0; s < 3; ++s) for (int k = 0; k < nn; ++k) saved[s][k] = apvts.getParameter (vd::id::fx (s, names[k]))->getValue();
    int order[3] = { 0, 1, 2 };
    const int moved = order[from];
    for (int i = from; i < 2; ++i) order[i] = order[i + 1];                              // take it out ...
    if (from > to) { for (int i = 2; i > to; --i) order[i] = order[i - 1]; } else { for (int i = 2; i > to; --i) order[i] = order[i - 1]; }
    order[to] = moved;                                                                    // ... and put it in
    history.userTouch (150);
    for (int s = 0; s < 3; ++s) for (int k = 0; k < nn; ++k) setNormalisedWithGesture (vd::id::fx (s, names[k]), saved[order[s]][k]);
    triggerAsyncUpdate();
}

void PhaseRemodulatorProcessor::updateFxLatency()
{
    const int fl = computeFxLatency();
    if (fl == fxLatency || ! prepared) return;
    {
        const SpinLock::ScopedLockType sl (engineLock);
        fxLatency = fl; totalLatency.store (baseLatency + fl);
    }
    setLatencySamples (baseLatency + fl);
    updateHostDisplay (ChangeDetails().withLatencyChanged (true));
}

void PhaseRemodulatorProcessor::reconfigureEngine()
{
    const int mode = (int) *pLatency;                    // 0 = HQ (Signalsmith 120 ms), 1 = LOW (Signalsmith 60 ms), 2 = precise shifter
    const double blockMs = mode == 0 ? 120.0 : 60.0, intervalMs = mode == 0 ? 30.0 : 15.0;
    const int res = mode == 2 ? 0 : reserveSamples;     // the shifter carries the whole LFO itself: no delay-line reserve needed
    int L = 0;
    {
        const SpinLock::ScopedLockType sl (engineLock);
        prepared = false;
        for (auto& v : voices) v.prepare (currentSr, maxBlock, blockMs, intervalMs, res, mode == 2);
        L = voices[0].engineLatency() + res + vd::kMinDelaySamples;
        baseLatency = L;
        const int fl = computeFxLatency();
        fxLatency = fl; L += fl;
        int n = 1; while (n < L + 3 * vd::kMaxFxLatency + maxBlock + 16) n <<= 1;
        dryBuf[0].assign ((size_t) n, 0.f); dryBuf[1].assign ((size_t) n, 0.f); dryMask = n - 1; dryW = 0;
        eq.reset();
        totalLatency.store (L); activeLatencyMode = mode; prepared = true;
    }
    setLatencySamples (L);
    updateHostDisplay (ChangeDetails().withLatencyChanged (true));
}

// ------------------------------------------------------------------------------------------------ reading values
vd::VoiceValues PhaseRemodulatorProcessor::readVoice (int v) const
{
    const auto& p = vp[(size_t) v];
    vd::VoiceValues o;
    o.on = *p.on > 0.5f; o.levelDb = *p.level; o.pan = *p.pan; o.delayMs = voiceDelayMs (v); o.detuneC = *p.detune;
    o.spreadEn = *p.spreadEn > 0.5f; o.driftEn = *p.driftEn > 0.5f; o.shiftEn = *p.shiftEn > 0.5f; o.randEn = *p.randEn > 0.5f;
    return o;
}
float PhaseRemodulatorProcessor::voiceDelayMs (int v) const
{
    const auto& p = vp[(size_t) v];
    if (*p.delaySync < 0.5f) return *p.delay;
    const float bpm = bpmUi.load();
    return vd::delayStepMs (jmin ((int) std::lround (*p.delayNote), vd::delayMaxStep (bpm)), bpm);
}
float PhaseRemodulatorProcessor::voiceReal (int v, vd::Group g) const
{
    if (g == vd::Group::Delay && delaySynced (v)) return voiceDelayMs (v);
    return getReal (vd::id::voice (v, vd::groupParamName (g)));
}
void PhaseRemodulatorProcessor::setVoiceReal (int v, vd::Group g, float real)
{
    if (g == vd::Group::Delay && delaySynced (v)) setReal (vd::id::voice (v, vd::id::delayNote), (float) vd::nearestDelayStep (real, bpmUi.load()));
    else setReal (vd::id::voice (v, vd::groupParamName (g)), real);
}

vd::GlobalValues PhaseRemodulatorProcessor::readGlobal() const { return { *pSpread, *pDrift, *pShift }; }

vd::EQParams PhaseRemodulatorProcessor::readEQ() const
{
    vd::EQParams e;
    e.hp = { *pEq[0][0] > 0.5f, *pEq[0][1], 0.f, 0.7071f };
    e.lp = { *pEq[4][0] > 0.5f, *pEq[4][1], 0.f, 0.7071f };
    for (int b = 0; b < 3; ++b) e.band[b] = { *pEq[b + 1][0] > 0.5f, *pEq[b + 1][1], *pEq[b + 1][2], *pEq[b + 1][3] };
    return e;
}

vd::Effective PhaseRemodulatorProcessor::effectiveVoice (int v) const
{
    auto e = vd::effectiveValues (readVoice (v), readGlobal(), getHumanizeOffsets (v), true);
    e.delayMs = jlimit (0.f, vd::kMaxDelayLineMs, e.delayMs + getGapDelta (v));
    e.pan = jlimit (-1.f, 1.f, e.pan + getPanGapDelta (v));
    return e;
}

// ------------------------------------------------------------------------------------------------ humanize
static uint64_t mix64 (uint64_t x)
{
    x += 0x9E3779B97F4A7C15ull; x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ull; x = (x ^ (x >> 27)) * 0x94D049BB133111EBull; return x ^ (x >> 31);
}
void PhaseRemodulatorProcessor::rollKey (int64_t key)
{
    uint32_t salt = 0;
    { const SpinLock::ScopedTryLockType l (saltLock); if (l.isLocked()) { const auto it = hmSalts.find (key); if (it != hmSalts.end()) salt = it->second; } }
    rng.setSeed ((int64) mix64 ((uint64_t) hmSeed.load() + mix64 ((uint64_t) key + mix64 ((uint64_t) salt))));
    hmKey.store (key);
    newHumanizeValues();
}
void PhaseRemodulatorProcessor::rollHumanize (double t)
{
    if ((int) std::lround (*pHmStatic) == 2) rollKey ((int64_t) std::floor (t / 0.020));         // TIMECODE: 20 ms windows of song position
    else newHumanizeValues();
}
void PhaseRemodulatorProcessor::rerollSeed()
{
    hmSeed.store ((uint32_t) Random::getSystemRandom().nextInt64());
    { const SpinLock::ScopedLockType l (saltLock); hmSalts.clear(); }
    hmDiceRequest.store (1);
}
void PhaseRemodulatorProcessor::rerollHere()
{
    { const SpinLock::ScopedLockType l (saltLock); hmSalts[hmKey.load()] = (uint32_t) Random::getSystemRandom().nextInt64() | 1u; }
    hmDiceRequest.store (2);
}

void PhaseRemodulatorProcessor::newHumanizeValues()
{
    for (int v = 0; v < vd::kVoices; ++v)
        for (int k = 0; k < 3; ++k)
            hmTargetR[v][k] = rng.nextFloat() * 2.f - 1.f;
    hmHaveValues = true;
}

// WARP: level 1..9 moves every random value by up to level/10 of the full range (relative to where it is now), 10 (TRANS) draws all new values
void PhaseRemodulatorProcessor::warpValues (float level)
{
    if (level >= 9.95f) { newHumanizeValues(); return; }
    const float s = jmax (1.f, level) * 0.1f;
    for (int v = 0; v < vd::kVoices; ++v)
        for (int k = 0; k < 3; ++k)
            hmTargetR[v][k] = jlimit (-1.f, 1.f, hmTargetR[v][k] + (rng.nextFloat() * 2.f - 1.f) * s);
    hmHaveValues = true;
}
void PhaseRemodulatorProcessor::requestWarp (float level)
{
    level = std::round (jlimit (1.f, 10.f, level) * 10.f) * 0.1f;                  // one decimal digit
    setReal (vd::id::hmWarp, level);                  // the orange marker shows the last level
    warpRequest.store ((int) std::lround (level * 10.f));
}

// ------------------------------------------------------------------------------------------------ audio
void PhaseRemodulatorProcessor::processBlock (AudioBuffer<float>& buffer, MidiBuffer&)
{
    ScopedNoDenormals noDenormals;
    const int numIn = getTotalNumInputChannels(), numCh = buffer.getNumChannels(), n = buffer.getNumSamples();
    if (numCh < 2) return;
    for (int c = numIn; c < numCh; ++c) buffer.clear (c, 0, n);
    float* L = buffer.getWritePointer (0);
    float* R = buffer.getWritePointer (1);
    if (numIn == 1) FloatVectorOperations::copy (R, L, n);

    const SpinLock::ScopedTryLockType sl (engineLock);
    if (! sl.isLocked() || ! prepared) return;       // engine is being re-configured: pass the dry signal through

    bool playing = true; float bpmNow = 120.f; double ppq = 0.0; bool ppqOk = false, timeOk = false;
    if (auto* ph = getPlayHead())
        if (auto pos = ph->getPosition())
        {
            playing = pos->getIsPlaying();
            if (auto b = pos->getBpm()) bpmNow = jlimit (20.f, 999.f, (float) *b);
            if (auto q = pos->getPpqPosition()) { ppq = *q; ppqOk = true; }
            if (auto ts = pos->getTimeInSeconds()) { blockTimeSec = *ts; timeOk = true; }
        }
    if (! timeOk) blockTimeSec = ppqOk ? ppq * 60.0 / (double) bpmNow : blockTimeSec + (double) n / currentSr;
    bpmUi.store (bpmNow); blockPpq = ppq; ppqValid = ppqOk && playing;
    if (playing && ! prevPlaying && *pHmStatic > 0.5f && (int) *pHmMode == 0)
    {   // STATIC: every playback / render start replays the same random sequence (of this instance's seed); TIMECODE: values follow the song position
        rng.setSeed ((int64) hmSeed.load()); hmArmed = true; hmBelow = 0;
        if (hmActive) rollHumanize (blockTimeSec);
    }
    prevPlaying = playing;

    float blockIn = 0.f, blockOut = 0.f;
    for (int i = 0; i < n; ++i) blockIn = jmax (blockIn, std::abs (L[i]), std::abs (R[i]));
    for (int pos = 0; pos < n; pos += maxBlock) processChunk (L + pos, R + pos, jmin (maxBlock, n - pos), pos);
    for (int i = 0; i < n; ++i) blockOut = jmax (blockOut, std::abs (L[i]), std::abs (R[i]));

    // ---- report input / output level to the host (read-only meter parameters), 20 dB/s release
    const float rel = 20.f * (float) n / (float) currentSr;
    inMeterDb = jmax (vd::gainToDb (blockIn), inMeterDb - rel);
    outMeterDb = jmax (vd::gainToDb (blockOut), outMeterDb - rel);
    if (inMeterParam != nullptr) inMeterParam->setValueNotifyingHost (inMeterParam->convertTo0to1 (inMeterDb));
    if (outMeterParam != nullptr) outMeterParam->setValueNotifyingHost (outMeterParam->convertTo0to1 (outMeterDb));
    if (blockIn > inPeakUi.load()) inPeakUi.store (blockIn);
}

void PhaseRemodulatorProcessor::processChunk (float* l, float* r, int m, int posInBlock)
{
    const double sr = currentSr;
    const float bpm = bpmUi.load();
    const double chunkPpq = blockPpq + (double) posInBlock * (double) bpm / 60.0 / sr;      // song position (quarter notes) at the start of this chunk

    // ---- mono feed for the voices
    float* mn = mono.data();
    for (int i = 0; i < m; ++i) mn[i] = 0.5f * (l[i] + r[i]);

    // ---- which voices are active (rank = position among the active voices, used for the per-voice LFO phase)
    const auto g = readGlobal();
    int nActive = 0; std::array<int, vd::kVoices> rank {};
    for (int v = 0; v < vd::kVoices; ++v) if (*vp[(size_t) v].on > 0.5f) rank[(size_t) v] = nActive++;

    // ---- humanize.  Modes: GATE (RMS detector, edge-triggered re-roll after the signal stayed below the threshold for "Time"),
    //      WARP (new random values only when the WARP button is clicked), LFO (the offsets are scaled by an LFO between 0 and the Amount)
    const bool hmOn = *pHmOn > 0.5f;
    const int hmMode = (int) *pHmMode;
    const bool gateMode = hmMode == 0;
    const float thrLin = vd::dbToGain (*pHmThr);
    const float kRms = 1.f - std::exp (-1.f / (0.010f * (float) sr));
    const long needS = (long) (*pHmTime * 0.001 * sr);
    const double chunkTime = blockTimeSec + (double) posInBlock / sr;                                  // song position (seconds) at the start of this chunk
    if (const int wr = warpRequest.exchange (-1); wr > 0) warpValues ((float) wr * 0.1f);
    if (const int dr = hmDiceRequest.exchange (0); dr > 0)
    {   // the dice buttons: 1 = new seed (new set now), 2 = new values for the position in effect
        const int seq = (int) std::lround (*pHmStatic);
        if (dr == 1) { rng.setSeed ((int64) hmSeed.load()); if (seq == 2) rollKey ((int64_t) std::floor (chunkTime / 0.020)); else newHumanizeValues(); }
        else if (seq == 2) rollKey (hmKey.load());
    }
    if (hmOn && ! hmWasOn) { hmActive = true; if (gateMode || ! hmHaveValues) newHumanizeValues(); hmArmed = hmEnv >= thrLin; hmBelow = 0; hmLed.store (false); }
    if (! hmOn && hmWasOn) { hmActive = false; hmLed.store (false); }
    hmWasOn = hmOn;
    if (hmMode != hmLastMode) { hmLastMode = hmMode; hmArmed = hmEnv >= thrLin; hmBelow = 0; hmLed.store (false); if (hmOn && ! hmHaveValues) newHumanizeValues(); }
    for (int i = 0; i < m; ++i)
    {
        hmMs += (mn[i] * mn[i] - hmMs) * kRms;
        hmEnv = std::sqrt (hmMs);
        if (! hmOn || ! gateMode) continue;
        if (hmEnv < thrLin)
        {
            ++hmBelow;
            if (hmArmed && hmBelow >= needS) { rollHumanize (chunkTime + (double) i / sr); hmArmed = false; hmLed.store (true); }
        }
        else { hmBelow = 0; hmArmed = true; hmLed.store (false); }
    }
    hmEnvDb.store (vd::gainToDb (hmEnv));

    // humanize LFO (only runs in LFO mode)
    const bool hmSyncOn = *pHmSync > 0.5f;
    const int hmStep = (int) std::lround (*pHmLfoNote);
    const double hmRate = hmSyncOn ? (double) vd::lfoStepHz (hmStep, bpm) : (double) *pHmLfoRate;
    const double hmP = vd::lfoPeriod ((int) *pHmLfoShape);
    if (hmSyncOn && ppqValid) { hmLfoPhase = chunkPpq / (double) vd::lfoStepBeats (hmStep); hmLfoPhase -= std::floor (hmLfoPhase / hmP) * hmP; }
    const double hmMidInc = hmRate / sr * (double) m * 0.5;
    { const double d = hmLfoPhase + *pHmLfoOff / 360.0; hmLfoPhaseUi.store ((float) (d - std::floor (d))); }

    const float kHm = 1.f - std::exp (-(float) m / (0.15f * (float) sr));
    const float amt = *pHmAmount * 0.01f;
    const float warpDepth = jlimit (0.1f, 1.f, pHmWarp->load() * 0.1f);
    for (int v = 0; v < vd::kVoices; ++v)
    {
        for (int k = 0; k < 3; ++k)
        {
            const float tgt = hmActive ? hmTargetR[v][k] : 0.f;
            hmSmoothR[v][k] += (tgt - hmSmoothR[v][k]) * kHm;
        }
        float env = 1.f;
        if (hmMode == 2)
        {
            double ph = hmLfoPhase + hmMidInc + *pHmLfoOff / 360.0 + (nActive > 0 ? (double) rank[(size_t) v] / nActive * (*pHmLfoPhase * 0.01) : 0.0); ph -= std::floor (ph / hmP) * hmP;
            // WARP level = LFO depth: 1 = a faint wobble around the drawn values, 5 = swings 0..1, TRANS = swings -1..+1 (twice as wild)
            env = 1.f + warpDepth * (vd::lfoValueAbs ((int) *pHmLfoShape, ph) - 1.f);
        }
        hmUi[(size_t) v][0].store (hmSmoothR[v][0] * amt * env * (*pHmPan * 0.01f));
        hmUi[(size_t) v][1].store (hmSmoothR[v][1] * amt * env * (*pHmDelay * 0.01f) * vd::kMaxDelayMs);
        hmUi[(size_t) v][2].store (hmSmoothR[v][2] * amt * env * (*pHmDetune * 0.01f) * 50.f);
    }
    hmLfoPhase += hmRate / sr * (double) m; hmLfoPhase -= std::floor (hmLfoPhase / hmP) * hmP;

    // ---- LFO (global) : delay-line part + engine part
    const bool lfoOn = *pLfoOn > 0.5f;
    const bool lfoSyncOn = *pLfoSync > 0.5f;
    const int lfoStep = (int) std::lround (*pLfoNote);
    const float lfoRate = lfoSyncOn ? vd::lfoStepHz (lfoStep, bpm) : pLfoRate->load(), lfoAmt = pLfoAmount->load();
    const double lfoP = vd::lfoPeriod ((int) *pLfoShape);                       // 1 cycle, or the 16-cycle pattern of the random shapes
    if (lfoSyncOn && ppqValid) { lfoPhase = chunkPpq / (double) vd::lfoStepBeats (lfoStep); lfoPhase -= std::floor (lfoPhase / lfoP) * lfoP; }
    if (lfoOn) lfoTable.build ((int) *pLfoShape, lfoAmt);
    float w = 0.f, delayScale = 0.f;
    if (lfoRate > 0.001f && lfoTable.shape >= 0 && activeLatencyMode != 2)
    {
        const double reserveSec = (double) reserveSamples / sr, swing = (double) lfoTable.maxAbs / lfoRate;
        w = swing > 1.0e-12 ? (float) jmin (1.0, reserveSec / swing) : 1.f;
        delayScale = w * (float) (sr / lfoRate);
    }

    // ---- targets for each voice

    for (size_t i = 0; i < (size_t) m; ++i) { wetL[i] = 0.f; wetR[i] = 0.f; }

    // ---- effective values of every voice, then the Phase Gap (minimum delay distance between the active voices)
    std::array<vd::Effective, vd::kVoices> eff {};
    {
        for (int v = 0; v < vd::kVoices; ++v)
        {
            eff[(size_t) v] = vd::effectiveValues (readVoice (v), g, { hmUi[(size_t) v][0].load(), hmUi[(size_t) v][1].load(), hmUi[(size_t) v][2].load() }, true);
            gapUi[(size_t) v].store (0.f); panGapUi[(size_t) v].store (0.f);
        }
        {   // Pan Gap: minimum pan distance between the active voices (same method as the Phase Gap, on the pan axis 0..200 %)
            int who[vd::kVoices]; int cnt = 0;
            for (int s = 0; s < vd::kVoices; ++s) { const int v = panOrder[(size_t) s]; if (*vp[(size_t) v].on > 0.5f) who[cnt++] = v; }
            const float pg = jmin ((float) *pPanGap, cnt >= 2 ? (float) std::floor (200.0 / cnt) : 0.f);
            if (pg > 0.5f && cnt >= 2)
            {
                const float hyst = jmax (pg, 4.f) * 0.01f;
                for (int pass = 0, sw = 1; sw && pass < vd::kVoices; ++pass)
                {
                    sw = 0;
                    for (int k = 0; k + 1 < cnt; ++k)
                        if (eff[(size_t) who[k]].pan > eff[(size_t) who[k + 1]].pan + hyst) { std::swap (who[k], who[k + 1]); sw = 1; }
                }
                { int k = 0; for (int s = 0; s < vd::kVoices; ++s) if (*vp[(size_t) panOrder[(size_t) s]].on > 0.5f) panOrder[(size_t) s] = who[k++]; }
                float tt[vd::kVoices];
                for (int i = 0; i < cnt; ++i) tt[i] = eff[(size_t) who[i]].pan * 100.f + 100.f;
                vd::applyPhaseGap (tt, cnt, pg, false, 200.f, true);
                for (int i = 0; i < cnt; ++i)
                {
                    const float np = jlimit (-1.f, 1.f, (tt[i] - 100.f) * 0.01f);
                    panGapUi[(size_t) who[i]].store (np - eff[(size_t) who[i]].pan); eff[(size_t) who[i]].pan = np;
                }
            }
        }
        const float gapMs = *pGap;
        if (gapMs > 0.001f)
        {
            // voices keep their order; two neighbours only swap when they clearly want to (by more than the gap) - avoids dots flipping around
            int who[vd::kVoices]; int cnt = 0;
            for (int s = 0; s < vd::kVoices; ++s) { const int v = gapOrder[(size_t) s]; if (*vp[(size_t) v].on > 0.5f) who[cnt++] = v; }
            const float hyst = jmax (gapMs, 2.f);
            for (int pass = 0, sw = 1; sw && pass < vd::kVoices; ++pass)
            {
                sw = 0;
                for (int k = 0; k + 1 < cnt; ++k)
                    if (eff[(size_t) who[k]].delayMs > eff[(size_t) who[k + 1]].delayMs + hyst) { std::swap (who[k], who[k + 1]); sw = 1; }
            }
            { int k = 0; for (int s = 0; s < vd::kVoices; ++s) if (*vp[(size_t) gapOrder[(size_t) s]].on > 0.5f) gapOrder[(size_t) s] = who[k++]; }
            float tt[vd::kVoices];
            for (int i = 0; i < cnt; ++i) tt[i] = eff[(size_t) who[i]].delayMs;
            vd::applyPhaseGap (tt, cnt, gapMs, false, vd::kMaxDelayMs, true);      // only the added voices count, not the dry signal
            for (int i = 0; i < cnt; ++i)
            {
                const float d = tt[i] - eff[(size_t) who[i]].delayMs;
                eff[(size_t) who[i]].delayMs = tt[i]; gapUi[(size_t) who[i]].store (d);
            }
        }
    }
    for (int v = 0; v < vd::kVoices; ++v)
    {
        const auto vv = readVoice (v);
        const auto e = eff[(size_t) v];
        vd::VoiceTarget t;
        t.active = vv.on;
        t.levelGain = vd::dbToGain (e.levelDb);
        vd::panGains (e.pan, t.panL, t.panR);
        t.delaySamples = (float) (e.delayMs * 0.001 * sr);
        t.detuneCents = e.detuneC;

        vd::LfoContext lc;
        lc.on = lfoOn; lc.shape = (int) *pLfoShape; lc.phase0 = lfoPhase; lc.period = lfoP; lc.phaseInc = lfoRate / sr;
        lc.voiceOffset = *pLfoOff / 360.0 + (nActive > 0 ? (double) rank[(size_t) v] / nActive * (*pLfoPhase * 0.01) : 0.0);
        lc.amountCents = lfoAmt; lc.delayScale = delayScale; lc.engineWeight = 1.f - w;
        lc.table = lfoTable.shape >= 0 ? &lfoTable : nullptr;
        voices[(size_t) v].process (mn, m, wetL.data(), wetR.data(), t, lc);
    }
    lfoPhase += lfoRate / sr * m; lfoPhase -= std::floor (lfoPhase / lfoP) * lfoP; { const double d = lfoPhase + *pLfoOff / 360.0; lfoPhaseUi.store ((float) (d - std::floor (d))); }

    // ---- EQ on the wet signal only
    {   // ---- FX slots, wired by their pins (see FxRoute); the paths that end in the EQ path are lined up and added
        bool on[3], inB[3], outB[3]; int lat[3];
        for (int k = 0; k < 3; ++k) { on[k] = fxSlots[(size_t) k].selected(); inB[k] = *pFxInb[(size_t) k] > 0.5f; outB[k] = *pFxOutb[(size_t) k] > 0.5f; lat[k] = fxSlots[(size_t) k].latency(); }
        const auto rt = vd::computeFxRoute (on, inB, outB, lat);
        if (rt.anyActive)
        {
            std::fill (fxSendL.begin(), fxSendL.begin() + m, 0.f); std::fill (fxSendR.begin(), fxSendR.begin() + m, 0.f);
            for (int k = 0; k < 3; ++k)
            {
                if (! on[k]) continue;
                const int sIdx = rt.src[k];
                const float* inL = sIdx < 0 ? wetL.data() : fxBuf[(size_t) (2 * sIdx)].data();
                const float* inR = sIdx < 0 ? wetR.data() : fxBuf[(size_t) (2 * sIdx + 1)].data();
                float* oL = fxBuf[(size_t) (2 * k)].data(); float* oR = fxBuf[(size_t) (2 * k + 1)].data();
                fxSlots[(size_t) k].process (inL, inR, oL, oR, m, fxTmpL.data(), fxTmpR.data());
                if (! rt.toEq[k]) continue;
                auto& aL = fxAlign[(size_t) (2 * k)]; auto& aR = fxAlign[(size_t) (2 * k + 1)]; int& pos = fxAlignPos[(size_t) k]; const int d = rt.align[k];
                for (int i = 0; i < m; ++i)
                {
                    aL[(size_t) pos] = oL[i]; aR[(size_t) pos] = oR[i];
                    const size_t rp = (size_t) ((pos - d) & 1023);
                    fxSendL[(size_t) i] += aL[rp]; fxSendR[(size_t) i] += aR[rp]; pos = (pos + 1) & 1023;
                }
            }
            std::copy (fxSendL.begin(), fxSendL.begin() + m, wetL.begin()); std::copy (fxSendR.begin(), fxSendR.begin() + m, wetR.begin());
        }
    }
    eq.setParams (readEQ());
    {
        const float eqT = *pEqOn > 0.5f ? 1.f : 0.f;
        if (eqT > 0.5f && eqMix >= 1.f)  eq.process (wetL.data(), wetR.data(), m);
        else if (eqT < 0.5f && eqMix <= 0.f) { /* EQ bypassed: wet passes untouched */ }
        else                                  // short crossfade so switching the EQ doesn't click (EQ keeps running)
        {
            std::copy (wetL.begin(), wetL.begin() + m, eqTmpL.begin()); std::copy (wetR.begin(), wetR.begin() + m, eqTmpR.begin());
            eq.process (eqTmpL.data(), eqTmpR.data(), m);
            const float step = 1.f / (0.01f * (float) sr);
            for (int i = 0; i < m; ++i)
            {
                eqMix += jlimit (-step, step, eqT - eqMix);
                wetL[(size_t) i] += (eqTmpL[(size_t) i] - wetL[(size_t) i]) * eqMix;
                wetR[(size_t) i] += (eqTmpR[(size_t) i] - wetR[(size_t) i]) * eqMix;
            }
        }
    }

    // ---- sum with the latency-aligned dry signal
    const float dT = *pDryMute > 0.5f ? 0.f : vd::dbToGain (*pDry), wT = *pWetMute > 0.5f ? 0.f : vd::dbToGain (*pWet),
                oT = *pOutMute > 0.5f ? 0.f : vd::dbToGain (*pOut);
    if (dryG < 0.f) { dryG = dT; wetG = wT; outG = oT; }
    const float k = 1.f - std::exp (-1.f / (0.005f * (float) sr));
    const long Ld = totalLatency.load();
    float pkDry = 0.f, pkWet = 0.f, pkOut = 0.f;
    float* dl = dryBuf[0].data(); float* dr = dryBuf[1].data();
    for (int i = 0; i < m; ++i)
    {
        dl[dryW & dryMask] = l[i]; dr[dryW & dryMask] = r[i];
        const float xl = dl[(dryW - Ld) & dryMask], xr = dr[(dryW - Ld) & dryMask];
        ++dryW;
        dryG += (dT - dryG) * k; wetG += (wT - wetG) * k; outG += (oT - outG) * k;
        const float a = xl * dryG, b = xr * dryG, c = wetL[(size_t) i] * wetG, d = wetR[(size_t) i] * wetG;
        const float ol = (a + c) * outG, orr = (b + d) * outG;
        pkDry = jmax (pkDry, std::abs (a), std::abs (b)); pkWet = jmax (pkWet, std::abs (c), std::abs (d));
        pkOut = jmax (pkOut, std::abs (ol), std::abs (orr));
        l[i] = ol; r[i] = orr;
        corrLR += (double) ol * (double) orr; corrEnergy += 0.5 * ((double) ol * ol + (double) orr * orr);
    }
    {   // slow-moving mono fold-down check:  E(mono) / E(stereo) = (1 + c) / 2 with c = 2 L.R / (L^2 + R^2)
        const double kc = std::exp (-(double) m / (0.4 * sr));
        corrLR *= kc; corrEnergy *= kc;
        if (corrEnergy > 1.0e-9)
        {
            const double c = jlimit (-1.0, 1.0, corrLR / corrEnergy);
            corrUi.store ((float) c);
            monoLossDb.store ((float) jmax (-60.0, 10.0 * std::log10 (jmax (1.0e-6, 0.5 * (1.0 + c)))));
        }
    }
    if (pkDry > dryPeak.load()) dryPeak.store (pkDry);
    if (pkWet > wetPeak.load()) wetPeak.store (pkWet);
    if (pkOut > outPeak.load()) outPeak.store (pkOut);
}

// ------------------------------------------------------------------------------------------------ state
void PhaseRemodulatorProcessor::getStateInformation (MemoryBlock& dest)
{
    auto state = apvts.copyState();
    {   // the current random Humanize values are part of the project (so a recalled mix sounds the same)
        String o; for (int v = 0; v < vd::kVoices; ++v) for (int k = 0; k < 3; ++k) o << String (hmTargetR[v][k], 4) << " ";
        state.setProperty ("hmOffsets", o.trim(), nullptr);
        state.setProperty ("hmSeed", String (hmSeed.load()), nullptr);
        String s; { const SpinLock::ScopedLockType l (saltLock); for (const auto& kv : hmSalts) s << String (kv.first) << ":" << String (kv.second) << ";"; }
        state.setProperty ("hmSalts", s, nullptr);
    }
    if (auto xml = state.createXml()) copyXmlToBinary (*xml, dest);
}
void PhaseRemodulatorProcessor::setStateInformation (const void* data, int size)
{
    if (auto xml = getXmlFromBinary (data, size))
        if (xml->hasTagName (apvts.state.getType().toString()) || xml->hasTagName ("VocalDoubler"))        // "VocalDoubler": sessions from before the rename
        {
            xml->setTagName (apvts.state.getType().toString());
            vd::migrateLegacyIds (*xml);                                      // sessions saved when DELAY was still called TIMING
            apvts.replaceState (ValueTree::fromXml (*xml)); presets.markClean(); history.reset();
            if (apvts.state.hasProperty ("hmSeed")) hmSeed.store ((uint32_t) apvts.state.getProperty ("hmSeed").toString().getLargeIntValue());
            {   // per-position re-rolls (dice 2)
                const SpinLock::ScopedLockType l (saltLock); hmSalts.clear();
                StringArray e; e.addTokens (apvts.state.getProperty ("hmSalts", "").toString(), ";", ""); e.removeEmptyStrings();
                for (const auto& it : e) { const int c = it.indexOfChar (':'); if (c > 0) hmSalts[it.substring (0, c).getLargeIntValue()] = (uint32_t) it.substring (c + 1).getLargeIntValue(); }
            }
            rng.setSeed ((int64) hmSeed.load());
            StringArray t; t.addTokens (apvts.state.getProperty ("hmOffsets", "").toString(), " ", "");
            t.removeEmptyStrings();
            if (t.size() == vd::kVoices * 3)
            {
                for (int i = 0; i < t.size(); ++i) { hmTargetR[i / 3][i % 3] = jlimit (-1.f, 1.f, t[i].getFloatValue()); hmSmoothR[i / 3][i % 3] = hmTargetR[i / 3][i % 3]; }
                hmHaveValues = true;
            }
        }
}

AudioProcessorEditor* PhaseRemodulatorProcessor::createEditor() { return new PhaseRemodulatorEditor (*this); }

// ------------------------------------------------------------------------------------------------ group buttons
float PhaseRemodulatorProcessor::getReal (const String& paramId) const
{
    auto* p = apvts.getParameter (paramId);
    return p->convertFrom0to1 (p->getValue());
}
void PhaseRemodulatorProcessor::setNormalisedWithGesture (const String& paramId, float norm)
{
    auto* p = apvts.getParameter (paramId);
    p->beginChangeGesture(); p->setValueNotifyingHost (jlimit (0.f, 1.f, norm)); p->endChangeGesture();
}
void PhaseRemodulatorProcessor::setReal (const String& paramId, float real)
{
    setNormalisedWithGesture (paramId, apvts.getParameter (paramId)->convertTo0to1 (real));
}

std::vector<int> PhaseRemodulatorProcessor::activeVoices() const
{
    std::vector<int> a;
    for (int v = 0; v < vd::kVoices; ++v) if (*vp[(size_t) v].on > 0.5f) a.push_back (v);
    return a;
}

void PhaseRemodulatorProcessor::groupReset (vd::Group g)
{
    for (int v : activeVoices())
    {
        const auto pid = vd::id::voice (v, vd::groupParamName (g));
        if (g == vd::Group::Delay && delaySynced (v)) { setVoiceReal (v, g, 0.f); continue; }
        setNormalisedWithGesture (pid, apvts.getParameter (pid)->getDefaultValue());
    }
}

static void minMax (const PhaseRemodulatorProcessor& p, const std::vector<int>& act, vd::Group g, float& lo, float& hi)
{
    lo = 1.0e9f; hi = -1.0e9f;
    for (int v : act) { const float x = p.voiceReal (v, g); lo = jmin (lo, x); hi = jmax (hi, x); }
}

void PhaseRemodulatorProcessor::groupRandom (vd::Group g)
{
    const auto act = activeVoices();
    if (act.empty()) return;
    float lo, hi; minMax (*this, act, g, lo, hi);
    for (int v : act) setVoiceReal (v, g, lo + Random::getSystemRandom().nextFloat() * (hi - lo));
}

std::pair<float, float> PhaseRemodulatorProcessor::groupRange (vd::Group g) const
{
    const auto act = activeVoices();
    if (act.empty()) return { 0.f, 0.f };
    float lo, hi; minMax (*this, act, g, lo, hi);
    return { lo, hi };
}

void PhaseRemodulatorProcessor::groupRandom (vd::Group g, float lo, float hi)
{
    if (lo > hi) std::swap (lo, hi);
    for (int v : activeVoices()) setVoiceReal (v, g, lo + Random::getSystemRandom().nextFloat() * (hi - lo));
}

void PhaseRemodulatorProcessor::groupSpread (vd::Group g)
{
    const auto r = groupRange (g);
    groupSpread (g, g == vd::Group::Pan ? vd::SpreadMode::RampUp : vd::SpreadMode::Random, r.first, r.second);
}

void PhaseRemodulatorProcessor::groupSpread (vd::Group g, vd::SpreadMode mode, float lo, float hi)
{
    const auto act = activeVoices();
    const int n = (int) act.size();
    if (n < 2) return;
    if (lo > hi) std::swap (lo, hi);
    std::vector<float> vals;
    for (int i = 0; i < n; ++i) vals.push_back (lo + (hi - lo) * (float) i / (float) (n - 1));
    if (mode == vd::SpreadMode::RampDown) std::reverse (vals.begin(), vals.end());
    else if (mode == vd::SpreadMode::Random)
        for (int i = n - 1; i > 0; --i) std::swap (vals[(size_t) i], vals[(size_t) Random::getSystemRandom().nextInt (i + 1)]);
    for (int i = 0; i < n; ++i) setVoiceReal (act[(size_t) i], g, vals[(size_t) i]);
}

void PhaseRemodulatorProcessor::groupSetAll (vd::Toggle t, bool on)
{
    for (int v : activeVoices()) setNormalisedWithGesture (vd::id::voice (v, vd::toggleParamName (t)), on ? 1.f : 0.f);
}
void PhaseRemodulatorProcessor::setAllVoicesOn (bool on)
{
    for (int v = 0; v < vd::kVoices; ++v) setNormalisedWithGesture (vd::id::voice (v, vd::id::on), on ? 1.f : 0.f);
}
void PhaseRemodulatorProcessor::setAllSync (bool on)
{
    for (int v : activeVoices()) setNormalisedWithGesture (vd::id::voice (v, vd::id::delaySync), on ? 1.f : 0.f);
}
bool PhaseRemodulatorProcessor::allActiveHave (vd::Toggle t) const
{
    const auto act = activeVoices();
    if (act.empty()) return false;
    for (int v : act) if (getReal (vd::id::voice (v, vd::toggleParamName (t))) < 0.5f) return false;
    return true;
}
bool PhaseRemodulatorProcessor::isLinked (vd::Group g) const { return getReal (vd::groupLinkId (g)) > 0.5f; }

void PhaseRemodulatorProcessor::applyLinked (int src, vd::Group g, float delta, bool force)
{
    if ((! force && ! isLinked (g)) || delta == 0.f) return;
    for (int v : activeVoices())
    {
        if (v == src) continue;
        setVoiceReal (v, g, voiceReal (v, g) + delta);
    }
}

vd::FxRoute PhaseRemodulatorProcessor::fxRoute() const
{
    bool on[3], inB[3], outB[3]; int lat[3];
    for (int k = 0; k < 3; ++k) { on[k] = fxSlots[(size_t) k].selected(); inB[k] = *pFxInb[(size_t) k] > 0.5f; outB[k] = *pFxOutb[(size_t) k] > 0.5f; lat[k] = fxSlots[(size_t) k].latency(); }
    return vd::computeFxRoute (on, inB, outB, lat);
}
