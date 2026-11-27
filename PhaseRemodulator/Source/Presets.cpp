#include "Presets.h"
#include "Params.h"

using namespace juce;

namespace vd
{
namespace
{
struct FactoryPreset { const char* name; std::vector<std::pair<String, float>> values; };

void voiceSet (std::vector<std::pair<String, float>>& v, int i, float pan, float delay, float detune, float level)
{
    v.push_back ({ id::voice (i, id::on), 1.f });  v.push_back ({ id::voice (i, id::pan), pan });
    v.push_back ({ id::voice (i, id::delay), delay }); v.push_back ({ id::voice (i, id::detune), detune });
    v.push_back ({ id::voice (i, id::level), level });
}

const std::vector<FactoryPreset>& factory()
{
    static const std::vector<FactoryPreset> f = []
    {
        std::vector<FactoryPreset> r;
        r.push_back ({ "Init (defaults)", {} });
        {   std::vector<std::pair<String, float>> v;
            voiceSet (v, 0, -0.45f, 18.f, 7.f, -3.f); voiceSet (v, 1, 0.45f, 24.f, -8.f, -3.f); v.push_back ({ id::wet, -5.f });
            r.push_back ({ "Tight Double", v }); }
        {   std::vector<std::pair<String, float>> v;
            voiceSet (v, 0, -0.9f, 14.f, 9.f, -5.f); voiceSet (v, 1, -0.35f, 22.f, -11.f, -5.f);
            voiceSet (v, 2, 0.35f, 30.f, 6.f, -5.f); voiceSet (v, 3, 0.9f, 40.f, -8.f, -5.f);
            v.push_back ({ id::hmOn, 1.f }); v.push_back ({ id::hmAmount, 25.f });
            r.push_back ({ "Wide Quad", v }); }
        {   std::vector<std::pair<String, float>> v;
            voiceSet (v, 0, -0.3f, 9.f, 5.f, -9.f); voiceSet (v, 1, 0.3f, 13.f, -6.f, -9.f); voiceSet (v, 2, 0.f, 17.f, 3.f, -9.f);
            v.push_back ({ id::lfoOn, 1.f }); v.push_back ({ id::lfoRate, 0.25f }); v.push_back ({ id::lfoAmount, 5.f }); v.push_back ({ id::wet, -7.f });
            r.push_back ({ "Subtle Thickener", v }); }
        {   std::vector<std::pair<String, float>> v;
            const float pans[8] = { -1.f, -0.7f, -0.4f, -0.15f, 0.15f, 0.4f, 0.7f, 1.f };
            const float tims[8] = { 22.f, 35.f, 48.f, 60.f, 40.f, 55.f, 72.f, 88.f };
            const float dets[8] = { 12.f, -18.f, 25.f, -9.f, 15.f, -28.f, 33.f, -21.f };
            for (int i = 0; i < 8; ++i) voiceSet (v, i, pans[i], tims[i], dets[i], -8.f);
            v.push_back ({ id::hmOn, 1.f }); v.push_back ({ id::hmAmount, 40.f }); v.push_back ({ id::hmThr, -36.f });
            v.push_back ({ id::lfoOn, 1.f }); v.push_back ({ id::lfoRate, 0.4f }); v.push_back ({ id::lfoAmount, 8.f }); v.push_back ({ id::wet, -5.f });
            r.push_back ({ "Choir 8", v }); }
        {   std::vector<std::pair<String, float>> v;
            voiceSet (v, 0, 0.2f, 38.f, 0.f, -2.f);
            v.push_back ({ id::lfoOn, 1.f }); v.push_back ({ id::lfoRate, 0.35f }); v.push_back ({ id::lfoAmount, 12.f });
            r.push_back ({ "ADT Classic", v }); }
        {   std::vector<std::pair<String, float>> v;
            voiceSet (v, 0, -1.f, 22.f, 3.f, -6.f); voiceSet (v, 1, 1.f, 30.f, -3.f, -6.f);
            r.push_back ({ "Haas Widener", v }); }
        return r;
    }();
    return f;
}
}

PresetManager::PresetManager (AudioProcessorValueTreeState& s) : apvts (s), folder (defaultUserFolder()) {}

File PresetManager::defaultUserFolder()
{
    const auto docs = File::getSpecialLocation (File::userDocumentsDirectory);
    const auto oldDir = docs.getChildFile ("VocalDoubler"), newDir = docs.getChildFile ("PhaseRemodulator");
    if (oldDir.isDirectory() && ! newDir.exists()) oldDir.moveFileTo (newDir);          // presets from before the rename
    return newDir.getChildFile ("Presets");
}

String PresetManager::sanitise (const String& name)
{
    auto n = name.trim().removeCharacters ("\\/:*?\"<>|");
    return n.isEmpty() ? String ("Preset") : n.substring (0, 64);
}

int PresetManager::numFactory() { return (int) factory().size(); }
String PresetManager::factoryName (int i) { return factory()[(size_t) i].name; }

bool PresetManager::includes (const String& pid) const
{
    return ! (pid == id::inMeter || pid == id::outMeter || pid == id::latency || pid.startsWith ("link_"));
}

std::vector<PresetManager::Value> PresetManager::currentValues() const
{
    std::vector<Value> out;
    for (auto* p : apvts.processor.getParameters())
        if (auto* rp = dynamic_cast<RangedAudioParameter*> (p))
            if (includes (rp->paramID)) out.push_back ({ rp->paramID, rp->convertFrom0to1 (rp->getValue()) });
    return out;
}

void PresetManager::apply (const std::vector<Value>& overrides)
{
    for (auto* p : apvts.processor.getParameters())
        if (auto* rp = dynamic_cast<RangedAudioParameter*> (p))
        {
            if (! includes (rp->paramID)) continue;
            float norm = rp->getDefaultValue();
            for (const auto& o : overrides) if (o.id == rp->paramID) { norm = rp->convertTo0to1 (o.real); break; }
            rp->beginChangeGesture(); rp->setValueNotifyingHost (jlimit (0.f, 1.f, norm)); rp->endChangeGesture();
        }
}

void PresetManager::snapshotNow()
{
    snapshot.clear();
    for (auto* p : apvts.processor.getParameters()) if (auto* rp = dynamic_cast<RangedAudioParameter*> (p)) snapshot.push_back (includes (rp->paramID) ? rp->getValue() : 0.f);
}

bool PresetManager::isModified() const
{
    size_t i = 0;
    if (snapshot.empty()) return false;
    for (auto* p : apvts.processor.getParameters())
        if (auto* rp = dynamic_cast<RangedAudioParameter*> (p))
        {
            if (i >= snapshot.size()) return true;
            if (includes (rp->paramID) && std::abs (rp->getValue() - snapshot[i]) > 1.0e-4f) return true;
            ++i;
        }
    return false;
}

void PresetManager::setCurrent (const String& name, bool user)
{
    apvts.state.setProperty ("presetName", name, nullptr);
    apvts.state.setProperty ("presetUser", user, nullptr);
    snapshotNow();
}

String PresetManager::currentName() const { return apvts.state.getProperty ("presetName", "Init (defaults)").toString(); }
bool PresetManager::currentIsUser() const { return (bool) apvts.state.getProperty ("presetUser", false); }

std::vector<PresetEntry> PresetManager::list() const
{
    std::vector<PresetEntry> out;
    for (int i = 0; i < numFactory(); ++i) { PresetEntry e; e.name = factoryName (i); e.factory = true; e.factoryIndex = i; out.push_back (e); }
    Array<File> files; folder.findChildFiles (files, File::findFiles, false, "*.vdpreset");
    std::vector<PresetEntry> user;
    for (auto& f : files) { PresetEntry e; e.name = f.getFileNameWithoutExtension(); e.file = f; user.push_back (e); }
    std::sort (user.begin(), user.end(), [] (const PresetEntry& a, const PresetEntry& b) { return a.name.compareIgnoreCase (b.name) < 0; });
    out.insert (out.end(), user.begin(), user.end());
    return out;
}

bool PresetManager::loadFactory (int index)
{
    if (index < 0 || index >= numFactory()) return false;
    std::vector<Value> v; for (const auto& kv : factory()[(size_t) index].values) v.push_back ({ kv.first, kv.second });
    apply (v); setCurrent (factoryName (index), false); return true;
}

bool PresetManager::load (const PresetEntry& e)
{
    if (e.factory) return loadFactory (e.factoryIndex);
    auto xml = XmlDocument::parse (e.file);
    if (xml == nullptr || ! xml->hasTagName ("VDPreset")) return false;
    std::vector<Value> v;
    for (auto* p : xml->getChildWithTagNameIterator ("P")) v.push_back ({ vd::migrateLegacyId (p->getStringAttribute ("id")), (float) p->getDoubleAttribute ("v") });
    apply (v); setCurrent (e.name, true); return true;
}

bool PresetManager::saveUser (const String& name)
{
    const auto n = sanitise (name);
    if (! folder.createDirectory()) return false;
    XmlElement xml ("VDPreset"); xml.setAttribute ("name", n); xml.setAttribute ("version", 1);
    for (const auto& v : currentValues()) { auto* p = xml.createNewChildElement ("P"); p->setAttribute ("id", v.id); p->setAttribute ("v", (double) v.real); }
    if (! xml.writeTo (fileFor (n))) return false;
    setCurrent (n, true); return true;
}

bool PresetManager::deleteUser (const String& name)
{
    const bool ok = fileFor (name).deleteFile();
    if (ok && currentName() == name && currentIsUser()) apvts.state.setProperty ("presetUser", false, nullptr);
    return ok;
}
}
