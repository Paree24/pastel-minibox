#include "PresetBank.h"
#include "devices/SampleSlot.h"
#include "devices/sampler/SamplerDevice.h"
#include "devices/drumsampler/DrumSamplerDevice.h"
#include <map>

namespace mb::presets
{
namespace
{
void setSamples (DeviceProcessor& d, const juce::StringArray& refs, bool sync)
{
    if (d.type() == DeviceType::Sampler)
    {
        auto& s = static_cast<SamplerDevice&> (d);
        for (int z = 0; z < SamplerDevice::kZones; ++z) s.loadZone (z, z < refs.size() ? refs[z] : juce::String(), sync);
    }
    else if (d.type() == DeviceType::DrumSampler)
    {
        auto& s = static_cast<DrumSamplerDevice&> (d);
        for (int p = 0; p < DrumSamplerDevice::kPads; ++p) s.loadPad (p, p < refs.size() ? refs[p] : juce::String(), sync);
    }
}

/** "NNN Name [Family].mbx-id" */
bool parseFactoryName (const juce::String& fn, int& index, juce::String& name, juce::String& family)
{
    if (fn.length() < 6 || ! juce::CharacterFunctions::isDigit (fn[0]) || ! juce::CharacterFunctions::isDigit (fn[1])
        || ! juce::CharacterFunctions::isDigit (fn[2]) || fn[3] != ' ')
        return false;
    index = fn.substring (0, 3).getIntValue();
    auto rest = fn.substring (4).upToLastOccurrenceOf (".", false, false).trim();
    family = {};
    const int ob = rest.lastIndexOfChar ('[');
    if (ob > 0 && rest.endsWithChar (']'))
    {
        family = rest.substring (ob + 1, rest.length() - 1).trim();
        rest = rest.substring (0, ob).trim();
    }
    name = rest;
    return name.isNotEmpty();
}

std::map<int, std::vector<PresetInfo>>& cache()
{
    static std::map<int, std::vector<PresetInfo>> c;
    return c;
}
} // namespace

juce::File factoryDir (DeviceType t) { return mb::factoryDir().getChildFile ("presets").getChildFile (deviceTypeId (t)); }

juce::File& userRootOverride() { static juce::File f; return f; }

void setUserRootForTest (const juce::File& root) { userRootOverride() = root; rescan(); }

juce::File userDir (DeviceType t)
{
    const auto root = userRootOverride() != juce::File() ? userRootOverride()
                                                         : juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile ("Minibox Presets");
    // user folders keep the original device names, so existing user presets stay where they are
    return root.getChildFile (t == DeviceType::Mono ? juce::String ("Mono") : t == DeviceType::Poly ? juce::String ("Poly") : deviceTypeName (t));
}

juce::File shadowDir (DeviceType t) { return userDir (t).getChildFile ("Factory"); }

juce::String fileExtension (DeviceType t) { return ".mbx-" + deviceTypeId (t); }

void rescan() { cache().clear(); }

const std::vector<PresetInfo>& factory (DeviceType t)
{
    auto it = cache().find ((int) t);
    if (it != cache().end()) return it->second;
    std::map<int, PresetInfo> byIndex;
    auto collect = [&] (const juce::File& dir, bool shadowed)
    {
        if (! dir.isDirectory()) return;
        for (auto& f : dir.findChildFiles (juce::File::findFiles, false, "*" + fileExtension (t)))
        {
            PresetInfo p;
            if (! parseFactoryName (f.getFileName(), p.index, p.name, p.family)) continue;
            p.factory = true; p.shadowed = shadowed; p.file = f;
            byIndex[p.index] = p;
        }
    };
    collect (factoryDir (t), false);
    collect (shadowDir (t), true);   // the user's overwrites replace the shipped files
    auto& out = cache()[(int) t];
    for (auto& [i, p] : byIndex) out.push_back (p);
    return out;
}

std::vector<PresetInfo> user (DeviceType t)
{
    std::vector<PresetInfo> out;
    for (auto& f : userDir (t).findChildFiles (juce::File::findFiles, false, "*" + fileExtension (t)))
    {
        PresetInfo p;
        p.name = f.getFileNameWithoutExtension();
        p.family = "User";
        p.factory = false; p.file = f;
        out.push_back (p);
    }
    std::sort (out.begin(), out.end(), [] (const PresetInfo& a, const PresetInfo& b) { return a.name.compareIgnoreCase (b.name) < 0; });
    return out;
}

std::vector<PresetInfo> list (DeviceType t)
{
    auto out = factory (t);
    for (auto& p : user (t)) out.push_back (p);
    return out;
}

std::vector<juce::String> families (DeviceType t)
{
    std::vector<juce::String> fams;
    for (auto& p : factory (t))
        if (p.family.isNotEmpty() && std::find (fams.begin(), fams.end(), p.family) == fams.end()) fams.push_back (p.family);
    return fams;
}

bool apply (DeviceProcessor& d, const PresetInfo& info, bool syncSamples)
{
    const auto json = juce::JSON::parse (info.file);
    if (! json.isObject() || deviceTypeFromId (json.getProperty ("type", "").toString()) != d.type()) return false;
    d.resetToDefaults();
    if (auto* vals = json.getProperty ("values", {}).getDynamicObject())
        for (auto& prop : vals->getProperties()) d.set (prop.name.toString(), (float) prop.value);
    d.setMacroString (json.getProperty ("macros", "").toString());
    juce::StringArray refs;
    if (auto* arr = json.getProperty ("samples", {}).getArray()) for (auto& s : *arr) refs.add (s.toString());
    if (d.type() == DeviceType::Sampler || d.type() == DeviceType::DrumSampler) setSamples (d, refs, syncSamples);
    d.presetName = info.name;
    return true;
}

void loadDefault (DeviceProcessor& d, bool syncSamples)
{
    const auto& f = factory (d.type());
    if (! f.empty()) apply (d, f.front(), syncSamples);
    else d.resetToDefaults();
}

const PresetInfo* findFactory (const DeviceProcessor& d)
{
    for (auto& p : factory (d.type()))
        if (p.name == d.presetName) return &p;
    return nullptr;
}

juce::String sanitiseName (juce::String name)
{
    name = name.trim().substring (0, 64).retainCharacters ("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789 _-()&'+.").trim();
    return name.isEmpty() ? juce::String ("Untitled") : name;
}

bool userPresetExists (DeviceType t, const juce::String& name)
{
    return userDir (t).getChildFile (sanitiseName (name) + fileExtension (t)).existsAsFile();
}

juce::var toJson (const DeviceProcessor& d, const juce::String& name, const juce::String& family)
{
    auto* o = new juce::DynamicObject();
    o->setProperty ("type", deviceTypeId (d.type()));
    o->setProperty ("version", DeviceProcessor::kVersion);
    o->setProperty ("name", name);
    o->setProperty ("family", family);
    auto* vals = new juce::DynamicObject();
    for (int i = 0; i < d.params().size(); ++i) vals->setProperty (d.params()[i].id, d.get (i));
    o->setProperty ("values", juce::var (vals));
    o->setProperty ("macros", d.macroString());
    juce::Array<juce::var> samples;
    if (d.type() == DeviceType::Sampler)
        for (int z = 0; z < SamplerDevice::kZones; ++z) samples.add (static_cast<const SamplerDevice&> (d).zoneRef (z));
    if (d.type() == DeviceType::DrumSampler)
        for (int p = 0; p < DrumSamplerDevice::kPads; ++p) samples.add (static_cast<const DrumSamplerDevice&> (d).padRef (p));
    o->setProperty ("samples", samples);
    return juce::var (o);
}

bool fromJson (DeviceProcessor& d, const juce::var& json)
{
    if (! json.isObject() || deviceTypeFromId (json.getProperty ("type", "").toString()) != d.type()) return false;
    d.resetToDefaults();
    if (auto* vals = json.getProperty ("values", {}).getDynamicObject())
        for (auto& prop : vals->getProperties()) d.set (prop.name.toString(), (float) prop.value);
    d.setMacroString (json.getProperty ("macros", "").toString());
    juce::StringArray refs;
    if (auto* arr = json.getProperty ("samples", {}).getArray()) for (auto& s : *arr) refs.add (s.toString());
    if (! refs.isEmpty()) setSamples (d, refs, false);
    d.presetName = json.getProperty ("name", "User").toString();
    if (json.getProperty ("type", "").toString() == "va") d.set ("engine", 1.0f);
    return true;
}

bool save (const DeviceProcessor& d, const juce::String& name)
{
    const auto clean = sanitiseName (name);
    auto dir = userDir (d.type());
    if (! dir.isDirectory() && ! dir.createDirectory()) return false;
    return dir.getChildFile (clean + fileExtension (d.type())).replaceWithText (juce::JSON::toString (toJson (d, clean, "User")));
}

bool overwriteFactory (const DeviceProcessor& d, const PresetInfo& p)
{
    if (! p.factory) return false;
    auto dir = shadowDir (d.type());
    if (! dir.isDirectory() && ! dir.createDirectory()) return false;
    const bool ok = dir.getChildFile (p.file.getFileName()).replaceWithText (juce::JSON::toString (toJson (d, p.name, p.family)));
    rescan();
    return ok;
}

bool remove (const PresetInfo& p)
{
    if (p.factory && ! p.shadowed) return false;   // shipped presets can't be deleted
    const auto dir = p.factory ? shadowDir (deviceTypeFromId (p.file.getFileExtension().fromFirstOccurrenceOf ("-", false, false)))
                               : userDir (deviceTypeFromId (p.file.getFileExtension().fromFirstOccurrenceOf ("-", false, false)));
    if (p.file.getParentDirectory() != dir) return false;   // own folders only
    const bool ok = p.file.deleteFile();
    rescan();
    return ok;
}

namespace
{
struct Loaded { std::unordered_map<std::string, float> v; juce::String macros; };
Loaded loadValues (const PresetInfo& p)
{
    Loaded l;
    const auto j = juce::JSON::parse (p.file);
    l.macros = j.getProperty ("macros", "").toString();
    if (auto* o = j.getProperty ("values", {}).getDynamicObject())
        for (auto& pr : o->getProperties()) l.v[pr.name.toString().toStdString()] = (float) pr.value;
    return l;
}

/** What a random sound leaves as it is: what belongs to the loaded samples (their level too: a sample's loudness is its
    own). A synth's level comes with the sounds blended, each balanced for loudness; the mixer's fader is the track's. */
bool keepsOwn (DeviceType t, const juce::String& id)
{
    if ((t == DeviceType::Sampler || t == DeviceType::DrumSampler) && (id == "level" || id == "kitLevel")) return true;
    if (t == DeviceType::Sampler)
        return juce::StringArray { "playMode", "start", "length", "loopStart", "loopLen", "reverse", "tune", "fine" }.contains (id)
               || id.endsWith ("Root") || id.endsWith ("Lo") || id.endsWith ("Hi");
    if (t == DeviceType::DrumSampler)
        return id == "sliceMode" || id == "sliceSens" || id.endsWith ("Start") || id.endsWith ("Length") || id.endsWith ("Pitch")
               || id.endsWith ("Mode") || id.endsWith ("Reverse") || id.endsWith ("Choke");
    return false;
}

/** What decides what the other settings mean (a voice's engine, an FM algorithm): the two sounds blended share it. */
bool structural (const juce::String& id)
{
    return id == "engine" || id == "algorithm" || id.endsWith ("Eng") || id.endsWith ("LayA") || id.endsWith ("LayB");
}

/** Pitch and its movement come whole from one sound: a blend of two tunings or FM ratios is out of tune. */
bool pitchLike (const ParamInfo& p)
{
    return p.unit == Unit::Semis || p.unit == Unit::Cents || p.unit == Unit::Ratio || p.unit == Unit::Footage
           || p.id == "range" || p.id == "vaOctave" || p.id == "transpose" || p.id.endsWith ("Freq")
           || p.id.containsIgnoreCase ("glide") || p.id == "lfoPitch";
}

/** The part a drum parameter belongs to ("p3Decay", "pd3Decay": 2), −1 for the kit's own. */
int drumPart (const juce::String& id)
{
    const int at = id.startsWith ("pd") ? 2 : id.startsWith ("p") ? 1 : -1;
    if (at < 0 || ! juce::CharacterFunctions::isDigit (id[at])) return -1;
    int e = at;
    while (juce::CharacterFunctions::isDigit (id[e])) ++e;
    return juce::CharacterFunctions::isUpperCase (id[e]) ? id.substring (at, e).getIntValue() - 1 : -1;
}
} // namespace

bool randomize (DeviceProcessor& d, uint32_t seed)
{
    const auto& all = factory (d.type());
    if (all.empty()) return false;
    dsp::Rng r { seed * 2654435761u + 7u };
    auto u = [&] { return r.unipolar(); };
    auto any = [&] (size_t n) { return std::min (n - 1, (size_t) (u() * (float) n)); };

    // the family: most often the current sound's (a bass stays a bass), sometimes any
    juce::String family;
    if (const auto* cur = findFactory (d)) family = cur->family;
    else if (d.presetName.startsWith ("Random ")) family = d.presetName.fromFirstOccurrenceOf ("Random ", false, false);
    if (family.isEmpty() || u() < 0.25f) family = all[any (all.size())].family;
    std::vector<const PresetInfo*> pool;
    for (auto& p : all) if (p.family == family) pool.push_back (&p);
    if (pool.empty()) for (auto& p : all) pool.push_back (&p);

    // the groups drawn together: a drum kit's parts each on their own, the rest as one
    const auto& L = d.params();
    std::map<int, std::vector<int>> groups;
    for (int i = 0; i < L.size(); ++i) groups[isDrumDevice (d.type()) ? drumPart (L[i].id) : -1].push_back (i);

    std::vector<float> keep ((size_t) L.size());
    for (int i = 0; i < L.size(); ++i) keep[(size_t) i] = d.get (i);
    std::vector<float> out (keep);
    juce::String macros;
    for (auto& [part, idx] : groups)
    {
        const auto* pa = pool[any (pool.size())];
        const auto a = loadValues (*pa);
        auto val = [&] (const Loaded& l, int i) { auto it = l.v.find (L[i].id.toStdString()); return it != l.v.end() ? L[i].snap (it->second) : L[i].def; };
        // the partner: another of the family that shares what the settings mean
        std::vector<const PresetInfo*> mates;
        for (auto* p : pool) if (p != pa) mates.push_back (p);
        Loaded b = a;
        for (int tries = 0; tries < 6 && ! mates.empty(); ++tries)
        {
            auto c = loadValues (*mates[any (mates.size())]);
            bool same = true;
            for (int i : idx) if (structural (L[i].id) && val (c, i) != val (a, i)) { same = false; break; }
            if (same) { b = std::move (c); break; }
        }
        if (part == -1) macros = a.macros;
        const float t = 0.25f + 0.5f * u();
        for (int i : idx)
        {
            const auto& p = L[i];
            if (keepsOwn (d.type(), p.id)) continue;
            const float va = val (a, i), vb = val (b, i);
            if (p.stepped() || pitchLike (p))
            {
                out[(size_t) i] = ! pitchLike (p) && ! structural (p.id) && u() < 0.3f ? vb : va;
                continue;
            }
            // a setting both sounds leave off (no noise, no reverb, a centred amount) stays off
            const bool off = va == vb && (p.toNorm (va) <= 0.0f || (p.bipolar && va == 0.0f));
            float n = p.toNorm (va) + (p.toNorm (vb) - p.toNorm (va)) * t;
            if (! off) n += (u() * 2.0f - 1.0f) * 0.04f;
            out[(size_t) i] = p.fromNorm (std::clamp (n, 0.0f, 1.0f));
        }
    }
    d.resetToDefaults();
    for (int i = 0; i < L.size(); ++i) d.set (i, out[(size_t) i]);
    d.setMacroString (macros);
    d.presetName = "Random " + family;
    return true;
}
} // namespace mb::presets
