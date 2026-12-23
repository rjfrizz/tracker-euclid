#include "euclidEngine.h"

#include "scales.h"

#include <math.h>
#include <stdio.h>

euclid::Engine euclidEngine;

namespace euclid
{

namespace
{
template <typename T> T clampValue(T v, T lo, T hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

// A legato note's gate: held until the next pulse, not counted down.
constexpr uint16_t kGateHold = 0xFFFF;

bool validChannel(int ch)
{
    return ch >= 0 && ch < kChannels;
}
} // namespace

uint16_t divisionToMicroSteps(Division d)
{
    switch (d)
    {
        case Division::d1_32: return 24;
        case Division::d1_16T: return 32;
        case Division::d1_16: return 48;
        case Division::d1_8T: return 64;
        case Division::d1_8: return 96;
        case Division::d1_4: return 192;
        default: return 48;
    }
}

const char* divisionName(Division d)
{
    switch (d)
    {
        case Division::d1_32: return "1/32";
        case Division::d1_16T: return "1/16T";
        case Division::d1_16: return "1/16";
        case Division::d1_8T: return "1/8T";
        case Division::d1_8: return "1/8";
        case Division::d1_4: return "1/4";
        default: return "?";
    }
}

uint16_t launchToMicroSteps(Launch l)
{
    switch (l)
    {
        case Launch::beat: return kMicroStepsPerBar / 4;
        case Launch::twoBars: return kMicroStepsPerBar * 2;
        case Launch::fourBars: return kMicroStepsPerBar * 4;
        default: return kMicroStepsPerBar;
    }
}

namespace
{
const char* const kChannelNames[] = {
    nullptr, "Kick",  "Snare", "Clap",  "Hat",   "Open",  "Perc",  "Tom",   "Rim",
    "Shaker", "Cymbal", "Bass", "Sub",  "Lead",  "Pad",   "Chord", "Arp",   "Keys",
    "Pluck", "Bell",  "Stab",  "Drone", "Vox",   "Brass", "String", "Organ", "Synth",
    "FX",    "Noise", "Riser", "Melody", "Counter", "Fill", "Loop", "Wind",
};
} // namespace

const char* chordTypeName(ChordType t)
{
    switch (t)
    {
        case ChordType::single: return "Single";
        case ChordType::triad: return "Triad";
        case ChordType::seventh: return "7th";
        case ChordType::ninth: return "9th";
        case ChordType::sus2: return "Sus2";
        case ChordType::sus4: return "Sus4";
        case ChordType::power: return "Power";
        case ChordType::quartal: return "Quartal";
        case ChordType::dyad3: return "Dyad 3rd";
        case ChordType::dyad4: return "Dyad 4th";
        case ChordType::dyad9: return "Dyad 9th";
        case ChordType::dyad11: return "Dyad 11th";
        case ChordType::dyad6: return "Dyad 6th";
        case ChordType::dyad10: return "Dyad 10th";
        case ChordType::eleventh: return "11th";
        case ChordType::thirteenth: return "13th";
        case ChordType::sixNine: return "6/9";
        case ChordType::shell: return "Shell";
        case ChordType::rootless: return "Rootless";
        case ChordType::altered: return "Altered";
        default: return "?";
    }
}

const char* chordSpreadName(uint8_t spread)
{
    static const char* const kNames[kSpreadCount] = { "Close", "Open", "Wide", "Widest", "Drop 2", "Drop 2+4" };
    return kNames[spread < kSpreadCount ? spread : 0];
}

const char* languageName(Language l)
{
    switch (l)
    {
        case Language::plain: return "Plain";
        case Language::guide: return "Guide tones";
        case Language::bebop: return "Bebop";
        default: return "?";
    }
}

namespace
{
const uint8_t kPhrases[kPhraseCount][2] = { { 0, 0 }, { 1, 1 }, { 2, 1 }, { 2, 2 }, { 3, 1 }, { 4, 2 }, { 4, 4 }, { 6, 2 } };
} // namespace

const char* phraseName(uint8_t phrase)
{
    static const char* const kNames[kPhraseCount] = { "Off", "1 + 1", "2 + 1", "2 + 2", "3 + 1", "4 + 2", "4 + 4", "6 + 2" };
    return kNames[phrase < kPhraseCount ? phrase : 0];
}
uint8_t phrasePlayBars(uint8_t phrase) { return kPhrases[phrase < kPhraseCount ? phrase : 0][0]; }
uint8_t phraseRestBars(uint8_t phrase) { return kPhrases[phrase < kPhraseCount ? phrase : 0][1]; }

void spreadChord(uint8_t* notes, uint8_t count, uint8_t spread)
{
    if (count < 2 || spread == 0)
        return;
    if (spread >= kSpreadDrop2)
    {
        // Drop 2 (and 4): those voices from the top, an octave down.
        if (count < 3)
            return;
        uint8_t order[kMaxVoices];
        const uint8_t n = count < kMaxVoices ? count : static_cast<uint8_t>(kMaxVoices);
        for (uint8_t i = 0; i < n; i++)
            order[i] = i;
        for (uint8_t i = 1; i < n; i++)
            for (uint8_t j = i; j > 0 && notes[order[j]] > notes[order[j - 1]]; j--)
            {
                const uint8_t t = order[j];
                order[j] = order[j - 1];
                order[j - 1] = t;
            }
        if (notes[order[1]] >= 12)
            notes[order[1]] = static_cast<uint8_t>(notes[order[1]] - 12);
        if (spread == kSpreadDrop24 && n >= 4 && notes[order[3]] >= 12)
            notes[order[3]] = static_cast<uint8_t>(notes[order[3]] - 12);
        return;
    }
    if (spread > kMaxSpread)
        spread = kMaxSpread;
    // Each note's place from the lowest (equal notes keep their order).
    uint8_t order[kMaxVoices];
    const uint8_t n = count < kMaxVoices ? count : static_cast<uint8_t>(kMaxVoices);
    for (uint8_t i = 0; i < n; i++)
        order[i] = i;
    for (uint8_t i = 1; i < n; i++)
        for (uint8_t j = i; j > 0 && notes[order[j]] < notes[order[j - 1]]; j--)
        {
            const uint8_t t = order[j];
            order[j] = order[j - 1];
            order[j - 1] = t;
        }
    // From the middle out: d runs -span..span, the outer notes moving
    // `spread` octaves and those between in proportion (rounded).
    const int span = n - 1;
    for (uint8_t r = 0; r < n; r++)
    {
        const int num = spread * (2 * r - span);
        const int oct = (2 * num + (num >= 0 ? span : -span)) / (2 * span);
        int v = notes[order[r]] + 12 * oct;
        while (v > 127)
            v -= 12;
        while (v < 0)
            v += 12;
        notes[order[r]] = static_cast<uint8_t>(v);
    }
}

namespace
{
// The place for pitch class `pc` nearest `note` (an octave either way).
int nearestOf(int pc, int note)
{
    int d = ((pc - note) % 12 + 12) % 12; // 0..11 up
    if (d > 6)
        d -= 12;
    return note + d;
}

struct LeadSearch
{
    int pcs[kMaxVoices];   // the new upper voices' pitch classes
    int from[kMaxVoices];  // the last chord's upper voices, low to high
    int n = 0;
    int bass = 0;
    int best = 1 << 30;
    int bestNotes[kMaxVoices];
    int trial[kMaxVoices];
    bool used[kMaxVoices] = {};

    // Voice i of the last chord takes one of the pitch classes left; the
    // first assignment with the least movement wins (low voices to low
    // notes first, so ties keep the voices' order).
    void search(int i, int cost)
    {
        if (cost >= best)
            return;
        if (i == n)
        {
            best = cost;
            for (int k = 0; k < n; k++)
                bestNotes[k] = trial[k];
            return;
        }
        for (int j = 0; j < n; j++)
        {
            if (used[j])
                continue;
            int note = nearestOf(pcs[j], from[i]);
            while (note <= bass)
                note += 12;
            const int move = note > from[i] ? note - from[i] : from[i] - note;
            used[j] = true;
            trial[i] = note;
            search(i + 1, cost + move);
            used[j] = false;
        }
    }
};

void sortNotes(int* v, int n)
{
    for (int i = 1; i < n; i++)
        for (int j = i; j > 0 && v[j] < v[j - 1]; j--)
        {
            const int t = v[j];
            v[j] = v[j - 1];
            v[j - 1] = t;
        }
}
} // namespace

void voiceLeadChord(const uint8_t* from, uint8_t fromCount, uint8_t* notes, uint8_t count)
{
    if (count < 2 || fromCount < 2 || count > kMaxVoices || fromCount > kMaxVoices)
        return;
    // The new chord's bass (its lowest note) stays; the rest are voiced.
    int low = 0;
    for (int i = 1; i < count; i++)
        if (notes[i] < notes[low])
            low = i;
    const int bass = notes[low];
    int given[kMaxVoices], n = 0, sum = 0;
    for (int i = 0; i < count; i++)
        if (i != low)
        {
            given[n++] = notes[i];
            sum += notes[i];
        }
    int last[kMaxVoices];
    for (int i = 0; i < fromCount; i++)
        last[i] = from[i];
    sortNotes(last, fromCount);
    const int lastUpper = fromCount - 1; // its lowest was its bass

    int placed[kMaxVoices];
    if (n == lastUpper)
    {
        LeadSearch s;
        s.n = n;
        s.bass = bass;
        for (int i = 0; i < n; i++)
        {
            s.pcs[i] = given[i] % 12;
            s.from[i] = last[i + 1];
        }
        s.search(0, 0);
        for (int i = 0; i < n; i++)
            placed[i] = s.bestNotes[i];
    }
    else
    {
        // Not as many voices: each note goes nearest whichever last voice
        // it's closest to.
        for (int i = 0; i < n; i++)
        {
            int best = -1, bestMove = 1 << 30;
            for (int j = 1; j < fromCount; j++)
            {
                int note = nearestOf(given[i] % 12, last[j]);
                while (note <= bass)
                    note += 12;
                const int move = note > last[j] ? note - last[j] : last[j] - note;
                if (move < bestMove)
                {
                    bestMove = move;
                    best = note;
                }
            }
            placed[i] = best;
        }
    }

    // Kept near where the chord was given (its octave and spread), an octave
    // at a time, and above the bass.
    for (int pass = 0; pass < 3; pass++)
    {
        int now = 0;
        for (int i = 0; i < n; i++)
            now += placed[i];
        const int drift = (now - sum) / n;
        int shift = drift > 7 ? -12 : (drift < -7 ? 12 : 0);
        if (shift == 0)
            break;
        for (int i = 0; i < n; i++)
            if (placed[i] + shift <= bass)
                shift = 0;
        if (shift == 0)
            break;
        for (int i = 0; i < n; i++)
            placed[i] += shift;
    }

    // No two voices on one note, nothing past MIDI's top.
    sortNotes(placed, n);
    for (int i = 1; i < n; i++)
        if (placed[i] <= placed[i - 1])
            placed[i] += 12;
    for (int i = 0; i < n; i++)
        while (placed[i] > 127)
            placed[i] -= 12;

    for (int i = 0, k = 0; i < count; i++)
        if (i != low)
            notes[i] = static_cast<uint8_t>(placed[k++]);
}

uint8_t chordSteps(ChordType t, uint8_t* steps)
{
    static const uint8_t kTriad[] = { 0, 2, 4 };
    static const uint8_t kSeventh[] = { 0, 2, 4, 6 };
    static const uint8_t kNinth[] = { 0, 2, 4, 6, 8 };
    static const uint8_t kSus2[] = { 0, 1, 4 };
    static const uint8_t kSus4[] = { 0, 3, 4 };
    static const uint8_t kPower[] = { 0, 4 };
    static const uint8_t kQuartal[] = { 0, 3, 6 };
    static const uint8_t kDyad3[] = { 0, 2 };
    static const uint8_t kDyad4[] = { 0, 3 };
    static const uint8_t kDyad9[] = { 0, 8 };
    static const uint8_t kDyad11[] = { 0, 10 };
    static const uint8_t kDyad6[] = { 0, 5 };
    static const uint8_t kDyad10[] = { 0, 9 };
    static const uint8_t kEleventh[] = { 0, 2, 4, 6, 8, 10 };
    static const uint8_t kThirteenth[] = { 0, 2, 4, 6, 8, 12 };
    static const uint8_t kSixNine[] = { 0, 2, 4, 5, 8 };
    static const uint8_t kShell[] = { 0, 2, 6 };
    static const uint8_t kRootless[] = { 2, 4, 6, 8 };

    const uint8_t* src = nullptr;
    uint8_t n = 1;
    switch (t)
    {
        case ChordType::triad: src = kTriad; n = sizeof(kTriad); break;
        case ChordType::seventh: src = kSeventh; n = sizeof(kSeventh); break;
        case ChordType::ninth: src = kNinth; n = sizeof(kNinth); break;
        case ChordType::sus2: src = kSus2; n = sizeof(kSus2); break;
        case ChordType::sus4: src = kSus4; n = sizeof(kSus4); break;
        case ChordType::power: src = kPower; n = sizeof(kPower); break;
        case ChordType::quartal: src = kQuartal; n = sizeof(kQuartal); break;
        case ChordType::dyad3: src = kDyad3; n = sizeof(kDyad3); break;
        case ChordType::dyad4: src = kDyad4; n = sizeof(kDyad4); break;
        case ChordType::dyad9: src = kDyad9; n = sizeof(kDyad9); break;
        case ChordType::dyad11: src = kDyad11; n = sizeof(kDyad11); break;
        case ChordType::dyad6: src = kDyad6; n = sizeof(kDyad6); break;
        case ChordType::dyad10: src = kDyad10; n = sizeof(kDyad10); break;
        case ChordType::eleventh: src = kEleventh; n = sizeof(kEleventh); break;
        case ChordType::thirteenth: src = kThirteenth; n = sizeof(kThirteenth); break;
        case ChordType::sixNine: src = kSixNine; n = sizeof(kSixNine); break;
        case ChordType::shell: src = kShell; n = sizeof(kShell); break;
        case ChordType::rootless: src = kRootless; n = sizeof(kRootless); break;
        case ChordType::altered: src = kSeventh; n = sizeof(kSeventh); break;
        default: break;
    }
    for (uint8_t i = 0; i < n; i++)
        steps[i] = src != nullptr ? src[i] : 0;
    return n;
}

uint8_t chordSemitones(ChordType t, uint8_t* semis)
{
    static const uint8_t kAltered[] = { 0, 4, 10, 15, 20 };
    if (t != ChordType::altered)
        return 0;
    for (uint8_t i = 0; i < sizeof(kAltered); i++)
        semis[i] = kAltered[i];
    return sizeof(kAltered);
}

uint8_t entryCount(const Rhythm& r)
{
    uint8_t count = 0;
    for (uint8_t i = 0; i < r.noteCount; i++)
        if (i == 0 || !(r.tieMask & (1u << i)))
            count++;
    return count;
}

uint8_t entryStart(const Rhythm& r, uint8_t entry)
{
    uint8_t e = 0;
    for (uint8_t i = 0; i < r.noteCount; i++)
    {
        if (i > 0 && !(r.tieMask & (1u << i)))
            e++;
        if (e == entry)
            return i;
    }
    return 0;
}

uint8_t entryLength(const Rhythm& r, uint8_t entry)
{
    uint8_t start = entryStart(r, entry);
    uint8_t n = 1;
    while (start + n < r.noteCount && (r.tieMask & (1u << (start + n))))
        n++;
    return n;
}

uint8_t channelNameCount()
{
    return sizeof(kChannelNames) / sizeof(kChannelNames[0]);
}

const char* channelName(uint8_t index)
{
    return index < channelNameCount() ? kChannelNames[index] : nullptr;
}

const char* modDestName(ModDest d)
{
    switch (d)
    {
        case ModDest::off: return "Off";
        case ModDest::velocity: return "Velocity";
        case ModDest::gate: return "Gate";
        case ModDest::chance: return "Chance";
        case ModDest::pitch: return "Pitch";
        case ModDest::cc: return "MIDI CC";
        case ModDest::modAmount: return "Mod amount";
        case ModDest::modRate: return "Mod rate";
        case ModDest::finePitch: return "Fine pitch";
        default: return "?";
    }
}

const char* modShapeName(ModShape s)
{
    switch (s)
    {
        case ModShape::sine: return "Sine";
        case ModShape::triangle: return "Triangle";
        case ModShape::sawUp: return "Saw up";
        case ModShape::sawDown: return "Saw down";
        case ModShape::square: return "Square";
        case ModShape::smoothRandom: return "Smooth random";
        case ModShape::drift: return "Drift";
        case ModShape::randomSteps: return "Random steps";
        case ModShape::euclidAccent: return "Euclid accent";
        case ModShape::euclidEnvelope: return "Euclid envelope";
        case ModShape::euclidRandom: return "Euclid random";
        default: return "?";
    }
}

const char* modRateName(ModRate r)
{
    switch (r)
    {
        case ModRate::r1_16: return "1/16";
        case ModRate::r1_8: return "1/8";
        case ModRate::r1_4: return "1/4";
        case ModRate::r1_2: return "1/2";
        case ModRate::bar1: return "1 bar";
        case ModRate::bar2: return "2 bars";
        case ModRate::bar4: return "4 bars";
        case ModRate::bar8: return "8 bars";
        case ModRate::bar16: return "16 bars";
        case ModRate::bar32: return "32 bars";
        case ModRate::bar64: return "64 bars";
        case ModRate::hz0_05: return "0.05 Hz";
        case ModRate::hz0_1: return "0.1 Hz";
        case ModRate::hz0_2: return "0.2 Hz";
        case ModRate::hz0_5: return "0.5 Hz";
        case ModRate::hz1: return "1 Hz";
        case ModRate::hz2: return "2 Hz";
        case ModRate::hz3: return "3 Hz";
        case ModRate::hz5: return "5 Hz";
        case ModRate::hz8: return "8 Hz";
        case ModRate::hz12: return "12 Hz";
        default: return "?";
    }
}

uint32_t modRateToMicroSteps(ModRate r)
{
    const uint32_t bar = kMicroStepsPerBar;
    switch (r)
    {
        case ModRate::r1_16: return bar / 16;
        case ModRate::r1_8: return bar / 8;
        case ModRate::r1_4: return bar / 4;
        case ModRate::r1_2: return bar / 2;
        case ModRate::bar2: return bar * 2;
        case ModRate::bar4: return bar * 4;
        case ModRate::bar8: return bar * 8;
        case ModRate::bar16: return bar * 16;
        case ModRate::bar32: return bar * 32;
        case ModRate::bar64: return bar * 64;
        default: return bar;
    }
}

uint16_t modTimeMs(uint8_t index)
{
    static const uint16_t times[kModTimeCount] = { 0,   50,  100, 150,  200,  300,  400,  500,
                                                   600, 800, 1000, 1250, 1500, 2000, 2500, 3000 };
    return times[index < kModTimeCount ? index : 0];
}

bool isFreeRate(ModRate r)
{
    return r >= ModRate::hz0_05 && r < ModRate::count;
}

uint32_t modRateCentiHz(ModRate r)
{
    switch (r)
    {
        case ModRate::hz0_05: return 5;
        case ModRate::hz0_1: return 10;
        case ModRate::hz0_2: return 20;
        case ModRate::hz0_5: return 50;
        case ModRate::hz1: return 100;
        case ModRate::hz2: return 200;
        case ModRate::hz3: return 300;
        case ModRate::hz5: return 500;
        case ModRate::hz8: return 800;
        case ModRate::hz12: return 1200;
        default: return 100;
    }
}

ModRate modRateNearest(uint32_t microSteps)
{
    ModRate best = ModRate::bar1;
    uint32_t bestError = 0xFFFFFFFFu;
    for (uint8_t i = 0; i <= static_cast<uint8_t>(ModRate::bar64); i++)
    {
        uint32_t p = modRateToMicroSteps(static_cast<ModRate>(i));
        uint32_t error = p > microSteps ? p - microSteps : microSteps - p;
        if (error < bestError)
        {
            bestError = error;
            best = static_cast<ModRate>(i);
        }
    }
    return best;
}

bool isEuclidShape(ModShape s)
{
    return s == ModShape::euclidAccent || s == ModShape::euclidEnvelope || s == ModShape::euclidRandom;
}

uint8_t freezeLengthBars(FreezeLength f)
{
    switch (f)
    {
        case FreezeLength::oneBar: return 1;
        case FreezeLength::twoBars: return 2;
        case FreezeLength::eightBars: return 8;
        default: return 4;
    }
}

const char* launchName(Launch l)
{
    switch (l)
    {
        case Launch::beat: return "Beat";
        case Launch::twoBars: return "2 bars";
        case Launch::fourBars: return "4 bars";
        default: return "Bar";
    }
}

const char* noteModeName(NoteMode m)
{
    switch (m)
    {
        case NoteMode::seq: return "SEQ";
        case NoteMode::random: return "Random";
        case NoteMode::walk: return "Walk";
        case NoteMode::scaleUp: return "Scale up";
        case NoteMode::scaleUpDown: return "Scale up-down";
        case NoteMode::arpUp: return "Arp up";
        case NoteMode::arpUpDown: return "Arp up-down";
        case NoteMode::scale3s: return "Scale in 3s";
        case NoteMode::scale4s: return "Scale in 4s";
        case NoteMode::scale5s: return "Scale in 5s";
        case NoteMode::arp4ths: return "Arp 4ths";
        case NoteMode::arp5ths: return "Arp 5ths";
        case NoteMode::digital1235: return "Digital 1235";
        case NoteMode::broken3rds: return "Broken 3rds";
        case NoteMode::triadsUp: return "Triads up";
        case NoteMode::seventhsUp: return "7ths up";
        case NoteMode::upper3579: return "3-5-7-9";
        case NoteMode::triadPairs: return "Triad pairs";
        case NoteMode::quartalCells: return "Quartal cells";
        case NoteMode::walkBass: return "Walking bass";
        default: return "?";
    }
}

uint8_t laneValueCount(LaneKind k)
{
    switch (k)
    {
        case LaneKind::mode: return static_cast<uint8_t>(NoteMode::count);
        case LaneKind::division: return static_cast<uint8_t>(Division::count);
        case LaneKind::order: return static_cast<uint8_t>(NoteDirection::count);
        case LaneKind::chord: return static_cast<uint8_t>(ChordType::count);
        case LaneKind::sample: return kSampleInstruments;
        case LaneKind::pulses: return kMaxSteps + 1;
        case LaneKind::grace: return static_cast<uint8_t>(Grace::count);
        case LaneKind::transpose: return 7;
        default: return 0;
    }
}

const char* laneValueName(LaneKind k, int8_t v)
{
    if (v < 0 || v >= laneValueCount(k))
        return "-";
    static const char* const modes[] = { "SEQ", "Rand", "Walk", "ScUp", "ScUD", "ArUp", "ArUD",
                                         "Sc3s", "Sc4s", "Sc5s", "Ar4", "Ar5", "WkBs",
                                         "1235", "Br3", "Tri", "7ths", "3579", "TrPr", "Qrtl" };
    static_assert(sizeof(modes) / sizeof(modes[0]) == static_cast<size_t>(NoteMode::count),
                  "a short name for every mode");
    static const char* const orders[] = { "Fwd", "Back", "Pong", "Rand" };
    static const char* const chords[] = { "One", "Triad", "7th", "9th", "Sus2", "Sus4",
                                          "Power", "4ths", "Dy3", "Dy4", "Dy9", "Dy11",
                                          "11th", "13th", "6/9", "Shel", "Rtls", "Alt", "Dy6", "Dy10" };
    static_assert(sizeof(chords) / sizeof(chords[0]) == static_cast<size_t>(ChordType::count),
                  "a short name for every chord");
    static const char* const graces[] = { "Up1", "Dn1", "Lead", "Up2", "Dn2", "Up3", "Dn3", "Mord", "Turn", "Flam" };
    static_assert(sizeof(graces) / sizeof(graces[0]) == static_cast<size_t>(Grace::count),
                  "a short name for every grace");
    switch (k)
    {
        case LaneKind::mode: return modes[v];
        case LaneKind::division: return divisionName(static_cast<Division>(v));
        case LaneKind::order: return orders[v];
        case LaneKind::chord: return chords[v];
        case LaneKind::sample:
        {
            // The instrument's number, as the Tracker shows it (from 1).
            static char numbers[kSampleInstruments][3];
            numbers[v][0] = static_cast<char>('0' + (v + 1) / 10);
            numbers[v][1] = static_cast<char>('0' + (v + 1) % 10);
            numbers[v][2] = 0;
            return numbers[v];
        }
        case LaneKind::pulses:
        {
            static char counts[kMaxSteps + 1][3];
            char* t = counts[v];
            if (v >= 10)
                *t++ = static_cast<char>('0' + v / 10);
            *t++ = static_cast<char>('0' + v % 10);
            *t = 0;
            return counts[v];
        }
        case LaneKind::grace: return graces[v];
        case LaneKind::transpose:
        {
            static const char* const moves[] = { "-8va", "-5th", "-4th", "0", "+4th", "+5th", "+8va" };
            return moves[v];
        }
        default: return "-";
    }
}

uint8_t graceSteps(Grace g, int8_t* steps)
{
    switch (g)
    {
        case Grace::up1: steps[0] = 1; return 1;
        case Grace::down1: steps[0] = -1; return 1;
        case Grace::lead: steps[0] = -1; return 1; // a semitone
        case Grace::up2: steps[0] = 2; steps[1] = 1; return 2;
        case Grace::down2: steps[0] = -2; steps[1] = -1; return 2;
        case Grace::up3: steps[0] = 3; steps[1] = 2; steps[2] = 1; return 3;
        case Grace::down3: steps[0] = -3; steps[1] = -2; steps[2] = -1; return 3;
        case Grace::mordent: steps[0] = 0; steps[1] = 1; return 2;
        case Grace::turn: steps[0] = 1; steps[1] = 0; steps[2] = -1; return 3;
        case Grace::flam: steps[0] = 0; return 1;
        default: return 0;
    }
}

const char* graceName(Grace g)
{
    switch (g)
    {
        case Grace::up1: return "From the step above";
        case Grace::down1: return "From the step below";
        case Grace::lead: return "From a semitone below";
        case Grace::up2: return "Two steps down into it";
        case Grace::down2: return "Two steps up into it";
        case Grace::up3: return "Three steps down into it";
        case Grace::down3: return "Three steps up into it";
        case Grace::mordent: return "Mordent: it, above, it";
        case Grace::turn: return "Turn: above, it, below, it";
        case Grace::flam: return "Flam: the note twice";
        default: return "";
    }
}

uint8_t scaleCount()
{
    return MAX_SCALE + 1;
}

const char* scaleName(uint8_t scale)
{
    return scale <= MAX_SCALE ? scaleNames[scale] : "?";
}

const char* rootName(uint8_t root)
{
    static const char* const names[12] = { "C",  "C#", "D",  "D#", "E",  "F",
                                            "F#", "G",  "G#", "A",  "A#", "B" };
    return names[root % 12];
}

bool stepIsPulse(const Rhythm& r, uint8_t i)
{
    if (i < 32)
    {
        if ((r.forceOn >> i) & 1u)
            return true;
        if ((r.forceOff >> i) & 1u)
            return false;
    }
    return isPulse(r.steps, r.pulses, r.rotation, i);
}

bool isPulse(uint8_t steps, uint8_t pulses, uint8_t rotation, uint8_t index)
{
    if (steps == 0 || pulses == 0)
        return false;
    if (pulses >= steps)
        return true;

    // Bresenham-style distribution, which gives the same set of rhythms as
    // Bjorklund's algorithm up to rotation. The offset makes step 0 a pulse
    // before rotation is applied.
    int i = (index + steps - (rotation % steps)) % steps;
    return ((i * pulses) % steps) < pulses;
}

void Engine::init(const Output& o)
{
    out = o;
    running = false;
    immediateEdits = false;
    launch = Launch::bar;
    launchCounter = 0;
    for (Channel& c : channels)
    {
        c = Channel();
    }
    for (uint8_t& n : names)
        n = 0;
    globalStaged = Key();
    globalPending = Key();
    globalActive = Key();
    globalDirty = false;
}

void Engine::lock() const
{
    if (out.lock)
        out.lock();
}

void Engine::unlock() const
{
    if (out.unlock)
        out.unlock();
}

void Engine::clampRhythm(Rhythm& r) const
{
    r.steps = clampValue<uint8_t>(r.steps, 1, kMaxSteps);
    r.pulses = clampValue<uint8_t>(r.pulses, 0, r.steps);
    r.rotation = r.rotation % r.steps;
    if (r.division >= Division::count)
        r.division = Division::d1_16;
    r.noteCount = clampValue<uint8_t>(r.noteCount, 1, kMaxNotes);
    for (uint8_t& n : r.notes)
        n = clampValue<uint8_t>(n, 0, 127);
    if (r.direction >= NoteDirection::count)
        r.direction = NoteDirection::forward;
    if (r.mode >= NoteMode::count)
        r.mode = NoteMode::seq;
    r.tieMask &= static_cast<uint16_t>(((1u << r.noteCount) - 1) & ~1u);
    r.homeRoot = static_cast<uint8_t>(r.homeRoot % 12);
    if (r.homeScale > MAX_SCALE)
        r.homeScale = 0;
}

Expression Engine::clampExpression(const Expression& e) const
{
    Expression x = e;
    x.midiChannel = clampValue<uint8_t>(x.midiChannel, 1, 16);
    x.velocity = clampValue<uint8_t>(x.velocity, 1, 127);
    x.gate = clampValue<uint8_t>(x.gate, 1, kGateLegato);
    x.probability = clampValue<uint8_t>(x.probability, 0, 100);
    if (x.keyMode >= KeyMode::count)
        x.keyMode = KeyMode::follow;
    x.keyOffset = clampValue<uint8_t>(x.keyOffset, 1, 11);
    x.ownRoot = static_cast<uint8_t>(x.ownRoot % 12);
    x.ownScale = clampValue<uint8_t>(x.ownScale, 0, MAX_SCALE);
    x.octave = clampValue<uint8_t>(x.octave, 0, 8);
    x.range = clampValue<uint8_t>(x.range, 1, 4);
    if (x.seqKeyMode >= KeyMode::count)
        x.seqKeyMode = KeyMode::own;
    x.transpose = clampValue<int8_t>(x.transpose, -kMaxTranspose, kMaxTranspose);
    if (x.chord >= ChordType::count)
        x.chord = ChordType::single;
    x.chordChance = clampValue<uint8_t>(x.chordChance, 0, 100);
    if (x.output >= ChannelOutput::count)
        x.output = ChannelOutput::midi;
    if (x.instrument >= kSampleInstruments)
        x.instrument = 0;
    if (x.chordSpread >= kSpreadCount)
        x.chordSpread = 0;
    if (x.language >= Language::count)
        x.language = Language::plain;
    if (x.phrase >= kPhraseCount)
        x.phrase = 0;
    x.shift.length = clampValue<uint8_t>(x.shift.length, 1, kShiftSteps);
    if (x.shift.advance >= ShiftAdvance::count)
        x.shift.advance = ShiftAdvance::perStep;
    if (x.shift.units >= ShiftUnits::count)
        x.shift.units = ShiftUnits::semitones;
    for (int8_t& v : x.shift.step)
        v = clampValue<int8_t>(v, -kMaxShift, kMaxShift);
    for (int k = 0; k < kLaneKinds; k++)
    {
        Lane& l = x.lanes[k];
        l.length = clampValue<uint8_t>(l.length, 1, kShiftSteps);
        if (l.advance >= ShiftAdvance::count || k == static_cast<int>(LaneKind::division) ||
            k == static_cast<int>(LaneKind::pulses))
            l.advance = ShiftAdvance::perCycle;
        for (int8_t& v : l.step)
            if (v < kLaneNone || v >= laneValueCount(static_cast<LaneKind>(k)))
                v = kLaneNone;
    }
    for (Mod& m : x.mod)
    {
        if (m.dest >= ModDest::count)
            m.dest = ModDest::off;
        if (m.shape >= ModShape::count)
            m.shape = ModShape::sine;
        m.amount = clampValue<int8_t>(m.amount, -100, 100);
        if (m.rate >= ModRate::count)
            m.rate = ModRate::bar1;
        m.phase = clampValue<uint8_t>(m.phase, 0, 99);
        if (m.delay >= kModTimeCount)
            m.delay = 0;
        if (m.fade >= kModTimeCount)
            m.fade = 0;
        m.target = static_cast<uint8_t>(m.target % kModsPerChannel);
        m.steps = clampValue<uint8_t>(m.steps, 1, kMaxSteps);
        m.pulses = clampValue<uint8_t>(m.pulses, 0, m.steps);
        m.rotation = m.rotation % m.steps;
        if (m.division >= Division::count)
            m.division = Division::d1_16;
        if (m.autoRotate != 0 && m.autoRotate != 1 && m.autoRotate != 2 && m.autoRotate != 4 &&
            m.autoRotate != 8)
            m.autoRotate = 0;
        m.length = clampValue<uint8_t>(m.length, 1, kMaxSteps);
        m.cc = clampValue<uint8_t>(m.cc, 0, 127);
    }
    {
        x.avoid = x.avoid <= kChannels ? x.avoid : 0;
        x.swing = x.swing <= 7 ? x.swing : 7;
        x.layBack = x.layBack <= 7 ? x.layBack : 7;
        x.ghostPulses = x.ghostPulses <= 31 ? x.ghostPulses : 31;
    }
    return x;
}

namespace
{
// Changes that restart a channel when they start playing.
bool rhythmRestarts(const Rhythm& a, const Rhythm& b)
{
    return a.steps != b.steps || a.pulses != b.pulses || a.rotation != b.rotation ||
           a.division != b.division || a.mode != b.mode;
}

bool sameNotes(const Rhythm& a, const Rhythm& b)
{
    if (a.noteCount != b.noteCount || a.direction != b.direction || a.homeRoot != b.homeRoot ||
        a.homeScale != b.homeScale || a.tieMask != b.tieMask)
        return false;
    for (uint8_t i = 0; i < a.noteCount; i++)
        if (a.notes[i] != b.notes[i])
            return false;
    return true;
}

bool sameRhythm(const Rhythm& a, const Rhythm& b)
{
    return !rhythmRestarts(a, b) && sameNotes(a, b) && a.forceOn == b.forceOn && a.forceOff == b.forceOff;
}

// Mute is left out: it never goes through staging.
bool sameMod(const Mod& a, const Mod& b)
{
    return a.dest == b.dest && a.shape == b.shape && a.amount == b.amount && a.rate == b.rate &&
           a.phase == b.phase && a.target == b.target && a.steps == b.steps && a.pulses == b.pulses &&
           a.rotation == b.rotation && a.division == b.division && a.autoRotate == b.autoRotate &&
           a.length == b.length && a.cc == b.cc;
}

bool sameShift(const Shift& a, const Shift& b)
{
    if (a.on != b.on || a.length != b.length || a.advance != b.advance || a.units != b.units)
        return false;
    for (int i = 0; i < kShiftSteps; i++)
        if (a.step[i] != b.step[i])
            return false;
    return true;
}

bool sameLane(const Lane& a, const Lane& b)
{
    if (a.on != b.on || a.length != b.length || a.advance != b.advance)
        return false;
    for (int i = 0; i < kShiftSteps; i++)
        if (a.step[i] != b.step[i])
            return false;
    return true;
}

bool sameExpression(const Expression& a, const Expression& b)
{
    if (!sameShift(a.shift, b.shift))
        return false;
    for (int k = 0; k < kLaneKinds; k++)
        if (!sameLane(a.lanes[k], b.lanes[k]))
            return false;
    for (int k = 0; k < kModsPerChannel; k++)
        if (!sameMod(a.mod[k], b.mod[k]))
            return false;
    return a.enabled == b.enabled && a.midiChannel == b.midiChannel && a.velocity == b.velocity &&
           a.gate == b.gate && a.probability == b.probability && a.keyMode == b.keyMode &&
           a.keyOffset == b.keyOffset && a.ownRoot == b.ownRoot && a.ownScale == b.ownScale &&
           a.octave == b.octave && a.range == b.range && a.seqKeyMode == b.seqKeyMode &&
           a.transpose == b.transpose && a.chord == b.chord && a.chordChance == b.chordChance &&
           a.chordSpread == b.chordSpread && a.voiceLead == b.voiceLead && a.output == b.output &&
           a.instrument == b.instrument && a.language == b.language && a.phrase == b.phrase;
}

// Key settings change which notes are generated, so like rhythm they wait
// for the launch point even when committed immediately.
bool sameKeySettings(const Expression& a, const Expression& b)
{
    return a.keyMode == b.keyMode && a.keyOffset == b.keyOffset && a.ownRoot == b.ownRoot &&
           a.ownScale == b.ownScale && a.octave == b.octave && a.range == b.range &&
           a.seqKeyMode == b.seqKeyMode && a.transpose == b.transpose;
}

void copyKeySettings(Expression& to, const Expression& from)
{
    to.keyMode = from.keyMode;
    to.keyOffset = from.keyOffset;
    to.ownRoot = from.ownRoot;
    to.ownScale = from.ownScale;
    to.octave = from.octave;
    to.range = from.range;
    to.seqKeyMode = from.seqKeyMode;
    to.transpose = from.transpose;
}

bool sameKey(const Key& a, const Key& b)
{
    return a.root == b.root && a.scale == b.scale;
}
} // namespace

void Engine::resetChannelPosition(Channel& c)
{
    c.microStepInStep = 0;
    c.step = 0;
    c.noteIndex = 0;
    c.pingPongDir = 1;
    c.degree = 0;
    c.degreeDir = 1;
    c.shiftCounter = 0;
    c.shiftPlayed = -1;
    c.shiftIndex = 0;
    for (int k = 0; k < kLaneKinds; k++)
    {
        c.laneCounter[k] = 0;
        c.laneIndex[k] = 0;
        c.lanePlayed[k] = -1;
        c.cyclePulses = -1;
    }
    c.stepDivision = c.active.division;
    c.leadCount = 0; // voice leading starts afresh
    c.approach = -1;
    c.walkNote = -1;
    c.walkChord = 0xFFFFFFFF;
}

void Engine::closeNote(Channel& c)
{
    if (c.openCount == 0)
        return;
    if (c.openSampler)
    {
        if (out.sampleOff)
            out.sampleOff(static_cast<uint8_t>(&c - channels));
    }
    else if (out.noteOff)
        for (uint8_t i = 0; i < c.openCount; i++)
            out.noteOff(c.openNotes[i], c.openMidiChannel);
    c.openCount = 0;
    c.gateRemaining = 0;
}

// Committed settings start playing.
void Engine::applyPending(Channel& c)
{
    bool restart = rhythmRestarts(c.active, c.pending);
    c.active = c.pending;
    bool muted = c.pendingMute ? c.pendingExpr.muted : c.expr.muted;
    c.expr = c.pendingExpr;
    c.expr.muted = muted;
    c.pendingDirty = false;
    c.pendingMute = false;

    if (restart)
    {
        endGraces(c, false);
        closeNote(c);
        resetChannelPosition(c);
    }
    else if (c.noteIndex >= entryCount(c.active))
    {
        c.noteIndex = 0;
    }
}

void Engine::start()
{
    if (globalDirty)
    {
        globalActive = globalPending;
        globalDirty = false;
    }
    heardKey = globalActive;
    for (Channel& c : channels)
    {
        endGraces(c, false);
        closeNote(c);
        if (c.pendingDirty)
            applyPending(c);
        resetChannelPosition(c);
        resetMods(c);
    }
    launchCounter = 0;
    playTime = 0;
    captureCount = 0; // a new take
    if (progressing)
    {
        // From its first chord, on Play's first beat (which counts).
        progSlot = 0;
        applyProgSlotLocked();
        progSkipBeat = true;
    }
    running = true;
}

void Engine::stop()
{
    if (frozen)
        unfreeze();
    running = false;
    for (Channel& c : channels)
    {
        endGraces(c, false);
        closeNote(c);
        if (c.lastBend != 0 && out.pitchBend)
            out.pitchBend(0, c.expr.midiChannel);
        c.lastBend = 0;
    }
}

//------------------------------------------------------------------------------
// Freeze and morph

void Engine::freeze(Engine& scratch)
{
    if (!running || frozen)
        return;
    // The channels it holds: the ones picked that are playing.
    uint8_t held = 0;
    bool others = false;
    for (int ch = 0; ch < kChannels; ch++)
    {
        const Channel& c = channels[ch];
        const bool playing = c.expr.enabled && !c.expr.muted;
        if (playing && (freezeMask & (1u << ch)))
            held = static_cast<uint8_t>(held | (1u << ch));
        else if (playing)
            others = true;
    }
    if (held == 0)
        return;
    lock();
    // Grace notes playing on a channel it holds: the notes they lead to
    // come in now, so Freeze holds them.
    for (int ch = 0; ch < kChannels; ch++)
        if (held & (1u << ch))
            endGraces(channels[ch], true);
    frozen = true;
    frozenChannels = held;
    clockHeld = !others;
    morphAmount = 0;
    scratch = *this;
    unlock();

    // Run the copy on, silently, until each channel held plays its next
    // notes.
    scratch.out.noteOn = nullptr;
    scratch.out.noteOff = nullptr;
    scratch.out.sampleOn = nullptr;
    scratch.out.sampleOff = nullptr;
    scratch.out.controlChange = nullptr;
    scratch.out.pitchBend = nullptr;
    scratch.out.lock = nullptr;
    scratch.out.unlock = nullptr;
    scratch.captureBuffer = nullptr;
    scratch.frozen = false;
    uint32_t played[kChannels];
    uint8_t wanted[kChannels];
    for (int ch = 0; ch < kChannels; ch++)
    {
        Morph& m = morph[ch];
        const Channel& c = channels[ch];
        m.steps = 0;
        m.bend = 0;
        MorphStep& w = m.way[0];
        w.count = c.openCount;
        for (uint8_t i = 0; i < c.openCount; i++)
            w.notes[i] = c.openNotes[i];
        w.noteIndex = c.noteIndex;
        w.pingPongDir = c.pingPongDir;
        w.degree = c.degree;
        w.degreeDir = c.degreeDir;
        played[ch] = scratch.channels[ch].notesPlayed;
        wanted[ch] = (held & (1u << ch)) ? morphReach : 0;
    }
    for (int t = 0; t < kMicroStepsPerBar * 16; t++)
    {
        scratch.onMicroStep();
        bool all = true;
        for (int ch = 0; ch < kChannels; ch++)
        {
            Morph& m = morph[ch];
            if (m.steps >= wanted[ch])
                continue;
            const Channel& s = scratch.channels[ch];
            if (s.notesPlayed != played[ch])
            {
                played[ch] = s.notesPlayed;
                MorphStep& w = m.way[++m.steps];
                w.count = s.lastCount > kMaxVoices ? kMaxVoices : s.lastCount;
                for (uint8_t i = 0; i < w.count; i++)
                    w.notes[i] = s.lastNotes[i];
                w.noteIndex = s.noteIndex;
                w.pingPongDir = s.pingPongDir;
                w.degree = s.degree;
                w.degreeDir = s.degreeDir;
            }
            all = all && m.steps >= wanted[ch];
        }
        if (all)
            break;
    }
    lock();
    syncOctavesLocked();
    unlock();
}

// The channel's sounding notes become these: what's gone is released, what's
// new is struck (new ones first, so a voice moving is legato).
void Engine::setSounding(Channel& c, const uint8_t* notes, uint8_t count)
{
    const uint8_t ch = static_cast<uint8_t>(&c - channels);
    if (c.openSampler || (c.openCount == 0 && c.expr.output == ChannelOutput::sampler))
    {
        // One voice a track: the first note.
        const bool same = count > 0 && c.openCount > 0 && c.openNotes[0] == notes[0];
        if (same)
            return;
        if (c.openCount > 0 && out.sampleOff)
            out.sampleOff(ch);
        c.openCount = 0;
        c.openSampler = c.expr.output == ChannelOutput::sampler;
        if (count > 0)
        {
            if (out.sampleOn)
                out.sampleOn(ch, c.expr.instrument, notes[0], c.expr.velocity);
            c.openNotes[c.openCount++] = notes[0];
        }
        return;
    }
    if (c.openCount == 0)
        c.openMidiChannel = c.expr.midiChannel;
    for (uint8_t i = 0; i < count; i++)
    {
        bool have = false;
        for (uint8_t j = 0; j < c.openCount; j++)
            have |= c.openNotes[j] == notes[i];
        if (have || c.openCount >= kMaxVoices)
            continue;
        if (out.noteOn)
            out.noteOn(notes[i], c.expr.velocity, c.openMidiChannel);
        c.openNotes[c.openCount++] = notes[i];
    }
    for (uint8_t j = 0; j < c.openCount;)
    {
        bool keep = false;
        for (uint8_t i = 0; i < count; i++)
            keep |= notes[i] == c.openNotes[j];
        if (keep)
        {
            j++;
            continue;
        }
        if (out.noteOff)
            out.noteOff(c.openNotes[j], c.openMidiChannel);
        c.openNotes[j] = c.openNotes[--c.openCount];
    }
    if (c.gateRemaining == 0 && c.openCount > 0)
        c.gateRemaining = static_cast<uint16_t>(stepLength(c));
}

// One step of the way, amount 0 (a) .. 1000 (b).
void Engine::morphBetween(int ch, const MorphStep& from, const MorphStep& to, int amount)
{
    Morph& m = morph[ch];
    Channel& c = channels[ch];
    if (morphJump)
    {
        // Straight to the notes, as the wheel passes halfway.
        if (m.bend != 0)
        {
            if (out.pitchBend)
                out.pitchBend(0, c.openMidiChannel);
            m.bend = 0;
        }
        const MorphStep& w = amount >= 500 ? to : from;
        setSounding(c, w.notes, w.count);
        return;
    }
    if (from.count == 1 && to.count == 1 && !c.openSampler)
    {
        // Pitch from one note to the next; the sounding note is moved
        // (re-struck) only when the bend would pass the range.
        const int a = from.notes[0];
        const int b = to.notes[0];
        const int target100 = a * 100 + (b - a) * amount / 10; // in 1/100 semitone
        int base = c.openCount > 0 ? c.openNotes[0] : a;
        const int range100 = bendRange * 100;
        if (c.openCount != 1 || target100 - base * 100 > range100 || base * 100 - target100 > range100)
        {
            base = (target100 + 50) / 100;
            base = base < 0 ? 0 : (base > 127 ? 127 : base);
            const uint8_t n = static_cast<uint8_t>(base);
            setSounding(c, &n, 1);
        }
        int bend = (target100 - base * 100) * 8191 / range100;
        bend = bend > 8191 ? 8191 : (bend < -8192 ? -8192 : bend);
        if (bend != m.bend && out.pitchBend)
            out.pitchBend(static_cast<int16_t>(bend), c.openMidiChannel);
        m.bend = static_cast<int16_t>(bend);
        return;
    }
    if (m.bend != 0)
    {
        if (out.pitchBend)
            out.pitchBend(0, c.openMidiChannel);
        m.bend = 0;
    }
    // A voice at a time: pair the notes in pitch order, then move the pairs
    // with the smallest steps first.
    uint8_t a[kMaxVoices], b[kMaxVoices];
    const uint8_t na = from.count, nb = to.count;
    for (uint8_t i = 0; i < na; i++)
        a[i] = from.notes[i];
    for (uint8_t i = 0; i < nb; i++)
        b[i] = to.notes[i];
    auto sortNotes = [](uint8_t* v, uint8_t n) {
        for (uint8_t i = 1; i < n; i++)
            for (uint8_t j = i; j > 0 && v[j - 1] > v[j]; j--)
            {
                const uint8_t t = v[j];
                v[j] = v[j - 1];
                v[j - 1] = t;
            }
    };
    sortNotes(a, na);
    sortNotes(b, nb);
    const uint8_t pairs = na > nb ? na : nb;
    if (pairs == 0)
        return;
    int distance[kMaxVoices];
    uint8_t order[kMaxVoices];
    for (uint8_t i = 0; i < pairs; i++)
    {
        // Voices that appear or vanish move last.
        distance[i] = i < na && i < nb ? (a[i] > b[i] ? a[i] - b[i] : b[i] - a[i]) : 200;
        order[i] = i;
    }
    for (uint8_t i = 1; i < pairs; i++)
        for (uint8_t j = i; j > 0 && distance[order[j - 1]] > distance[order[j]]; j--)
        {
            const uint8_t t = order[j];
            order[j] = order[j - 1];
            order[j - 1] = t;
        }
    const int moved = (amount * pairs + 500) / 1000;
    uint8_t notes[kMaxVoices];
    uint8_t count = 0;
    for (uint8_t k = 0; k < pairs; k++)
    {
        const uint8_t i = order[k];
        const bool moves = k < moved;
        if (moves && i < nb)
            notes[count++] = b[i];
        else if (!moves && i < na)
            notes[count++] = a[i];
    }
    setSounding(c, notes, count);
}

void Engine::morphChannel(int ch, int amount)
{
    const Morph& m = morph[ch];
    if (m.steps == 0)
        return;
    // 1000 a note; a channel with fewer notes found stays on its last.
    int step = amount / 1000;
    int into = amount - step * 1000;
    if (step >= m.steps)
    {
        step = m.steps - 1;
        into = 1000;
    }
    morphBetween(ch, m.way[step], m.way[step + 1], into);
}

void Engine::setMorph(int amount)
{
    if (!frozen)
        return;
    // As far as the furthest channel's notes go.
    uint8_t most = 0;
    for (const Morph& m : morph)
        most = m.steps > most ? m.steps : most;
    const int top = 1000 * most;
    amount = amount < 0 ? 0 : (amount > top ? top : amount);
    if (amount == morphAmount)
        return;
    lock();
    morphAmount = amount;
    for (int ch = 0; ch < kChannels; ch++)
        morphChannel(ch, amount);
    syncOctavesLocked();
    unlock();
}

void Engine::setFreezeOctaves(uint8_t n)
{
    lock();
    freezeOctaves = n > 2 ? 2 : n;
    syncOctavesLocked();
    unlock();
}

// Each held channel's copies: its notes an octave or two up, those not
// already sounding on it; what's no longer wanted released, what's new
// struck. None when not frozen.
void Engine::syncOctavesLocked()
{
    for (int ch = 0; ch < kChannels; ch++)
    {
        Channel& c = channels[ch];
        uint8_t want[kMaxVoices * 2];
        uint8_t wantCount = 0;
        const bool held = frozen && (frozenChannels & (1u << ch)) && !c.openSampler;
        for (uint8_t k = 1; held && k <= freezeOctaves; k++)
            for (uint8_t i = 0; i < c.openCount && wantCount < kMaxVoices * 2; i++)
            {
                const int n = c.openNotes[i] + 12 * k;
                bool skip = n > 127;
                for (uint8_t j = 0; j < c.openCount && !skip; j++)
                    skip = c.openNotes[j] == n;
                for (uint8_t j = 0; j < wantCount && !skip; j++)
                    skip = want[j] == n;
                if (!skip)
                    want[wantCount++] = static_cast<uint8_t>(n);
            }
        // Gone (or moved to another MIDI channel): released.
        uint8_t kept = 0;
        for (uint8_t i = 0; i < c.copyCount; i++)
        {
            bool still = c.copyMidiChannel == c.openMidiChannel;
            if (still)
            {
                still = false;
                for (uint8_t j = 0; j < wantCount; j++)
                    still |= want[j] == c.copyNotes[i];
            }
            if (still)
                c.copyNotes[kept++] = c.copyNotes[i];
            else if (out.noteOff)
                out.noteOff(c.copyNotes[i], c.copyMidiChannel);
        }
        c.copyCount = kept;
        c.copyMidiChannel = c.openMidiChannel;
        const uint8_t velocity = static_cast<uint8_t>(c.openVelocity * 3 / 4 > 0 ? c.openVelocity * 3 / 4 : 1);
        for (uint8_t j = 0; j < wantCount; j++)
        {
            bool have = false;
            for (uint8_t i = 0; i < c.copyCount; i++)
                have |= c.copyNotes[i] == want[j];
            if (have)
                continue;
            if (out.noteOn)
                out.noteOn(want[j], velocity, c.copyMidiChannel);
            c.copyNotes[c.copyCount++] = want[j];
        }
    }
}

int Engine::getHeatLevel() const
{
    if (heatDir == 0)
        return 0;
    const uint32_t span = static_cast<uint32_t>(heatBeats) * kMicroStepsPerStep * 4;
    return heatTicks >= span ? 1000 : static_cast<int>(heatTicks * 1000 / span);
}

uint8_t Engine::rangeFor(const Channel& c) const
{
    const uint8_t self = static_cast<uint8_t>(1u << (&c - channels));
    int r = c.expr.range;
    if (boostMask & self)
        r += rangeLift;
    if (heatDir != 0 && (heatMask & self))
    {
        // Two octaves wider hot, two narrower cool, as it builds.
        const int add = (2 * getHeatLevel() + 500) / 1000;
        r += heatDir > 0 ? add : -add;
    }
    return static_cast<uint8_t>(r < 1 ? 1 : (r > 4 ? 4 : r));
}

uint8_t Engine::getMorphStep(int ch, uint8_t* stepCount) const
{
    const uint8_t steps = validChannel(ch) && frozen ? morph[ch].steps : 0;
    if (stepCount)
        *stepCount = steps;
    const int at = (morphAmount + 500) / 1000;
    return static_cast<uint8_t>(at > steps ? steps : at);
}

uint8_t Engine::getMorphNotes(int ch, uint8_t step, uint8_t* notes) const
{
    if (!validChannel(ch) || !frozen || step > morph[ch].steps)
        return 0;
    const MorphStep& w = morph[ch].way[step];
    for (uint8_t i = 0; i < w.count; i++)
        notes[i] = w.notes[i];
    return w.count;
}

void Engine::unfreeze()
{
    if (!frozen)
        return;
    lock();
    for (int ch = 0; ch < kChannels; ch++)
    {
        Morph& m = morph[ch];
        Channel& c = channels[ch];
        if (m.steps == 0)
            continue;
        // Land on the nearest step of the way and carry on after it.
        const uint8_t step = getMorphStep(ch, nullptr);
        const MorphStep& w = m.way[step];
        if (m.bend != 0 && out.pitchBend)
            out.pitchBend(0, c.openMidiChannel);
        if (m.bend != 0)
            c.lastBend = 0; // a Fine pitch modulator sends its own again
        m.bend = 0;
        setSounding(c, w.notes, w.count);
        if (step > 0)
        {
            c.noteIndex = w.noteIndex;
            c.pingPongDir = w.pingPongDir;
            c.degree = w.degree;
            c.degreeDir = w.degreeDir;
            c.lastCount = w.count;
            for (uint8_t i = 0; i < w.count; i++)
                c.lastNotes[i] = w.notes[i];
            c.notesPlayed += step;
        }
    }
    frozen = false;
    frozenChannels = 0;
    clockHeld = false;
    morphAmount = 0;
    syncOctavesLocked(); // the copies released
    unlock();
}

uint8_t Engine::getHeldNotes(int ch, uint8_t* notes) const
{
    return getMorphNotes(ch, 0, notes);
}

uint8_t Engine::getNextNotesFor(int ch, uint8_t* notes) const
{
    if (!validChannel(ch) || !frozen || morph[ch].steps == 0)
        return 0;
    return getMorphNotes(ch, 1, notes);
}

Key Engine::keyFor(const Expression& x, const Key& global) const
{
    Key k = global;
    switch (x.keyMode)
    {
        case KeyMode::offset: k.root = static_cast<uint8_t>((global.root + x.keyOffset) % 12); break;
        case KeyMode::own:
            k.root = x.ownRoot;
            k.scale = x.ownScale;
            break;
        default: break;
    }
    return k;
}

Key Engine::getChannelKey(int ch) const
{
    if (!validChannel(ch))
        return globalStaged;
    const Channel& c = channels[ch];
    if (c.staged.mode == NoteMode::seq)
        return seqKeyFor(c.stagedExpr, c.staged, globalStaged);
    return keyFor(c.stagedExpr, globalStaged);
}

namespace
{
// Semitone offsets of a scale's notes above its root, from the stock 12-bit
// masks (bit n set = n semitones above the root is in the scale).
uint8_t scaleIntervals(const Key& key, uint8_t* intervals)
{
    uint8_t len = 0;
    const uint16_t mask = scaleDef[key.scale <= MAX_SCALE ? key.scale : 0] | 1u;
    for (uint8_t n = 0; n < 12; n++)
        if (mask & (1u << n))
            intervals[len++] = n;
    return len;
}
} // namespace

// The note order (SEQ's Fwd, Back, Pong, Rand) on a scale or arp run: Fwd
// as the mode says (up, or up and down), Back the other way round (down, or
// down and up), Pong up and down whichever, Rand anywhere in the run.
bool isScalePattern(NoteMode m)
{
    return m >= NoteMode::scale3s && m < NoteMode::count && m != NoteMode::walkBass;
}

namespace
{
// The jazz patterns that are a cell (scale-step offsets) on each step up.
struct Cell
{
    uint8_t n;
    int8_t step[4];
};
const Cell* cellOf(NoteMode m)
{
    static const Cell kDigital = {4, {0, 1, 2, 4}};
    static const Cell kBroken = {2, {0, 2}};
    static const Cell kTriads = {3, {0, 2, 4}};
    static const Cell kSevenths = {4, {0, 2, 4, 6}};
    static const Cell kUpper = {4, {2, 4, 6, 8}};
    static const Cell kQuartal = {3, {0, 3, 6}};
    switch (m)
    {
        case NoteMode::digital1235: return &kDigital;
        case NoteMode::broken3rds: return &kBroken;
        case NoteMode::triadsUp: return &kTriads;
        case NoteMode::seventhsUp: return &kSevenths;
        case NoteMode::upper3579: return &kUpper;
        case NoteMode::quartalCells: return &kQuartal;
        default: return nullptr;
    }
}
// Triad pairs: the triads on 1 and 2, alternating, then an octave (len
// scale steps) up.
constexpr int8_t kTriadPair[6] = {0, 2, 4, 1, 3, 5};

// A scale pattern as a list over `range` scale steps (len of them an
// octave): its length, and the scale step at each place in it.
int16_t patternLength(NoteMode m, int16_t range, int16_t len)
{
    if (const Cell* c = cellOf(m))
    {
        // A cell on each step, the last one's top note inside the range.
        const int16_t groups = range - c->step[c->n - 1] > 1 ? static_cast<int16_t>(range - c->step[c->n - 1]) : 1;
        return static_cast<int16_t>(groups * c->n);
    }
    if (m == NoteMode::triadPairs)
    {
        const int16_t octave = len > 0 ? len : 7;
        const int16_t groups = range > 6 ? static_cast<int16_t>((range - 6) / octave + 1) : 1;
        return static_cast<int16_t>(groups * 6);
    }
    switch (m)
    {
        case NoteMode::scale3s:
        case NoteMode::scale4s:
        case NoteMode::scale5s:
        {
            // Groups of k, each a step higher, the last ending at the top.
            const int16_t k = static_cast<int16_t>(3 + (static_cast<int>(m) - static_cast<int>(NoteMode::scale3s)));
            const int16_t groups = range - k + 1 > 1 ? static_cast<int16_t>(range - k + 1) : 1;
            return static_cast<int16_t>(groups * k);
        }
        case NoteMode::arp4ths: return static_cast<int16_t>(range > 1 ? (range - 1) / 3 + 1 : 1);
        case NoteMode::arp5ths: return static_cast<int16_t>(range > 1 ? (range - 1) / 4 + 1 : 1);
        default: return range;
    }
}

int16_t patternDegree(NoteMode m, int16_t i, int16_t len)
{
    if (const Cell* c = cellOf(m))
        return static_cast<int16_t>(i / c->n + c->step[i % c->n]);
    if (m == NoteMode::triadPairs)
        return static_cast<int16_t>((i / 6) * (len > 0 ? len : 7) + kTriadPair[i % 6]);
    switch (m)
    {
        case NoteMode::scale3s: return static_cast<int16_t>(i / 3 + i % 3);
        case NoteMode::scale4s: return static_cast<int16_t>(i / 4 + i % 4);
        case NoteMode::scale5s: return static_cast<int16_t>(i / 5 + i % 5);
        case NoteMode::arp4ths: return static_cast<int16_t>(3 * i);
        case NoteMode::arp5ths: return static_cast<int16_t>(4 * i);
        default: return i;
    }
}
} // namespace

int16_t Engine::advanceRun(Channel& c, int16_t i, int16_t n, bool upDown)
{
    if (n <= 1)
        return 0;
    const NoteDirection dir = c.active.direction;
    if (dir == NoteDirection::random)
        return static_cast<int16_t>(out.randomBelow ? out.randomBelow(static_cast<uint8_t>(n < 255 ? n : 255)) : 0);
    if (dir == NoteDirection::pingPong || upDown)
    {
        // Bouncing: degreeDir starts at +1 (up), so Back flips its sense.
        const int sign = dir == NoteDirection::backward ? -1 : 1;
        int step = sign * c.degreeDir;
        if (i + step >= n || i + step < 0)
        {
            c.degreeDir = static_cast<int8_t>(-c.degreeDir);
            step = -step;
        }
        return static_cast<int16_t>(i + step);
    }
    if (dir == NoteDirection::backward)
        return static_cast<int16_t>(i == 0 ? n - 1 : i - 1);
    return static_cast<int16_t>((i + 1) % n);
}

uint8_t Engine::nextGeneratedNotes(Channel& c, uint8_t* notes)
{
    // Voiced by a progression: the line in its home key (voiceNotes finds
    // the chord's notes after).
    if (c.active.mode == NoteMode::walkBass)
        return walkBassNote(c, notes);
    const Key key = keyFor(c.expr, voicedFor(c) ? progHome : globalActive);
    uint8_t intervals[12];
    const uint8_t len = scaleIntervals(key, intervals);
    const uint8_t octaves = rangeFor(c);
    const int16_t range = static_cast<int16_t>(len * octaves);

    auto noteFor = [&](int degree) {
        int note = 12 * c.expr.octave + key.root + 12 * (degree / len) + intervals[degree % len] +
                   c.expr.transpose;
        return static_cast<uint8_t>(clampValue<int>(note, 0, 127));
    };

    uint8_t steps[kMaxVoices];

    // Arps: step through the chord's tones in every octave of the range.
    if (c.active.mode == NoteMode::arpUp || c.active.mode == NoteMode::arpUpDown)
    {
        ChordType t = c.expr.chord == ChordType::single ? ChordType::triad : c.expr.chord;
        const uint8_t perOctave = chordSteps(t, steps);
        const int16_t tones = static_cast<int16_t>(perOctave * octaves);
        int16_t& i = c.degree;
        if (c.seedNote >= 0)
        {
            // Coming in: from the chord tone nearest the last note.
            int best = 0, bestDistance = 1000;
            for (int16_t k = 0; k < tones; k++)
            {
                const int n = noteFor(steps[k % perOctave] + len * (k / perOctave));
                const int dist = n > c.seedNote ? n - c.seedNote : c.seedNote - n;
                if (dist < bestDistance)
                {
                    bestDistance = dist;
                    best = k;
                }
            }
            i = static_cast<int16_t>(best);
            c.seedNote = -1;
        }
        if (i < 0 || i >= tones)
            i = 0;

        // A chord's steps can reach past the octave (a 9th): degrees keep
        // counting up the scale, so that still lands on the right note.
        notes[0] = noteFor(steps[i % perOctave] + len * (i / perOctave));

        i = advanceRun(c, i, tones, c.active.mode == NoteMode::arpUpDown);
        return 1;
    }

    // A scale pattern: its place in the pattern (c.degree), played and
    // moved on as a run is, then chords stack on its note as on a scale.
    int16_t& d = c.degree;
    int16_t played = 0;
    if (isScalePattern(c.active.mode))
    {
        const int16_t n = patternLength(c.active.mode, range, len);
        if (c.seedNote >= 0)
        {
            int best = 0, bestDistance = 1000;
            for (int16_t k = 0; k < n; k++)
            {
                const int note = noteFor(patternDegree(c.active.mode, k, len));
                const int dist = note > c.seedNote ? note - c.seedNote : c.seedNote - note;
                if (dist < bestDistance)
                {
                    bestDistance = dist;
                    best = k;
                }
            }
            d = static_cast<int16_t>(best);
            c.seedNote = -1;
        }
        if (d < 0 || d >= n)
            d = 0;
        played = patternDegree(c.active.mode, d, len);
        d = advanceRun(c, d, n, false);
    }
    else
    {
    if (c.seedNote >= 0)
    {
        // Coming in: from the scale note nearest the last note.
        int best = 0, bestDistance = 1000;
        for (int16_t k = 0; k < range; k++)
        {
            const int n = noteFor(k);
            const int dist = n > c.seedNote ? n - c.seedNote : c.seedNote - n;
            if (dist < bestDistance)
            {
                bestDistance = dist;
                best = k;
            }
        }
        d = static_cast<int16_t>(best);
        c.seedNote = -1;
    }
    switch (c.active.mode)
    {
        case NoteMode::random: d = out.randomBelow ? out.randomBelow(static_cast<uint8_t>(range)) : 0; break;
        case NoteMode::walk:
        {
            int16_t step = out.randomBelow ? static_cast<int16_t>(out.randomBelow(5)) - 2 : 1;
            d += step;
            // Bounce off the ends of the range.
            if (d < 0)
                d = -d;
            if (d >= range)
                d = static_cast<int16_t>(2 * (range - 1) - d);
            break;
        }
        default: break; // the scale runs play d, then move on below
    }
    if (d < 0)
        d = 0;
    if (d >= range)
        d = static_cast<int16_t>(range - 1);

    played = d;

    if (c.active.mode == NoteMode::scaleUp || c.active.mode == NoteMode::scaleUpDown)
        d = advanceRun(c, d, range, c.active.mode == NoteMode::scaleUpDown);
    }

    // A chord stacks scale steps on the chosen note; chord tones may reach
    // above the range. (Altered: semitones.)
    uint8_t count = 1;
    steps[0] = 0;
    if (rollChord(c))
    {
        const ChordType t = heatedChord(c, c.expr.chord);
        uint8_t semis[kMaxVoices];
        const uint8_t chromatic = chordSemitones(t, semis);
        if (chromatic > 0)
        {
            const int base = noteFor(played);
            for (uint8_t k = 0; k < chromatic; k++)
                notes[k] = static_cast<uint8_t>(clampValue<int>(base + semis[k], 0, 127));
            return chromatic;
        }
        count = chordSteps(t, steps);
    }
    for (uint8_t k = 0; k < count; k++)
        notes[k] = noteFor(played + steps[k]);
    return count;
}

Key Engine::seqKeyFor(const Expression& x, const Rhythm& r, const Key& global) const
{
    Key k = global;
    switch (x.seqKeyMode)
    {
        case KeyMode::offset: k.root = static_cast<uint8_t>((global.root + x.keyOffset) % 12); break;
        case KeyMode::own:
            k.root = r.homeRoot;
            k.scale = r.homeScale;
            break;
        default: break;
    }
    return k;
}

namespace
{
bool noteInScale(int note, const Key& k)
{
    const uint16_t mask = scaleDef[k.scale <= MAX_SCALE ? k.scale : 0] | 1u;
    return (mask >> ((note - k.root + 120) % 12)) & 1u;
}

// The nearest note in the key; on a tie, the lower one.
int snapToKey(int note, const Key& k)
{
    for (int d = 0; d < 12; d++)
    {
        if (noteInScale(note - d, k))
            return note - d;
        if (noteInScale(note + d, k))
            return note + d;
    }
    return note;
}
} // namespace

bool Engine::pulseStartsNow(const Channel& c) const
{
    if (c.microStepInStep != 0 || !c.expr.enabled || c.expr.muted)
        return false;
    Rhythm cycle = c.active;
    if (c.cyclePulses >= 0)
        cycle.pulses = c.cyclePulses < cycle.steps ? static_cast<uint8_t>(c.cyclePulses) : cycle.steps;
    const uint8_t self = static_cast<uint8_t>(1u << (&c - channels));
    if (pulseBoost > 0 && (boostMask & self))
    {
        const int more = cycle.pulses + pulseBoost;
        cycle.pulses = more > cycle.steps ? cycle.steps : static_cast<uint8_t>(more);
    }
    return stepIsPulse(cycle, c.step);
}

// A ghost note: the last notes again, soft and short, on a rest (only if
// nothing's still sounding, so a held note isn't cut).
void Engine::playGhost(Channel& c)
{
    if (!c.expr.enabled || c.expr.muted || !outputEnabled || c.lastCount == 0 || c.openCount > 0)
        return;
    const uint8_t velocity = static_cast<uint8_t>(c.expr.velocity * 22 / 100 > 0 ? c.expr.velocity * 22 / 100 : 1);
    const uint16_t length = stepLength(c) / 4;
    c.openMidiChannel = c.expr.midiChannel;
    c.openSampler = c.expr.output == ChannelOutput::sampler;
    if (c.openSampler)
    {
        if (out.sampleOn)
            out.sampleOn(static_cast<uint8_t>(&c - channels), c.expr.instrument, c.lastNotes[0], velocity);
        c.openNotes[c.openCount++] = c.lastNotes[0];
    }
    else
        for (uint8_t i = 0; i < c.lastCount && c.openCount < kMaxVoices; i++)
        {
            if (out.noteOn)
                out.noteOn(c.lastNotes[i], velocity, c.openMidiChannel);
            c.openNotes[c.openCount++] = c.lastNotes[i];
        }
    c.gateRemaining = length > 0 ? length : 1;
}

void Engine::releaseHeld()
{
    for (Channel& c : channels)
    {
        if (c.openCount == 0)
            continue;
        // In the key this channel plays in now (its own key, or the SEQ
        // list's), its transpose taken off.
        const Key k = c.active.mode == NoteMode::seq ? seqKeyFor(c.expr, c.active, globalActive)
                                                     : keyFor(c.expr, globalActive);
        auto clashes = [&](int note) { return !noteInScale(note - c.expr.transpose, k); };
        if (c.openSampler)
        {
            if (heldNotes == HeldNotes::releaseAll || clashes(c.openNotes[0]))
                closeNote(c);
            continue;
        }
        uint8_t kept = 0;
        for (uint8_t i = 0; i < c.openCount; i++)
        {
            const uint8_t n = c.openNotes[i];
            if (heldNotes == HeldNotes::releaseAll || clashes(n))
            {
                if (out.noteOff)
                    out.noteOff(n, c.openMidiChannel);
            }
            else
                c.openNotes[kept++] = n;
        }
        c.openCount = kept;
        if (kept == 0)
            c.gateRemaining = 0;
    }
}

// A SEQ list note as played: moved from the list's home key to the key the
// channel follows (the shorter way round, so a melody moves at most a
// tritone), snapped into that key's scale, then transposed.
uint8_t Engine::seqNote(const Channel& c, uint8_t listNote) const
{
    int note = listNote;
    if (c.expr.seqKeyMode != KeyMode::own)
    {
        // Voiced by a progression: moved to the progression's home key, the
        // chord's notes are found after (voiceNotes).
        const Key target = seqKeyFor(c.expr, c.active, voicedFor(c) ? progHome : globalActive);
        int shift = (target.root - c.active.homeRoot + 12) % 12;
        if (shift > 6)
            shift -= 12;
        note = snapToKey(note + shift, target);
    }
    note += c.expr.transpose;
    return static_cast<uint8_t>(clampValue<int>(note, 0, 127));
}

// Whether a progression's voicing moves this channel's notes (rather than
// transposing them with each chord).
bool Engine::voicedFor(const Channel& c) const
{
    if (!progressing || progVoicing == ProgVoicing::transpose)
        return false;
    const NoteMode m = c.active.mode;
    if (m == NoteMode::arpUp || m == NoteMode::arpUpDown || m == NoteMode::walkBass)
        return false; // arps and a walking bass follow the chord
    return (m == NoteMode::seq ? c.expr.seqKeyMode : c.expr.keyMode) != KeyMode::own;
}

namespace
{
// The chord on a key's root: its 1st, 3rd and 5th scale notes, and its 7th
// for the scales named as sevenths (Dorian, Mixolydian, Lydian...).
uint8_t chordTonesOf(const Key& k, uint8_t* pcs)
{
    // The jazz scales' chords: Altered (Super Locrian) a dominant with a #9,
    // Diminished and Whole-tone their own 7ths.
    const uint8_t* special = nullptr;
    static const uint8_t kAltered[] = { 0, 4, 10, 3 }, kDim[] = { 0, 3, 6, 9 }, kWhole[] = { 0, 4, 8, 10 };
    if (k.scale == 25)
        special = kAltered;
    else if (k.scale == 24)
        special = kDim;
    else if (k.scale == 23)
        special = kWhole;
    if (special != nullptr)
    {
        for (int i = 0; i < 4; i++)
            pcs[i] = static_cast<uint8_t>((k.root + special[i]) % 12);
        return 4;
    }
    const uint16_t mask = scaleDef[k.scale <= MAX_SCALE ? k.scale : 0] | 1u;
    uint8_t scale[12];
    uint8_t n = 0;
    for (int i = 0; i < 12; i++)
        if ((mask >> i) & 1u)
            scale[n++] = static_cast<uint8_t>((k.root + i) % 12);
    if (n < 5)
    {
        pcs[0] = k.root;
        pcs[1] = static_cast<uint8_t>((k.root + 7) % 12);
        return 2;
    }
    pcs[0] = scale[0];
    pcs[1] = scale[2];
    pcs[2] = scale[4];
    const bool seventh = k.scale == 3 || k.scale == 4 || k.scale == 6 || k.scale == 8 || k.scale == 9 ||
                         k.scale == 10;
    if (seventh && n >= 7)
    {
        pcs[3] = scale[6];
        return 4;
    }
    return 3;
}

bool isChordTone(int note, const uint8_t* pcs, uint8_t count)
{
    const int pc = (note % 12 + 12) % 12;
    for (uint8_t i = 0; i < count; i++)
        if (pcs[i] == pc)
            return true;
    return false;
}

// The nearest chord tone (on a tie, the lower), not one in `taken`.
int nearestChordTone(int note, const uint8_t* pcs, uint8_t count, const uint8_t* taken, uint8_t takenCount)
{
    for (int d = 0; d < 24; d++)
        for (int s = -1; s <= 1; s += 2)
        {
            const int n = note + s * d;
            if (n < 0 || n > 127 || !isChordTone(n, pcs, count))
                continue;
            bool used = false;
            for (uint8_t t = 0; t < takenCount; t++)
                used |= taken[t] == n;
            if (!used)
                return n;
            if (d == 0)
                break;
        }
    return note;
}
} // namespace

// The notes moved as little as they can into the chord playing: a chord's
// voices (or every note, for Chord tones) to its tones, a single note (for
// Smooth) to its scale.
void Engine::voiceNotes(const Channel& c, uint8_t* notes, uint8_t count) const
{
    const Key chord = harmonyKey(c, c.active.mode == NoteMode::seq ? seqKeyFor(c.expr, c.active, globalActive)
                                                                   : keyFor(c.expr, globalActive));
    if (count == 1 && progVoicing == ProgVoicing::smooth)
    {
        notes[0] = static_cast<uint8_t>(clampValue<int>(snapToKey(notes[0], chord), 0, 127));
        return;
    }
    uint8_t pcs[4];
    const uint8_t tones = chordTonesOf(chord, pcs);
    uint8_t taken[kMaxVoices];
    for (uint8_t i = 0; i < count; i++)
    {
        notes[i] = static_cast<uint8_t>(nearestChordTone(notes[i], pcs, tones, taken, i));
        taken[i] = notes[i];
    }
}

bool Engine::rollChord(const Channel& c)
{
    if (c.expr.chord == ChordType::single)
        return false;
    if (c.expr.chordChance >= 100)
        return true;
    uint8_t roll = out.randomPercent ? out.randomPercent() : 0;
    return roll < c.expr.chordChance;
}

namespace
{
// `steps` scale notes above `note` in the key (if `note` isn't in the scale
// the count starts from it anyway).
int stepUpInKey(int note, uint8_t steps, const Key& k)
{
    for (uint8_t s = 0; s < steps; s++)
    {
        do
            note++;
        while (note < 127 && !noteInScale(note, k));
    }
    return note;
}
} // namespace

uint8_t Engine::nextSeqNotes(Channel& c, uint8_t* notes)
{
    const Rhythm& r = c.active;
    const uint8_t count = entryCount(r);

    if (c.noteIndex >= count)
        c.noteIndex = 0;
    const uint8_t entry = c.noteIndex;

    if (count > 1)
    {
        switch (r.direction)
        {
            case NoteDirection::forward: c.noteIndex = (c.noteIndex + 1) % count; break;
            case NoteDirection::backward:
                c.noteIndex = c.noteIndex == 0 ? count - 1 : c.noteIndex - 1;
                break;
            case NoteDirection::pingPong:
            {
                int next = c.noteIndex + c.pingPongDir;
                if (next >= count || next < 0)
                {
                    c.pingPongDir = -c.pingPongDir;
                    next = c.noteIndex + c.pingPongDir;
                }
                c.noteIndex = static_cast<uint8_t>(next);
                break;
            }
            case NoteDirection::random:
                c.noteIndex = out.randomBelow ? out.randomBelow(count) : 0;
                break;
            default: c.noteIndex = 0; break;
        }
    }

    const uint8_t start = entryStart(r, entry);
    const uint8_t length = entryLength(r, entry);

    // An entry entered as a chord plays as entered.
    if (length > 1)
    {
        uint8_t n = 0;
        for (uint8_t i = 0; i < length && n < kMaxVoices; i++)
            notes[n++] = seqNote(c, r.notes[start + i]);
        return n;
    }

    // A single note can have the Chord setting stacked on it, in the key
    // the channel plays in.
    notes[0] = seqNote(c, r.notes[start]);
    if (!rollChord(c))
        return 1;

    const Key key = seqKeyFor(c.expr, r, globalActive);
    const ChordType t = heatedChord(c, c.expr.chord);
    const int base = notes[0];
    uint8_t steps[kMaxVoices];
    const uint8_t chromatic = chordSemitones(t, steps);
    if (chromatic > 0)
    {
        for (uint8_t k = 0; k < chromatic; k++)
            notes[k] = static_cast<uint8_t>(clampValue<int>(base + steps[k], 0, 127));
        return chromatic;
    }
    const uint8_t tones = chordSteps(t, steps);
    for (uint8_t k = 0; k < tones; k++)
        notes[k] = static_cast<uint8_t>(clampValue<int>(stepUpInKey(base, steps[k], key), 0, 127));
    return tones;
}

uint16_t Engine::stepLength(const Channel& c) const
{
    const uint32_t len = divisionToMicroSteps(c.stepDivision);
    const uint8_t self = static_cast<uint8_t>(1u << (&c - channels));
    uint32_t n = len;
    if (speedOverride != kSpeedOff && (speedMask & self))
        switch (speedOverride)
        {
            case kSpeedDouble: n = len / 2; break;
            case kSpeedHalf: n = len * 2; break;
            case kSpeedQuadruple: n = len / 4; break;
            case kSpeedTriplets: n = len * 2 / 3; break;
            default: break;
        }
    return static_cast<uint16_t>(n < 1 ? 1 : (n > 0xFFFF ? 0xFFFF : n));
}

void Engine::setSpeedOverride(int8_t speed, uint8_t mask)
{
    if (speed < kSpeedOff || speed > kSpeedTriplets)
        speed = kSpeedOff;
    lock();
    const bool ending = speed == kSpeedOff && speedOverride != kSpeedOff;
    const uint8_t was = speedMask;
    speedOverride = speed;
    speedMask = mask;
    if (ending)
        // Back in step with the bar: where each would be had it kept its own
        // speed all along.
        for (int i = 0; i < kChannels; i++)
        {
            Channel& c = channels[i];
            if (!((was >> i) & 1) || c.active.steps == 0)
                continue;
            const uint32_t len = divisionToMicroSteps(c.stepDivision);
            c.step = static_cast<uint8_t>((playTime / len) % c.active.steps);
            c.microStepInStep = static_cast<uint16_t>(playTime % len);
        }
    unlock();
}

int Engine::hotFor(const Channel& c) const
{
    const uint8_t self = static_cast<uint8_t>(1u << (&c - channels));
    return heatHarmony && heatDir > 0 && (heatMask & self) ? getHeatLevel() : 0;
}

int Engine::coolFor(const Channel& c) const
{
    const uint8_t self = static_cast<uint8_t>(1u << (&c - channels));
    return heatHarmony && heatDir < 0 && (heatMask & self) ? getHeatLevel() : 0;
}

ChordType Engine::heatedChord(const Channel& c, ChordType t) const
{
    const int hot = hotFor(c);
    if (hot > 400)
    {
        const bool more = hot > 750;
        switch (t)
        {
            case ChordType::triad: return more ? ChordType::ninth : ChordType::seventh;
            case ChordType::seventh: return more ? ChordType::thirteenth : ChordType::ninth;
            case ChordType::ninth: return more ? ChordType::thirteenth : t;
            default: return t;
        }
    }
    if (coolFor(c) > 500)
        switch (t)
        {
            case ChordType::seventh:
            case ChordType::ninth:
            case ChordType::eleventh:
            case ChordType::thirteenth:
            case ChordType::sixNine:
            case ChordType::altered: return ChordType::triad;
            case ChordType::rootless: return ChordType::shell;
            default: return t;
        }
    return t;
}

Key Engine::harmonyKey(const Channel& c, const Key& k) const
{
    // A dominant (Mixolydian, Altered, Phrygian dominant), hot: its tritone
    // substitute, the dominant a tritone away (the same 3rd and 7th).
    if (hotFor(c) <= 650 || (k.scale != 9 && k.scale != 25 && k.scale != 8))
        return k;
    Key sub = k;
    sub.root = static_cast<uint8_t>((k.root + 6) % 12);
    sub.scale = 9;
    return sub;
}

uint32_t Engine::untilChordChange(const Channel& c) const
{
    const uint32_t t = launchCounter;
    const uint32_t beat = kMicroStepsPerStep * 4;
    uint32_t until;
    if (progressing)
        until = beat - t % beat + (progBeatsLeft > 1 ? progBeatsLeft - 1u : 0u) * beat;
    else
        until = kMicroStepsPerBar - t % kMicroStepsPerBar; // the key's chord, a bar at a time
    return until + c.microStepInStep;
}

Key Engine::nextChordKey(const Channel& c) const
{
    if (progressing && progression.count > 0)
    {
        const ProgSlot& s = progression.slot[(progSlot + 1) % progression.count];
        Key k = globalActive;
        k.root = static_cast<uint8_t>((progHome.root + s.root) % 12);
        k.scale = s.scale <= MAX_SCALE ? s.scale : 2;
        return harmonyKey(c, keyFor(c.expr, k));
    }
    return harmonyKey(c, keyFor(c.expr, globalActive));
}

uint8_t Engine::walkBassNote(Channel& c, uint8_t* notes)
{
    const Key key = harmonyKey(c, keyFor(c.expr, globalActive));
    const Key next = nextChordKey(c);
    const int low = clampValue<int>(12 * c.expr.octave + c.expr.transpose, 0, 115);
    const int high = clampValue<int>(low + 12 * rangeFor(c), low + 12, 127);
    auto fold = [&](int n) {
        while (n < low)
            n += 12;
        while (n > high)
            n -= 12;
        return n;
    };
    auto rnd = [&](uint8_t n) { return out.randomBelow ? static_cast<int>(out.randomBelow(n)) : 0; };
    const int prev = c.walkNote >= 0 ? c.walkNote : fold(low + key.root);
    const uint32_t bars4 = kMicroStepsPerBar * 4;
    const uint32_t stepStart = (launchCounter + bars4 - c.microStepInStep) % bars4;
    const uint32_t stepLen = stepLength(c);
    const bool onBeat = stepStart % (kMicroStepsPerStep * 4) == 0;
    const uint32_t chord = progressing ? progChanges : (playTime - c.microStepInStep) / kMicroStepsPerBar;
    const int hot = hotFor(c);
    int n;
    if (chord != c.walkChord)
    {
        // A new chord: its root.
        c.walkChord = chord;
        n = fold(nearestOf(key.root, prev));
    }
    else
    {
        const int target = fold(nearestOf(next.root, prev));
        if (untilChordChange(c) <= stepLen)
        {
            // The step into the next chord: a semitone away (mostly; always,
            // hot), or its fifth.
            if (rnd(100) < 70 + 30 * hot / 1000)
                n = target + (prev > target ? 1 : -1);
            else
                n = nearestOf((next.root + 7) % 12, target);
            if (n == prev) // already there: from the other side
                n = target + (prev > target ? -1 : 1);
        }
        else
        {
            // Toward the next root by a scale step (by a semitone, more as
            // Heat builds), a chord tone on the beat.
            int dir = target > prev ? 1 : (target < prev ? -1 : (rnd(2) ? 1 : -1));
            if (prev + dir > high || prev + dir < low)
                dir = -dir;
            if (hot > 0 && rnd(100) < hot / 20)
                n = prev + dir;
            else
            {
                n = prev;
                do
                    n += dir;
                while (n > 0 && n < 127 && n != prev + 12 * dir && !noteInScale(n, key));
            }
            if (onBeat)
            {
                uint8_t pcs[4];
                const uint8_t tones = chordTonesOf(key, pcs);
                if (!isChordTone(n, pcs, tones))
                {
                    const int m = nearestChordTone(n, pcs, tones, nullptr, 0);
                    if (m != prev)
                        n = m;
                }
            }
        }
        n = fold(n);
    }
    c.walkNote = static_cast<int16_t>(n);
    notes[0] = static_cast<uint8_t>(clampValue<int>(n, 0, 127));
    return 1;
}

void Engine::applyLanguage(Channel& c, uint8_t* notes, uint8_t count)
{
    (void)count;
    Language lang = c.expr.language;
    const int hot = hotFor(c);
    if (hot > 650)
        lang = Language::bebop;
    else if (hot > 300 && lang == Language::plain)
        lang = Language::guide;
    if (coolFor(c) > 500)
        lang = Language::guide;
    const int16_t approach = c.approach;
    c.approach = -1;
    if (lang == Language::plain)
        return;
    const uint32_t bars4 = kMicroStepsPerBar * 4;
    const uint32_t beat = kMicroStepsPerStep * 4;
    const uint32_t stepStart = (launchCounter + bars4 - c.microStepInStep) % bars4;
    const uint32_t stepLen = stepLength(c);
    const bool onBeat = stepStart % beat == 0;
    const bool beforeBeat = !onBeat && (stepStart + stepLen) % beat == 0;
    const Key chord = harmonyKey(c, c.active.mode == NoteMode::seq ? seqKeyFor(c.expr, c.active, globalActive)
                                                                   : keyFor(c.expr, globalActive));
    uint8_t pcs[4];
    const uint8_t tones = chordTonesOf(chord, pcs);
    if (onBeat)
    {
        if (lang == Language::bebop && approach >= 0)
            notes[0] = static_cast<uint8_t>(approach); // where the last note led
        else if (lang == Language::guide && tones >= 3)
        {
            const uint8_t guide[2] = { pcs[1], tones >= 4 ? pcs[3] : pcs[0] }; // the 3rd and 7th
            notes[0] = static_cast<uint8_t>(nearestChordTone(notes[0], guide, 2, nullptr, 0));
        }
        else
            notes[0] = static_cast<uint8_t>(nearestChordTone(notes[0], pcs, tones, nullptr, 0));
        return;
    }
    if (lang == Language::bebop && beforeBeat)
    {
        // A semitone off the chord tone nearest, leading into it on the beat
        // (from the side the line comes from, mostly).
        const int target = nearestChordTone(notes[0], pcs, tones, nullptr, 0);
        const int last = c.lastCount > 0 ? c.lastNotes[0] : target;
        bool above = last > target;
        if (out.randomBelow && out.randomBelow(3) == 0)
            above = !above;
        const int n = target + (above ? 1 : -1);
        if (n >= 0 && n <= 127)
        {
            notes[0] = static_cast<uint8_t>(n);
            c.approach = static_cast<int16_t>(target);
        }
    }
}

uint8_t Engine::nextNotes(Channel& c, uint8_t* notes)
{
    if (c.active.mode == NoteMode::seq)
        return nextSeqNotes(c, notes);
    return nextGeneratedNotes(c, notes);
}

namespace
{
// A chord turned over: +n moves its lowest tone up an octave n times, -n
// its highest down.
void invertChord(uint8_t* notes, uint8_t count, int inversion)
{
    for (int k = inversion > 0 ? inversion : -inversion; k > 0; k--)
    {
        uint8_t at = 0;
        for (uint8_t i = 1; i < count; i++)
            if (inversion > 0 ? notes[i] < notes[at] : notes[i] > notes[at])
                at = i;
        const int moved = notes[at] + (inversion > 0 ? 12 : -12);
        if (moved < 0 || moved > 127)
            return;
        notes[at] = static_cast<uint8_t>(moved);
    }
}
} // namespace

void Engine::triggerStep(Channel& c)
{
    // Grace notes still playing (a step shorter than them): the notes they
    // lead to come in now, before this step's.
    if (c.graceCount > 0 || c.strikePending)
        endGraces(c, true);

    const Rhythm& r = c.active;
    const Shift& sh = c.expr.shift;

    // A pulses lane picks this cycle's pulses on its first step.
    {
        const int pk = static_cast<int>(LaneKind::pulses);
        const Lane& pl = c.expr.lanes[pk];
        if (!pl.on)
        {
            c.cyclePulses = -1;
            c.lanePlayed[pk] = -1;
        }
        else if (c.step == 0)
        {
            c.laneIndex[pk] = static_cast<uint8_t>(c.laneCounter[pk] % pl.length);
            c.laneCounter[pk]++;
            c.cyclePulses = pl.step[c.laneIndex[pk]];
            c.lanePlayed[pk] = static_cast<int8_t>(c.laneIndex[pk]);
        }
    }
    Rhythm cycle = r;
    if (c.cyclePulses >= 0)
        cycle.pulses = c.cyclePulses < r.steps ? static_cast<uint8_t>(c.cyclePulses) : r.steps;
    const uint8_t self = static_cast<uint8_t>(1u << (&c - channels));
    int boost = pulseBoost > 0 && (boostMask & self) ? pulseBoost : 0;
    if (heatDir > 0 && (heatMask & self))
    {
        // Heat: up to six more as it builds.
        const int hot = (6 * getHeatLevel() + 500) / 1000;
        boost = hot > boost ? hot : boost;
    }
    if (boost > 0)
    {
        // The Perform page's Pulses: more of them (only so many as steps).
        const int more = cycle.pulses + boost;
        cycle.pulses = more > r.steps ? r.steps : static_cast<uint8_t>(more);
    }
    // A pulse the avoided channel also starts is a rest here.
    const bool pulse = stepIsPulse(cycle, c.step) && !c.avoidHit;
    const uint8_t ghosts = c.expr.ghostPulses < cycle.steps ? c.expr.ghostPulses : cycle.steps;
    const bool ghost = !pulse && ghosts > 0 && !c.avoidHit &&
                       isPulse(cycle.steps, ghosts, static_cast<uint8_t>((cycle.rotation + 1) % cycle.steps), c.step);

    // Which Shift step applies: per step it moves on every step, played or
    // not; per pulse only on pulses (muted or skipped ones too, like notes);
    // per cycle on the rhythm's first step, and holds for the whole cycle.
    int8_t shiftAmount = 0;

    // The other lanes move the same way, each on its own; a division lane
    // picks the step length for the cycle on its first step.
    int8_t laneValue[kLaneKinds];
    for (int8_t& v : laneValue)
        v = kLaneNone;
    for (int k = 0; k < kLaneKinds; k++)
    {
        if (k == static_cast<int>(LaneKind::pulses))
            continue; // above
        const Lane& l = c.expr.lanes[k];
        if (!l.on)
        {
            c.lanePlayed[k] = -1;
            continue;
        }
        const bool perCycle = l.advance == ShiftAdvance::perCycle || k == static_cast<int>(LaneKind::division);
        const bool advance = (perCycle && c.step == 0) || (!perCycle && (l.advance == ShiftAdvance::perStep || pulse));
        if (advance)
        {
            c.laneIndex[k] = static_cast<uint8_t>(c.laneCounter[k] % l.length);
            c.laneCounter[k]++;
        }
        const uint8_t index = static_cast<uint8_t>(c.laneIndex[k] % l.length);
        if (k == static_cast<int>(LaneKind::division))
        {
            if (advance)
            {
                laneValue[k] = l.step[index];
                c.lanePlayed[k] = static_cast<int8_t>(index);
            }
        }
        else if (pulse && (advance || perCycle))
        {
            laneValue[k] = l.step[index];
            c.lanePlayed[k] = static_cast<int8_t>(index);
        }
    }
    {
        const Lane& dl = c.expr.lanes[static_cast<int>(LaneKind::division)];
        if (!dl.on)
            c.stepDivision = r.division;
        else if (c.step == 0)
            c.stepDivision = laneValue[static_cast<int>(LaneKind::division)] >= 0
                               ? static_cast<Division>(laneValue[static_cast<int>(LaneKind::division)])
                               : r.division;
    }

    if (sh.on)
    {
        const bool advance = sh.advance == ShiftAdvance::perStep || (sh.advance == ShiftAdvance::perPulse && pulse) ||
                             (sh.advance == ShiftAdvance::perCycle && c.step == 0);
        if (advance)
        {
            c.shiftIndex = static_cast<uint8_t>(c.shiftCounter % sh.length);
            c.shiftCounter++;
        }
        if (pulse && (advance || sh.advance == ShiftAdvance::perCycle))
        {
            const uint8_t index = static_cast<uint8_t>(c.shiftIndex % sh.length);
            shiftAmount = sh.step[index];
            c.shiftPlayed = static_cast<int8_t>(index);
        }
    }
    if (!pulse)
    {
        if (ghost)
            playGhost(c);
        return;
    }
    // Phrasing: a rest bar breathes (the line waits, then picks up).
    if (c.expr.phrase > 0)
    {
        const uint32_t bar = (playTime - c.microStepInStep) / kMicroStepsPerBar;
        const uint8_t play = phrasePlayBars(c.expr.phrase);
        if (bar % (play + phraseRestBars(c.expr.phrase)) >= play)
            return;
    }

    // This step's mode, order and chord from the lanes, for this note only:
    // the channel's own settings come back when the step is done.
    struct LaneOverride
    {
        Channel& c;
        NoteMode mode;
        NoteDirection direction;
        ChordType chord;
        uint8_t instrument;
        uint8_t octave;
        uint8_t chordChance;
        explicit LaneOverride(Channel& ch)
          : c(ch), mode(ch.active.mode), direction(ch.active.direction), chord(ch.expr.chord),
            instrument(ch.expr.instrument), octave(ch.expr.octave), chordChance(ch.expr.chordChance)
        {
        }
        ~LaneOverride()
        {
            c.active.mode = mode;
            c.active.direction = direction;
            c.expr.chord = chord;
            c.expr.instrument = instrument;
            c.expr.octave = octave;
            c.expr.chordChance = chordChance;
        }
    } restore(c);
    if (laneValue[static_cast<int>(LaneKind::mode)] >= 0)
        c.active.mode = static_cast<NoteMode>(laneValue[static_cast<int>(LaneKind::mode)]);
    if (laneValue[static_cast<int>(LaneKind::order)] >= 0)
        c.active.direction = static_cast<NoteDirection>(laneValue[static_cast<int>(LaneKind::order)]);
    if (laneValue[static_cast<int>(LaneKind::chord)] >= 0)
        c.expr.chord = static_cast<ChordType>(laneValue[static_cast<int>(LaneKind::chord)]);
    if (laneValue[static_cast<int>(LaneKind::sample)] >= 0)
        c.expr.instrument = static_cast<uint8_t>(laneValue[static_cast<int>(LaneKind::sample)]);
    // The Perform page's chord, every time (restored after, as above).
    // A channel keeping its own key keeps its own notes too: the Perform
    // page's chord and mode don't reach it.
    const bool ownKey = (restore.mode == NoteMode::seq ? c.expr.seqKeyMode : c.expr.keyMode) == KeyMode::own;
    const int8_t chordForced = (chordMask & self) && !ownKey ? chordOverride : static_cast<int8_t>(-1);
    if (chordForced >= 0)
    {
        c.expr.chord = static_cast<ChordType>(chordForced);
        c.expr.chordChance = 100;
    }
    // The Perform page's mode, over everything (restored after, as above).
    const int8_t forced = (modeMask & self) && !ownKey ? modeOverride : static_cast<int8_t>(-1);
    if (forced >= 0)
    {
        if (c.overrideSeen != forced && c.lastCount > 0)
        {
            c.seedNote = c.lastNotes[0];
            // A SEQ channel plays it in the octave it was in (its own
            // octave setting is for the generated modes it doesn't use).
            const int root = keyFor(c.expr, globalActive).root;
            int oct = (c.lastNotes[0] - c.expr.transpose - root) / 12;
            c.overrideOctave = static_cast<int8_t>(oct < 0 ? 0 : (oct > 8 ? 8 : oct));
        }
        c.overrideSeen = forced;
        if (restore.mode == NoteMode::seq && c.overrideOctave >= 0)
            c.expr.octave = static_cast<uint8_t>(c.overrideOctave);
        c.active.mode = static_cast<NoteMode>(forced);
    }
    else
    {
        c.overrideSeen = -1;
        c.overrideOctave = -1;
    }

    // The note sequence advances on every pulse, even muted or skipped ones,
    // so muting a channel doesn't shift where its melody lands.
    uint8_t notes[kMaxVoices];
    uint8_t count = nextNotes(c, notes);
    if (voicedFor(c))
        voiceNotes(c, notes, count);
    if (count == 1 && c.active.mode != NoteMode::walkBass)
        applyLanguage(c, notes, count);
    if (chordForced >= 0 && chordInversion != 0 && count > 1)
        invertChord(notes, count, chordInversion);
    {
        const int8_t over = chordSpreadOverride;
        // The Perform page's spread: over the chords forced, and (the Pocket's
        // Spread key) over every chord in the chord mask.
        const bool spreadForced = over >= 0 && (chordForced >= 0 || ((chordMask & self) && !ownKey));
        const uint8_t spread = spreadForced ? static_cast<uint8_t>(over) : c.expr.chordSpread;
        if (spread > 0 && count > 1)
            spreadChord(notes, count, spread);
    }
    // Voice leading: from the last chord this channel voiced (single notes
    // in between don't count, so it leads on from there).
    if (count > 1)
    {
        if (c.expr.voiceLead && c.leadCount > 1)
            voiceLeadChord(c.leadNotes, c.leadCount, notes, count);
        for (uint8_t i = 0; i < count; i++)
            c.leadNotes[i] = notes[i];
        c.leadCount = count;
    }

    if (!c.expr.enabled || c.expr.muted || !outputEnabled)
        return;

    // Modulators add to velocity, gate, chance and pitch (their values are
    // worked out once per micro-step in updateMods).
    int velocity = c.expr.velocity;
    bool legato = c.expr.gate >= kGateLegato;
    int gatePercent = legato ? 100 : gatePercentOf(c.expr.gate);
    int chance = c.expr.probability;
    int pitch = 0;
    // Heat: louder and shorter (legato too) as it builds; Cool: softer,
    // longer (to a full step) and sparser.
    if (heatDir != 0 && (heatMask & (1u << (&c - channels))))
    {
        const int h = getHeatLevel(); // 0..1000
        if (heatDir > 0)
        {
            velocity += (127 - velocity) * h / 1000;
            legato = false;
            gatePercent = gatePercent * (1000 - 6 * h / 10) / 1000;
        }
        else
        {
            velocity = velocity * (1000 - 45 * h / 100) / 1000;
            if (!legato && gatePercent < 100)
                gatePercent += (100 - gatePercent) * h / 1000;
            chance = chance * (1000 - 55 * h / 100) / 1000;
        }
    }
    for (int k = 0; k < kModsPerChannel; k++)
    {
        const int v = c.modState[k].value;    // -1000..1000
        const int a = c.modEffectiveAmount[k]; // percent
        switch (c.expr.mod[k].dest)
        {
            case ModDest::velocity: velocity += a * 127 * v / 100000; break;
            case ModDest::gate: gatePercent += a * v / 1000; break;
            case ModDest::chance: chance += a * v / 1000; break;
            case ModDest::pitch:
            {
                int semis = a * 24 * v;
                pitch += (semis + (semis >= 0 ? 50000 : -50000)) / 100000;
                break;
            }
            default: break;
        }
    }
    velocity = clampValue<int>(velocity, 1, 127);
    gatePercent = clampValue<int>(gatePercent, 1, 800);
    chance = clampValue<int>(chance, 0, 100);
    if (shiftAmount != 0 && !(progressing && progMutesLanes))
        for (uint8_t i = 0; i < count; i++)
            notes[i] = static_cast<uint8_t>(clampValue<int>(shiftNote(c, notes[i], shiftAmount), 0, 127));
    if (pitch != 0)
        for (uint8_t i = 0; i < count; i++)
            notes[i] = static_cast<uint8_t>(clampValue<int>(notes[i] + pitch, 0, 127));
    {
        int moved = laneTransposeSemitones(laneValue[static_cast<int>(LaneKind::transpose)]);
        if (moved != 0 && progressing && progMutesLanes)
            moved = 0;
        if (transposeOverride != 0 && (transposeMask & self))
            moved += transposeOverride;
        if (moved != 0)
            for (uint8_t i = 0; i < count; i++)
            {
                int n = notes[i] + moved;
                while (n > 127)
                    n -= 12;
                while (n < 0)
                    n += 12;
                notes[i] = static_cast<uint8_t>(n);
            }
    }

    if (chance < 100)
    {
        uint8_t roll = out.randomPercent ? out.randomPercent() : 0;
        if (roll >= chance)
            return;
    }

    uint16_t stepLen = stepLength(c);
    uint32_t gateLong = (static_cast<uint32_t>(stepLen) * gatePercent) / 100;
    uint16_t gate = legato ? kGateHold : static_cast<uint16_t>(gateLong < kGateHold ? gateLong : kGateHold - 1);
    if (gate < 1)
        gate = 1;

    Channel::Strike strike;
    for (uint8_t i = 0; i < count; i++)
        strike.notes[i] = notes[i];
    strike.count = count;
    strike.velocity = static_cast<uint8_t>(velocity);
    strike.gate = gate;
    strike.legato = legato;
    strike.instrument = c.expr.instrument;

    // A Grace lane's step: its notes first, the pulse's after them.
    const int8_t grace = laneValue[static_cast<int>(LaneKind::grace)];
    if (grace >= 0 && count > 0 && !(progressing && progMutesLanes))
        startGraces(c, static_cast<Grace>(grace), strike);
    else
        strikeNotes(c, strike);
}

// A pulse's notes, struck (now, or after its grace notes).
void Engine::strikeNotes(Channel& c, Channel::Strike s)
{
    uint8_t* notes = s.notes;
    uint8_t count = s.count;
    const int velocity = s.velocity;
    const bool legato = s.legato;
    const uint16_t gate = s.gate;

    // Legato: the notes still sounding end after the new ones start (MIDI;
    // a sampler track has one voice, so it's simply re-struck).
    uint8_t held[kMaxVoices];
    uint8_t heldCount = 0;
    uint8_t heldChannel = c.openMidiChannel;
    if (legato && !c.openSampler && c.expr.output != ChannelOutput::sampler)
    {
        // A note struck again is released first (two note-ons in a row
        // would leave one hanging); the others overlap the new ones.
        for (uint8_t i = 0; i < c.openCount; i++)
        {
            bool again = false;
            for (uint8_t k = 0; k < count; k++)
                again |= notes[k] == c.openNotes[i];
            if (again)
            {
                if (out.noteOff)
                    out.noteOff(c.openNotes[i], heldChannel);
            }
            else
                held[heldCount++] = c.openNotes[i];
        }
        c.openCount = 0;
        c.gateRemaining = 0;
    }
    else
        closeNote(c);

    c.openMidiChannel = c.expr.midiChannel;
    c.openSampler = c.expr.output == ChannelOutput::sampler;
    if (c.openSampler)
    {
        // One voice a track: the chord's first note.
        if (count > 0)
        {
            if (out.sampleOn)
                out.sampleOn(static_cast<uint8_t>(&c - channels), s.instrument, notes[0],
                             static_cast<uint8_t>(velocity));
            c.noteMs = out.millis ? out.millis() : 0;
            c.openNotes[c.openCount++] = notes[0];
            c.lastNotes[0] = notes[0];
            c.lastCount = 1;
            c.notesPlayed++;
        }
        count = 0;
    }
    for (uint8_t i = 0; i < count; i++)
    {
        // The same note twice in a chord would cut itself off.
        bool repeat = false;
        for (uint8_t j = 0; j < c.openCount; j++)
            repeat |= c.openNotes[j] == notes[i];
        if (repeat)
            continue;
        if (out.noteOn)
            out.noteOn(notes[i], static_cast<uint8_t>(velocity), c.expr.midiChannel);
        c.openVelocity = static_cast<uint8_t>(velocity);
        c.openNotes[c.openCount++] = notes[i];
        if (i == 0)
        {
            c.lastCount = 0;
            c.notesPlayed++;
            c.noteMs = out.millis ? out.millis() : 0;
        }
        c.lastNotes[c.lastCount++] = notes[i];

        if (captureBuffer != nullptr && captureCapacity > 0)
        {
            NoteEvent& e = captureBuffer[captureCount % captureCapacity];
            e.time = playTime;
            e.gate = gate;
            e.channel = static_cast<uint8_t>(&c - channels);
            e.note = notes[i];
            e.velocity = static_cast<uint8_t>(velocity);
            e.midiChannel = c.expr.midiChannel;
            captureCount = captureCount + 1;
        }
    }
    // The legato notes the new ones didn't strike again end now.
    for (uint8_t i = 0; i < heldCount; i++)
    {
        bool again = false;
        for (uint8_t j = 0; j < c.openCount; j++)
            again |= c.openNotes[j] == held[i];
        if (!again && out.noteOff)
            out.noteOff(held[i], heldChannel);
    }
    c.gateRemaining = gate;
}

// Grace notes: each its own short note, the pulse's notes waiting until
// they're done.
void Engine::startGraces(Channel& c, Grace g, const Channel::Strike& s)
{
    int8_t steps[kMaxGraceNotes];
    const uint8_t n = graceSteps(g, steps);
    if (n == 0)
    {
        strikeNotes(c, s);
        return;
    }
    // From the top note (a chord's melody); a sample track's only note.
    const bool sampler = c.expr.output == ChannelOutput::sampler;
    uint8_t top = s.notes[0];
    if (!sampler)
        for (uint8_t i = 1; i < s.count; i++)
            top = s.notes[i] > top ? s.notes[i] : top;
    for (uint8_t i = 0; i < n; i++)
    {
        const int note = stepNote(c, top, steps[i], g != Grace::lead);
        c.graceNotes[i] = static_cast<uint8_t>(clampValue<int>(note, 0, 127));
    }
    // At most half the step, so the note still lands in it.
    const uint16_t room = stepLength(c) / 2 / n;
    c.graceLength = static_cast<uint8_t>(room < kGraceMicroSteps ? (room > 0 ? room : 1) : kGraceMicroSteps);
    c.graceVelocity = static_cast<uint8_t>(s.velocity * 3 / 4 > 0 ? s.velocity * 3 / 4 : 1);
    c.graceCount = n;
    c.graceAt = 0;
    c.graceSampler = sampler;
    c.graceMidiChannel = c.expr.midiChannel;
    c.strike = s;
    c.strikePending = true;

    // The notes before end as the graces start (legato ones hold on until
    // the pulse's notes come).
    if (!s.legato)
        closeNote(c);
    c.graceLeft = c.graceLength;
    c.graceSounding = false;
    const uint8_t note = c.graceNotes[0];
    if (sampler)
    {
        if (out.sampleOn)
            out.sampleOn(static_cast<uint8_t>(&c - channels), s.instrument, note, c.graceVelocity);
        c.graceSounding = true;
    }
    else
    {
        bool open = false; // a legato note still sounding: not struck twice
        for (uint8_t j = 0; j < c.openCount; j++)
            open |= c.openNotes[j] == note;
        if (!open)
        {
            if (out.noteOn)
                out.noteOn(note, c.graceVelocity, c.graceMidiChannel);
            c.graceSounding = true;
        }
    }
}

void Engine::tickGraces(Channel& c)
{
    if (c.graceCount == 0)
        return;
    if (c.graceLeft > 1)
    {
        c.graceLeft--;
        return;
    }
    // This one's done: the next, or the pulse's notes.
    if (c.graceSounding && !c.graceSampler && out.noteOff)
        out.noteOff(c.graceNotes[c.graceAt], c.graceMidiChannel);
    c.graceSounding = c.graceSounding && c.graceSampler; // a sample plays on until cut
    c.graceAt++;
    if (c.graceAt >= c.graceCount)
    {
        endGraces(c, true);
        return;
    }
    c.graceLeft = c.graceLength;
    const uint8_t note = c.graceNotes[c.graceAt];
    if (c.graceSampler)
    {
        if (out.sampleOn)
            out.sampleOn(static_cast<uint8_t>(&c - channels), c.strike.instrument, note, c.graceVelocity);
        c.graceSounding = true;
        return;
    }
    bool open = false;
    for (uint8_t j = 0; j < c.openCount; j++)
        open |= c.openNotes[j] == note;
    if (!open)
    {
        if (out.noteOn)
            out.noteOn(note, c.graceVelocity, c.graceMidiChannel);
        c.graceSounding = true;
    }
}

void Engine::endGraces(Channel& c, bool strike)
{
    if (c.graceSounding)
    {
        if (!c.graceSampler)
        {
            if (out.noteOff)
                out.noteOff(c.graceNotes[c.graceAt < c.graceCount ? c.graceAt : c.graceCount - 1],
                            c.graceMidiChannel);
        }
        else if (!strike && out.sampleOff)
            out.sampleOff(static_cast<uint8_t>(&c - channels));
    }
    c.graceSounding = false;
    c.graceCount = 0;
    const bool pending = c.strikePending;
    c.strikePending = false;
    if (strike && pending)
        strikeNotes(c, c.strike);
}

//------------------------------------------------------------------------------
// Modulators

uint8_t Engine::modRotationAt(const Mod& m, uint32_t t) const
{
    uint32_t rot = m.rotation;
    if (m.autoRotate > 0)
        rot += t / (static_cast<uint32_t>(m.autoRotate) * kMicroStepsPerBar);
    return static_cast<uint8_t>(rot % m.steps);
}

int Engine::randomLevel()
{
    return out.randomBelow ? (static_cast<int>(out.randomBelow(201)) - 100) * 10 : 0;
}

namespace
{
uint32_t phaseOffset(const Mod& m)
{
    return static_cast<uint32_t>((static_cast<uint64_t>(m.phase) << 32) / 100);
}
} // namespace

void Engine::resetMods(Channel& c)
{
    for (int k = 0; k < kModsPerChannel; k++)
    {
        auto& st = c.modState[k];
        st = Channel::ModState();
        st.phase = phaseOffset(c.expr.mod[k]);
        st.to = static_cast<int16_t>(randomLevel());
        st.from = st.to;
        c.lastCc[k] = -1;
        c.modEffectiveAmount[k] = c.expr.mod[k].amount;
    }
}

// How far a modulator's delay and fade have let it in since the channel's
// last new note: 0 .. 1000.
int Engine::onsetLevel(const Channel& c, int k) const
{
    const Mod& m = c.expr.mod[k];
    if ((m.delay == 0 && m.fade == 0) || !out.millis)
        return 1000;
    const uint32_t since = out.millis() - c.noteMs;
    const uint32_t delay = modTimeMs(m.delay), fade = modTimeMs(m.fade);
    if (since < delay)
        return 0;
    if (fade == 0 || since - delay >= fade)
        return 1000;
    return static_cast<int>((since - delay) * 1000 / fade);
}

// Once per micro-step: moves every modulator on, works out its value, and
// sends CCs.
void Engine::updateMods(Channel& c)
{
    // Modulators aimed at other modulators, from their last values: a
    // depth from 0 to twice the amount set, a speed from half to double.
    int depth[kModsPerChannel];
    int speed[kModsPerChannel];
    for (int k = 0; k < kModsPerChannel; k++)
    {
        depth[k] = 1000;
        speed[k] = 1000;
    }
    for (int k = 0; k < kModsPerChannel; k++)
    {
        const Mod& m = c.expr.mod[k];
        if ((m.dest != ModDest::modAmount && m.dest != ModDest::modRate) || m.target == k)
            continue;
        const int amount = m.amount * c.modState[k].value / 100; // -1000..1000
        if (m.dest == ModDest::modAmount)
            depth[m.target] += amount;
        else
            speed[m.target] = amount >= 0 ? speed[m.target] * (1000 + amount) / 1000
                                          : speed[m.target] * (1000 + amount / 2) / 1000;
    }

    for (int k = 0; k < kModsPerChannel; k++)
    {
        const Mod& m = c.expr.mod[k];
        auto& st = c.modState[k];
        c.modEffectiveAmount[k] =
          static_cast<int16_t>(m.amount * clampValue<int>(depth[k], 0, 2000) / 1000);
        if (m.dest == ModDest::off)
        {
            st.value = 0;
            continue;
        }

        if (isEuclidShape(m.shape))
        {
            const uint32_t stepLen = divisionToMicroSteps(m.division);
            const uint32_t step = playTime / stepLen;
            const uint32_t into = playTime % stepLen;
            const uint8_t rot = modRotationAt(m, playTime);
            const uint8_t index = static_cast<uint8_t>(step % m.steps);
            const bool pulse = isPulse(m.steps, m.pulses, rot, index);

            if (m.shape == ModShape::euclidAccent)
            {
                st.value = pulse ? 1000 : 0;
            }
            else if (m.shape == ModShape::euclidRandom)
            {
                if (step != st.lastStep && pulse)
                    st.value = static_cast<int16_t>(out.randomBelow ? out.randomBelow(101) * 10 : 0);
            }
            else
            {
                // The latest pulse within the decay, counting back.
                const uint32_t decay = static_cast<uint32_t>(m.length) * stepLen;
                st.value = 0;
                for (uint32_t back = 0; back < m.length && back <= step; back++)
                {
                    uint8_t i = static_cast<uint8_t>((step - back) % m.steps);
                    if (isPulse(m.steps, m.pulses, rot, i))
                    {
                        uint32_t since = back * stepLen + into;
                        st.value = static_cast<int16_t>(1000 * (decay - since) / decay);
                        break;
                    }
                }
            }
            st.lastStep = step;
            continue;
        }

        // Smooth shapes: one cycle per `rate`. At normal speed the position
        // comes straight from the bar grid, so it never drifts; when another
        // modulator changes the speed it's moved on step by step instead.
        const uint32_t period = modRateToMicroSteps(m.rate);
        uint32_t cycle;
        if (isFreeRate(m.rate))
        {
            // Free running: moved on by the time since last, whatever the
            // tempo (a long gap, as after a pause, counts as none).
            const uint32_t now = out.millis ? out.millis() : 0;
            uint32_t dt = st.timed ? now - st.lastMs : 0;
            if (dt > 100)
                dt = 0;
            st.lastMs = now;
            st.timed = true;
            const uint64_t perMs = (static_cast<uint64_t>(1) << 32) * modRateCentiHz(m.rate) / 100000;
            const uint64_t advance = perMs * dt * static_cast<uint64_t>(speed[k]) / 1000;
            const uint64_t total = static_cast<uint64_t>(st.phase) + advance;
            st.phase = static_cast<uint32_t>(total);
            cycle = st.cycle + static_cast<uint32_t>(total >> 32);
        }
        else if (speed[k] == 1000)
        {
            uint64_t pos = static_cast<uint64_t>(playTime % period) << 32;
            st.phase = phaseOffset(m) + static_cast<uint32_t>(pos / period);
            cycle = playTime / period;
            // The offset can push the position past the end of a cycle.
            if (st.phase < phaseOffset(m))
                cycle++;
        }
        else
        {
            const uint32_t step =
              static_cast<uint32_t>(((static_cast<uint64_t>(1) << 32) / period) * speed[k] / 1000);
            const uint32_t before = st.phase;
            st.phase += step;
            cycle = st.cycle + (st.phase < before ? 1 : 0);
        }

        if (cycle != st.cycle)
        {
            st.cycle = cycle;
            st.from = st.to;
            if (m.shape == ModShape::drift)
            {
                int next = st.to + (out.randomBelow ? (static_cast<int>(out.randomBelow(81)) - 40) * 10 : 0);
                st.to = static_cast<int16_t>(clampValue<int>(next, -1000, 1000));
            }
            else
            {
                st.to = static_cast<int16_t>(randomLevel());
            }
        }

        const float f = static_cast<float>(st.phase) / 4294967296.0f; // 0..1
        float v = 0.0f;
        switch (m.shape)
        {
            case ModShape::sine: v = sinf(6.2831853f * f); break;
            case ModShape::triangle: v = f < 0.25f ? 4.0f * f : (f < 0.75f ? 2.0f - 4.0f * f : 4.0f * f - 4.0f); break;
            case ModShape::sawUp: v = 2.0f * f - 1.0f; break;
            case ModShape::sawDown: v = 1.0f - 2.0f * f; break;
            case ModShape::square: v = f < 0.5f ? 1.0f : -1.0f; break;
            case ModShape::randomSteps: v = st.to / 1000.0f; break;
            case ModShape::smoothRandom:
            case ModShape::drift:
            {
                float glide = 0.5f - 0.5f * cosf(3.14159265f * f);
                v = (st.from + (st.to - st.from) * glide) / 1000.0f;
                break;
            }
            default: break;
        }
        st.value = static_cast<int16_t>(v * 1000.0f);
    }

    // Fine pitch: the modulators on it add up to one pitch bend (100% =
    // the synth's whole bend range), sent when it changes, at most every
    // 4 micro-steps; back to the middle when muted or none are left.
    if (playTime % 4 == 0 && c.expr.output == ChannelOutput::midi)
    {
        int sum = 0;
        for (int k = 0; k < kModsPerChannel; k++)
            if (c.expr.mod[k].dest == ModDest::finePitch)
                sum += c.modEffectiveAmount[k] * c.modState[k].value / 100 * onsetLevel(c, k) / 1000;
        if (!c.expr.enabled || c.expr.muted || !outputEnabled)
            sum = 0;
        const int bend = clampValue<int>(sum, -1000, 1000) * 8191 / 1000;
        if (bend != c.lastBend)
        {
            c.lastBend = static_cast<int16_t>(bend);
            if (out.pitchBend)
                out.pitchBend(static_cast<int16_t>(bend), c.expr.midiChannel);
        }
    }

    // CCs: modulators on the same CC number add up. Smooth shapes swing
    // around the middle (64), Euclidean ones push up from 0 (or down from
    // 127 with a negative amount). Sent only when the value changes, at most
    // every half 1/16 step so they don't crowd the MIDI port.
    if (playTime % 24 != 0 || !c.expr.enabled || c.expr.muted || !outputEnabled)
        return;
    for (int k = 0; k < kModsPerChannel; k++)
    {
        const Mod& m = c.expr.mod[k];
        if (m.dest != ModDest::cc)
            continue;
        bool first = true;
        for (int j = 0; j < k; j++)
            if (c.expr.mod[j].dest == ModDest::cc && c.expr.mod[j].cc == m.cc)
                first = false;
        if (!first)
            continue;

        bool anySmooth = false;
        int sum = 0;
        for (int j = k; j < kModsPerChannel; j++)
        {
            const Mod& o = c.expr.mod[j];
            if (o.dest != ModDest::cc || o.cc != m.cc)
                continue;
            const int a = c.modEffectiveAmount[j] * onsetLevel(c, j) / 1000;
            const int v = c.modState[j].value;
            if (isEuclidShape(o.shape))
                sum += a * 127 * v / 100000;
            else
            {
                anySmooth = true;
                sum += a * 63 * v / 100000;
            }
        }
        const int base = anySmooth ? 64 : (c.modEffectiveAmount[k] < 0 ? 127 : 0);
        const int value = clampValue<int>(base + sum, 0, 127);
        if (value != c.lastCc[k])
        {
            c.lastCc[k] = static_cast<int16_t>(value);
            if (out.controlChange && c.expr.output == ChannelOutput::midi)
                out.controlChange(m.cc, static_cast<uint8_t>(value), c.expr.midiChannel);
        }
    }
}

int16_t Engine::getModOutput(int ch, int k) const
{
    if (!validChannel(ch) || k < 0 || k >= kModsPerChannel)
        return 0;
    const Channel& c = channels[ch];
    const int a = c.modEffectiveAmount[k] * onsetLevel(c, k) / 1000;
    return static_cast<int16_t>(clampValue<int>(a * c.modState[k].value / 100, -1000, 1000));
}

const Mod& Engine::getLiveMod(int ch, int k) const
{
    static const Mod none;
    if (!validChannel(ch) || k < 0 || k >= kModsPerChannel)
        return none;
    return channels[ch].expr.mod[k];
}

int16_t Engine::getModValue(int ch, int k) const
{
    if (!validChannel(ch) || k < 0 || k >= kModsPerChannel)
        return 0;
    return channels[ch].modState[k].value;
}

uint8_t Engine::getModStep(int ch, int k) const
{
    if (!validChannel(ch) || k < 0 || k >= kModsPerChannel)
        return 0;
    const Mod& m = channels[ch].stagedExpr.mod[k];
    return static_cast<uint8_t>((playTime / divisionToMicroSteps(m.division)) % m.steps);
}

uint8_t Engine::getModRotation(int ch, int k) const
{
    if (!validChannel(ch) || k < 0 || k >= kModsPerChannel)
        return 0;
    return modRotationAt(channels[ch].stagedExpr.mod[k], playTime);
}

// A note moved by a Shift step: semitones, or scale steps in the key the
// channel plays in.
int Engine::shiftNote(const Channel& c, int note, int8_t amount) const
{
    return stepNote(c, note, amount, c.expr.shift.units == ShiftUnits::scaleSteps);
}

// A note moved by semitones, or by steps of the channel's scale.
int Engine::stepNote(const Channel& c, int note, int8_t amount, bool scaleSteps) const
{
    if (!scaleSteps)
        return note + amount;

    const Key key = c.active.mode == NoteMode::seq ? seqKeyFor(c.expr, c.active, globalActive)
                                                   : keyFor(c.expr, globalActive);
    const int dir = amount > 0 ? 1 : -1;
    for (int n = amount > 0 ? amount : -amount; n > 0; n--)
    {
        do
            note += dir;
        while (note > 0 && note < 127 && !noteInScale(note, key));
    }
    return note;
}

int8_t Engine::getShiftStep(int ch) const
{
    return validChannel(ch) ? channels[ch].shiftPlayed : -1;
}

uint8_t Engine::getLastNotes(int ch, uint8_t* notes) const
{
    if (!validChannel(ch))
        return 0;
    const Channel& c = channels[ch];
    for (uint8_t i = 0; i < c.lastCount; i++)
        notes[i] = c.lastNotes[i];
    return c.lastCount;
}

int8_t Engine::getShiftAmount(int ch) const
{
    if (!validChannel(ch) || !running)
        return 0;
    const Channel& c = channels[ch];
    if (!c.expr.shift.on || c.shiftPlayed < 0 || c.shiftPlayed >= kShiftSteps)
        return 0;
    return c.expr.shift.step[c.shiftPlayed];
}

uint8_t Engine::shiftedNote(int ch, uint8_t note) const
{
    const int8_t amount = getShiftAmount(ch);
    if (amount == 0)
        return note;
    return static_cast<uint8_t>(clampValue<int>(shiftNote(channels[ch], note, amount), 0, 127));
}

uint32_t Engine::getNoteCount(int ch) const
{
    return validChannel(ch) ? channels[ch].notesPlayed : 0;
}

uint8_t Engine::getNotePool(int ch, uint8_t* notes, uint8_t max) const
{
    if (!validChannel(ch))
        return 0;
    const Channel& c = channels[ch];
    const Rhythm& r = c.active;
    const Expression& x = c.expr;
    if (r.mode == NoteMode::seq)
        return 0;
    const Key key = keyFor(x, globalActive);
    uint8_t intervals[12];
    const uint8_t len = scaleIntervals(key, intervals);
    auto noteFor = [&](int degree) {
        int note = 12 * x.octave + key.root + 12 * (degree / len) + intervals[degree % len] + x.transpose;
        return static_cast<uint8_t>(clampValue<int>(note, 0, 127));
    };
    uint8_t n = 0;
    if (r.mode == NoteMode::arpUp || r.mode == NoteMode::arpUpDown)
    {
        uint8_t steps[kMaxVoices];
        const ChordType t = x.chord == ChordType::single ? ChordType::triad : x.chord;
        const uint8_t per = chordSteps(t, steps);
        for (int i = 0; i < per * x.range && n < max; i++)
            notes[n++] = noteFor(steps[i % per] + len * (i / per));
    }
    else
    {
        for (int d = 0; d < len * x.range && n < max; d++)
            notes[n++] = noteFor(d);
    }
    return n;
}

int8_t Engine::getCyclePulses(int ch) const
{
    return validChannel(ch) && running ? channels[ch].cyclePulses : -1;
}

int8_t Engine::getLaneStep(int ch, LaneKind k) const
{
    return validChannel(ch) && k < LaneKind::count ? channels[ch].lanePlayed[static_cast<int>(k)] : -1;
}

// A channel's micro-step: its gate, its waiting changes, its modulators,
// its step.
void Engine::tickChannel(Channel& c, bool launchPoint)
{
    // Gates count down first, so a note that ends exactly where the next
    // one starts is released before the new note-on.
    if (c.openCount > 0)
    {
        if (c.gateRemaining > 0 && c.gateRemaining != kGateHold)
            c.gateRemaining--;
        if (c.gateRemaining == 0 || !c.expr.enabled || c.expr.muted)
            closeNote(c);
    }
    // Grace notes, then the notes they lead to.
    if (c.graceCount > 0 || c.strikePending)
    {
        if (!c.expr.enabled || c.expr.muted)
            endGraces(c, false);
        else
            tickGraces(c);
    }

    if (launchPoint && c.pendingDirty)
        applyPending(c);

    updateMods(c);

    // The step plays on its first micro-step, or later: swing (every second
    // step, up to half a step) and lay back.
    {
        const uint16_t len = stepLength(c);
        uint16_t at = static_cast<uint16_t>(c.expr.layBack);
        if (c.expr.swing && (c.step & 1))
            at = static_cast<uint16_t>(at + len * c.expr.swing / 14);
        if (at >= len)
            at = static_cast<uint16_t>(len - 1);
        if (c.microStepInStep == 0)
        {
            const int a = c.expr.avoid;
            c.avoidHit = a >= 1 && a <= kChannels && &channels[a - 1] != &c && ((pulsesStarting >> (a - 1)) & 1u);
        }
        if (c.microStepInStep == at)
            triggerStep(c);
    }

    c.microStepInStep++;
    if (c.microStepInStep >= stepLength(c))
    {
        c.microStepInStep = 0;
        c.step++;
        if (c.step >= c.active.steps)
            c.step = 0;
    }
}

//------------------------------------------------------------------------------
// Progressions

namespace
{
constexpr uint8_t kMin = 1, kMaj = 2, kDor = 3, kLyd = 4, kLoc = 6, kPhr = 7, kPhrDom = 8, kMix = 9, kMelMin = 10,
                  kHarmMin = 11, kDim = 24, kAlt = 25;
struct PresetDef
{
    const char* name;
    uint8_t count;
    uint8_t slots[kProgSlots][3]; // root, scale, beats
};
// Roots are semitones above the key's root when it starts: its I (or i).
const PresetDef kPresets[] = {
    // A long vamp on i and bVII.
    { "i-bVII vamp", 2, { { 0, kMin, 4 }, { 10, kMix, 4 } } },
    // Gospel plagal: I and IV, back and forth.
    { "Gospel I-IV", 2, { { 0, kMaj, 4 }, { 5, kMaj, 4 } } },
    // A modal vamp changing every half bar.
    { "Half-bar vamp", 2, { { 0, kDor, 2 }, { 5, kMix, 2 } } },
    // Down to the dominant: i bVII bVI V.
    { "Andalusian", 4, { { 0, kMin, 4 }, { 10, kMaj, 4 }, { 8, kLyd, 4 }, { 7, kPhrDom, 4 } } },
    // The line cliche: the minor chord's colour moving under the hands.
    { "Line cliche", 4, { { 0, kMin, 4 }, { 0, kHarmMin, 4 }, { 0, kMin, 4 }, { 0, kDor, 4 } } },
    { "ii-V-I", 3, { { 2, kDor, 2 }, { 7, kMix, 2 }, { 0, kMaj, 4 } } },
    { "vi-ii-V-I", 4, { { 9, kMin, 2 }, { 2, kDor, 2 }, { 7, kMix, 2 }, { 0, kMaj, 2 } } },
    // Round the circle of fifths in the key: a falling sequence.
    { "Diatonic 5ths",
      8,
      { { 0, kMaj, 2 },
        { 5, kLyd, 2 },
        { 11, kLoc, 2 },
        { 4, kPhr, 2 },
        { 9, kMin, 2 },
        { 2, kDor, 2 },
        { 7, kMix, 2 },
        { 0, kMaj, 2 } } },
    // A falling bass under I V vi iii IV I IV V.
    { "Falling bass",
      8,
      { { 0, kMaj, 2 },
        { 7, kMix, 2 },
        { 9, kMin, 2 },
        { 4, kPhr, 2 },
        { 5, kMaj, 2 },
        { 0, kMaj, 2 },
        { 5, kMaj, 2 },
        { 7, kMix, 2 } } },
    // Lifts: up a whole step, and round the minor thirds.
    { "Step lift", 2, { { 0, kMaj, 8 }, { 2, kMaj, 8 } } },
    { "Minor 3rds", 4, { { 0, kMaj, 4 }, { 3, kMaj, 4 }, { 6, kMaj, 4 }, { 9, kMaj, 4 } } },
    // Minor with its melodic colour, then the dominant.
    { "i-iv-V minor", 3, { { 0, kMelMin, 4 }, { 5, kDor, 2 }, { 7, kPhrDom, 2 } } },
    // Jazz. Dominants are Mixolydian (Altered on the way to a minor), minor
    // sevenths Dorian, a ii-V's half-diminished ii Locrian.
    { "Blues",
      9,
      { { 0, kMix, 4 },
        { 5, kMix, 4 },
        { 0, kMix, 8 },
        { 5, kMix, 8 },
        { 0, kMix, 8 },
        { 7, kMix, 4 },
        { 5, kMix, 4 },
        { 0, kMix, 4 },
        { 7, kMix, 4 } } },
    { "Jazz blues",
      15,
      { { 0, kMix, 4 },
        { 5, kMix, 4 },
        { 0, kMix, 4 },
        { 7, kDor, 2 },
        { 0, kMix, 2 },
        { 5, kMix, 4 },
        { 6, kDim, 4 },
        { 0, kMix, 4 },
        { 9, kAlt, 4 },
        { 2, kDor, 4 },
        { 7, kMix, 4 },
        { 0, kMix, 2 },
        { 9, kAlt, 2 },
        { 2, kDor, 2 },
        { 7, kMix, 2 } } },
    { "Minor blues", 6, { { 0, kDor, 16 }, { 5, kDor, 8 }, { 0, kDor, 8 }, { 8, kMix, 4 }, { 7, kAlt, 4 }, { 0, kDor, 8 } } },
    { "ii-V-i minor", 3, { { 2, kLoc, 2 }, { 7, kAlt, 2 }, { 0, kMelMin, 4 } } },
    { "Tritone ii-V", 3, { { 2, kDor, 2 }, { 1, kMix, 2 }, { 0, kMaj, 4 } } },
    // Rhythm changes: the A section, and the bridge's dominants round the
    // circle.
    { "Rhythm A",
      15,
      { { 0, kMaj, 2 },
        { 9, kMin, 2 },
        { 2, kDor, 2 },
        { 7, kMix, 2 },
        { 0, kMaj, 2 },
        { 9, kMin, 2 },
        { 2, kDor, 2 },
        { 7, kMix, 2 },
        { 0, kMaj, 2 },
        { 0, kMix, 2 },
        { 5, kMaj, 2 },
        { 5, kMelMin, 2 },
        { 0, kMaj, 2 },
        { 7, kMix, 2 },
        { 0, kMaj, 4 } } },
    { "Rhythm bridge", 4, { { 4, kMix, 8 }, { 9, kMix, 8 }, { 2, kMix, 8 }, { 7, kMix, 8 } } },
    // A 32-bar AABA song form: ii V I in each A, the bridge to IV and back.
    { "AABA form",
      13,
      { { 2, kDor, 8 },
        { 7, kMix, 8 },
        { 0, kMaj, 16 },
        { 2, kDor, 8 },
        { 7, kMix, 8 },
        { 0, kMaj, 16 },
        { 5, kLyd, 8 },
        { 5, kMelMin, 8 },
        { 4, kPhr, 8 },
        { 9, kMix, 8 },
        { 2, kDor, 8 },
        { 7, kMix, 8 },
        { 0, kMaj, 16 } } },
    // Round the fifths, as the standards do: ii V I IV, vii V of vi, vi.
    { "Fifths cycle",
      7,
      { { 2, kDor, 4 }, { 7, kMix, 4 }, { 0, kMaj, 4 }, { 5, kLyd, 4 }, { 11, kLoc, 4 }, { 4, kAlt, 4 }, { 9, kMin, 8 } } },
    // Coltrane's major-third cycle, each key through its dominant.
    { "Major 3rds cycle",
      7,
      { { 0, kMaj, 2 }, { 3, kMix, 2 }, { 8, kMaj, 2 }, { 11, kMix, 2 }, { 4, kMaj, 2 }, { 7, kMix, 2 }, { 0, kMaj, 4 } } },
    // A long Dorian vamp, up a half step and back (modal jazz).
    { "Modal vamp", 3, { { 0, kDor, 64 }, { 1, kDor, 32 }, { 0, kDor, 32 } } },
};
constexpr uint8_t kPresetCount = sizeof(kPresets) / sizeof(kPresets[0]);

// Key changes: played once, the last chord the new key (Progression::once).
// Long vamps (a bar or two a chord), modal colour (Dorian, Mixolydian,
// Lydian) more than plain major and minor, gospel plagal motion (I-IV,
// I-bVII-IV), and moves made through a shared pedal or scale rather than a
// dominant's push: a vamp's bVII becoming home, Lydian's #4 opening onto the
// fifth, a side-slip by a half step.
const PresetDef kKeyChanges[] = {
    // A minor Dorian vamp leaning on its bVII until the bVII is home (Koln).
    { "Koln to bVII", 4, { { 0, kDor, 8 }, { 10, kMix, 8 }, { 0, kDor, 4 }, { 10, kMix, 4 } } },
    // Gospel: rocking I and IV a while, the I turning dominant, then the IV
    // is home.
    { "Gospel to IV", 5, { { 0, kMaj, 8 }, { 5, kMaj, 8 }, { 0, kMaj, 4 }, { 0, kMix, 4 }, { 5, kMaj, 4 } } },
    // The Mixolydian rock of I, bVII and IV, settling on bVII.
    { "bVII home", 4, { { 0, kMaj, 8 }, { 10, kMaj, 8 }, { 5, kMaj, 4 }, { 10, kMaj, 4 } } },
    // The tonic brightened to Lydian (its #4 the fifth's leading note).
    { "Lydian to V", 4, { { 0, kMaj, 8 }, { 0, kLyd, 8 }, { 2, kMix, 4 }, { 7, kMaj, 4 } } },
    // Folk drift down to the relative minor, Dorian.
    { "Drift to vi", 4, { { 0, kMaj, 8 }, { 5, kMaj, 4 }, { 4, kPhr, 4 }, { 9, kDor, 4 } } },
    // Minor opening out to its relative major, in Lydian light.
    { "Minor to III", 4, { { 0, kDor, 8 }, { 8, kLyd, 4 }, { 10, kMix, 4 }, { 3, kLyd, 4 } } },
    // The vamp sliding up a half step through its new dominant.
    { "Half-step slip", 4, { { 0, kMaj, 8 }, { 0, kMix, 4 }, { 8, kMix, 4 }, { 1, kLyd, 4 } } },
    // Mixolydian darkening to minor through bVI and bVII.
    { "Darken", 4, { { 0, kMix, 8 }, { 8, kLyd, 4 }, { 10, kMix, 4 }, { 0, kMin, 4 } } },
    // Up a step: a suspended V, then the new key's own V.
    { "Up a step, sus", 4, { { 0, kMaj, 8 }, { 7, kMix, 4 }, { 9, kMix, 4 }, { 2, kMaj, 4 } } },
    // A common-tone lift up a major third.
    { "Up a 3rd", 3, { { 0, kMaj, 8 }, { 0, kLyd, 4 }, { 4, kMaj, 4 } } },
};
constexpr uint8_t kKeyChangeCount = sizeof(kKeyChanges) / sizeof(kKeyChanges[0]);

void buildProgression(Progression& p, const PresetDef& d)
{
    for (int k = 0; k < kProgNameLength - 1 && d.name[k] != 0; k++)
        p.name[k] = d.name[k];
    p.count = d.count;
    for (uint8_t k = 0; k < d.count; k++)
    {
        p.slot[k].root = d.slots[k][0];
        p.slot[k].scale = d.slots[k][1];
        p.slot[k].beats = d.slots[k][2];
    }
}
} // namespace

uint8_t progressionPresetCount()
{
    return kPresetCount;
}

const Progression& progressionPreset(uint8_t i)
{
    // Built on first use from the table (no constructors at startup).
    static Progression built[kPresetCount];
    static bool ready[kPresetCount] = {};
    if (i >= kPresetCount)
        i = 0;
    if (!ready[i])
    {
        buildProgression(built[i], kPresets[i]);
        ready[i] = true;
    }
    return built[i];
}

uint8_t keyChangeCount()
{
    return kKeyChangeCount;
}

const Progression& keyChange(uint8_t i)
{
    static Progression built[kKeyChangeCount];
    static bool ready[kKeyChangeCount] = {};
    if (i >= kKeyChangeCount)
        i = 0;
    if (!ready[i])
    {
        buildProgression(built[i], kKeyChanges[i]);
        built[i].once = true;
        ready[i] = true;
    }
    return built[i];
}

namespace
{
// A key's notes, and its root, 3rd and 5th (scale steps 1, 3, 5), as
// pitch-class masks.
uint16_t keyNotes(uint8_t root, uint8_t scale)
{
    const uint16_t m = static_cast<uint16_t>((scaleDef[scale <= MAX_SCALE ? scale : 0] | 1u) & 0xFFF);
    root = static_cast<uint8_t>(root % 12);
    return static_cast<uint16_t>(((m << root) | (m >> (12 - root))) & 0xFFF);
}

uint16_t triadNotes(uint8_t root, uint8_t scale)
{
    const uint16_t m = static_cast<uint16_t>((scaleDef[scale <= MAX_SCALE ? scale : 0] | 1u) & 0xFFF);
    uint16_t t = 0;
    int step = 0;
    for (int n = 0; n < 12 && step <= 4; n++)
        if (m & (1u << n))
        {
            if (step == 0 || step == 2 || step == 4)
                t = static_cast<uint16_t>(t | (1u << ((root + n) % 12)));
            step++;
        }
    return t;
}
} // namespace

ProgFit progressionFit(const Progression& p, const Key& home)
{
    ProgFit f;
    f.first = home;
    f.last = home;
    const uint16_t in = keyNotes(home.root, home.scale);
    for (uint8_t s = 0; s < p.count && s < kProgSlots; s++)
    {
        Key k;
        k.root = static_cast<uint8_t>((home.root + p.slot[s].root) % 12);
        k.scale = p.slot[s].scale;
        if (s == 0)
        {
            f.first = k;
            f.firstOut = static_cast<uint16_t>(triadNotes(k.root, k.scale) & ~in);
        }
        f.last = k;
        f.outside = static_cast<uint16_t>(f.outside | (keyNotes(k.root, k.scale) & ~in));
    }
    f.kind = f.outside == 0 ? ProgFitKind::fits : (f.firstOut == 0 ? ProgFitKind::borrows : ProgFitKind::elsewhere);
    return f;
}

void spellNotes(uint16_t mask, uint8_t root, char* out, size_t length)
{
    static const char* const kFlats[12] = { "C", "Db", "D", "Eb", "E", "F", "Gb", "G", "Ab", "A", "Bb", "B" };
    if (out == nullptr || length == 0)
        return;
    out[0] = 0;
    size_t n = 0;
    for (uint8_t i = 0; i < 12; i++)
    {
        const uint8_t note = static_cast<uint8_t>((root + i) % 12);
        if (!(mask & (1u << note)))
            continue;
        const bool flat = i == 1 || i == 3 || i == 8 || i == 10;
        const int w = snprintf(out + n, length - n, "%s%s", n > 0 ? " " : "", flat ? kFlats[note] : rootName(note));
        if (w < 0 || static_cast<size_t>(w) >= length - n)
            break;
        n += static_cast<size_t>(w);
    }
}

void progressionChordName(const ProgSlot& s, uint8_t homeRoot, char* out, size_t length)
{
    static const char* const kRoots[12] = { "C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B" };
    const char* q;
    switch (s.scale)
    {
        case kMaj: q = ""; break;
        case kMin: q = "m"; break;
        case kDor: q = "m7"; break;
        case kMix: q = "7"; break;
        case kLyd: q = "maj7"; break;
        case kLoc: q = "m7b5"; break;
        case kPhr: q = "phr"; break;
        case kPhrDom: q = "7b9"; break;
        case kMelMin: q = "mM7"; break;
        case kHarmMin: q = "m(h)"; break;
        default: q = "*"; break;
    }
    const char* root = kRoots[(homeRoot + s.root) % 12];
    size_t n = 0;
    for (const char* c = root; *c != 0 && n + 1 < length; c++)
        out[n++] = *c;
    for (const char* c = q; *c != 0 && n + 1 < length; c++)
        out[n++] = *c;
    if (length > 0)
        out[n] = 0;
}

// The master key to this slot's chord, now.
void Engine::applyProgSlotLocked()
{
    if (progression.count == 0)
        return;
    if (progSlot >= progression.count)
        progSlot = 0;
    const ProgSlot& s = progression.slot[progSlot];
    Key k;
    k.root = static_cast<uint8_t>((progHome.root + s.root) % 12);
    k.scale = s.scale <= MAX_SCALE ? s.scale : 2;
    globalStaged = k;
    globalPending = k;
    globalActive = k;
    globalDirty = false;
    progBeatsLeft = s.beats < 1 ? 1 : s.beats;
    progChanges++;
    // A key change's last chord: the new key, to stay.
    if (progression.once && progSlot + 1 >= progression.count)
    {
        progressing = false;
        keyChangesLanded++;
        changeCount++;
    }
}

void Engine::startProgression(const Progression& p)
{
    if (p.count == 0)
        return;
    lock();
    if (!progressing)
        progHome = globalActive;
    progression = p;
    progressing = true;
    progSlot = 0;
    applyProgSlotLocked();
    // The next beat's tick starts the first chord's beats (started between
    // beats, the part of a beat before it goes with the chord too).
    progSkipBeat = running;
    unlock();
}

void Engine::setProgression(const Progression& p)
{
    if (!progressing || p.count == 0)
        return;
    lock();
    progression = p;
    if (progSlot >= p.count)
    {
        progSlot = 0;
        applyProgSlotLocked();
    }
    unlock();
}

void Engine::queueProgression(const Progression* p)
{
    lock();
    if (p != nullptr && p->count > 0)
    {
        progQueue = *p;
        progQueued = 1;
    }
    else
        progQueued = 2;
    const bool now = !running;
    unlock();
    if (now)
        startQueuedProgression();
}

void Engine::startQueuedProgression()
{
    const uint8_t q = progQueued;
    progQueued = 0;
    if (q == 1)
    {
        if (!progressing)
            progHome = globalActive;
        progression = progQueue;
        progressing = true;
        progSlot = 0;
        applyProgSlotLocked();
        // Started at the launch point: on a beat whose tick has gone by
        // (progressionTick runs first), so the next beat counts. Skipping it,
        // as a start between beats does, put every change a beat late.
        progSkipBeat = false;
    }
    else if (q == 2 && progressing)
    {
        progressing = false;
        globalStaged = progHome;
        globalPending = progHome;
        globalActive = progHome;
        globalDirty = false;
    }
}

void Engine::stopProgression()
{
    if (!progressing)
        return;
    lock();
    progressing = false;
    globalStaged = progHome;
    globalPending = progHome;
    globalActive = progHome;
    globalDirty = false;
    unlock();
}

void Engine::jumpProgression(uint8_t slot)
{
    if (!progressing || slot >= progression.count)
        return;
    lock();
    progSlot = slot;
    applyProgSlotLocked();
    progSkipBeat = running;
    unlock();
}

// On each beat (a quarter note): the chord's beats run down, then the next.
void Engine::progressionTick()
{
    if (!progressing || launchCounter % (kMicroStepsPerStep * 4) != 0)
        return;
    if (progSkipBeat)
    {
        progSkipBeat = false;
        return;
    }
    if (progBeatsLeft > 1)
    {
        progBeatsLeft--;
        return;
    }
    progSlot = static_cast<uint8_t>((progSlot + 1) % progression.count);
    applyProgSlotLocked();
}

void Engine::onMicroStep()
{
    if (!running || (frozen && clockHeld))
        return;

    // A progression's chord changes go first, on their beat, so notes
    // played on it are in the new key.
    progressionTick();
    if (heatDir != 0 && heatTicks < 0xFFFFFF)
        heatTicks++;

    const bool launchPoint = launchCounter % launchToMicroSteps(launch) == 0;

    if (launchPoint && globalDirty)
    {
        globalActive = globalPending;
        globalDirty = false;
    }
    if (launchPoint && progQueued != 0)
        startQueuedProgression();

    // Which channels start a pulse now (for the ones avoiding them).
    pulsesStarting = 0;
    for (int i = 0; i < kChannels; i++)
        if (pulseStartsNow(channels[i]))
            pulsesStarting = static_cast<uint8_t>(pulsesStarting | (1u << i));

    // The key changed (a chord, a key edit landing, a progression ending):
    // the notes still sounding that no longer fit, before anything plays.
    if (!sameKey(globalActive, heardKey))
    {
        if (heldNotes != HeldNotes::keep && !frozen)
            releaseHeld();
        heardKey = globalActive;
    }

    for (Channel& c : channels)
    {
        // A channel Freeze holds: its notes stay on, nothing plays or
        // changes, but its place in the rhythm moves on with the clock.
        if (frozen && (frozenChannels & (1u << (&c - channels))))
        {
            c.microStepInStep++;
            if (c.microStepInStep >= stepLength(c))
            {
                c.microStepInStep = 0;
                c.step++;
                if (c.step >= c.active.steps)
                    c.step = 0;
            }
            continue;
        }

        tickChannel(c, launchPoint);
    }

    launchCounter++;
    if (launchCounter >= static_cast<uint32_t>(kMicroStepsPerBar) * 4)
        launchCounter = 0;
    playTime++;
}

//------------------------------------------------------------------------------
// Reading settings

Rhythm Engine::getRhythm(int ch) const
{
    if (!validChannel(ch))
        return Rhythm();
    return channels[ch].staged;
}

Expression Engine::getExpression(int ch) const
{
    if (!validChannel(ch))
        return Expression();
    Expression x = channels[ch].stagedExpr;
    x.muted = channels[ch].expr.muted;
    return x;
}

Rhythm Engine::getLiveRhythm(int ch) const
{
    if (!validChannel(ch))
        return Rhythm();
    lock();
    const Channel& c = channels[ch];
    Rhythm r = c.pendingDirty ? c.pending : c.active;
    unlock();
    return r;
}

Expression Engine::getLiveExpression(int ch) const
{
    if (!validChannel(ch))
        return Expression();
    lock();
    const Channel& c = channels[ch];
    Expression x = c.pendingDirty ? c.pendingExpr : c.expr;
    x.muted = c.expr.muted;
    unlock();
    return x;
}

Rhythm Engine::getActiveRhythm(int ch) const
{
    if (!validChannel(ch))
        return Rhythm();
    lock();
    Rhythm r = channels[ch].active;
    unlock();
    return r;
}

bool Engine::hasStagedChange(int ch) const
{
    if (!validChannel(ch))
        return false;
    lock();
    const Channel& c = channels[ch];
    const Rhythm& liveR = c.pendingDirty ? c.pending : c.active;
    const Expression& liveX = c.pendingDirty ? c.pendingExpr : c.expr;
    bool staged = !sameRhythm(c.staged, liveR) || !sameExpression(c.stagedExpr, liveX);
    unlock();
    return staged;
}

bool Engine::hasStagedGlobalKey() const
{
    return !sameKey(globalStaged, getLiveGlobalKey());
}

bool Engine::hasAnyStagedChange() const
{
    if (hasStagedGlobalKey())
        return true;
    for (int ch = 0; ch < kChannels; ch++)
        if (hasStagedChange(ch))
            return true;
    return false;
}

bool Engine::hasPendingChange(int ch) const
{
    return validChannel(ch) && channels[ch].pendingDirty;
}

uint8_t Engine::getCurrentStep(int ch) const
{
    return validChannel(ch) ? channels[ch].step : 0;
}

uint8_t Engine::getNextNoteIndex(int ch) const
{
    return validChannel(ch) ? channels[ch].noteIndex : 0;
}

//------------------------------------------------------------------------------
// Committing

// Sends channel ch's staged settings on. Immediate commits (Shift held)
// play the parts that can change mid-bar straight away; everything else
// waits for the launch point. Call with the lock held.
void Engine::commitLocked(int ch, bool immediate)
{
    Channel& c = channels[ch];
    clampRhythm(c.staged);

    if (!running)
    {
        // Nothing playing, so there's nothing to wait for.
        c.pending = c.staged;
        c.pendingExpr = c.stagedExpr;
        c.pendingExpr.muted = c.expr.muted;
        c.active = c.staged;
        bool muted = c.expr.muted;
        c.expr = c.stagedExpr;
        c.expr.muted = muted;
        c.pendingDirty = false;
        resetChannelPosition(c);
        return;
    }

    c.pending = c.staged;
    c.pendingExpr = c.stagedExpr;

    if (immediate)
    {
        // Notes, velocity, gate, chance, MIDI channel and on/off play now.
        for (uint8_t i = 0; i < kMaxNotes; i++)
            c.active.notes[i] = c.staged.notes[i];
        if (c.active.direction != c.staged.direction)
            c.pingPongDir = 1;
        c.active.noteCount = c.staged.noteCount;
        c.active.direction = c.staged.direction;
        c.active.homeRoot = c.staged.homeRoot;
        c.active.homeScale = c.staged.homeScale;
        c.active.tieMask = c.staged.tieMask;
        // Steps changed by hand too (a step at a time, so mid-bar is fine).
        c.active.forceOn = c.staged.forceOn;
        c.active.forceOff = c.staged.forceOff;
        if (c.noteIndex >= entryCount(c.active))
            c.noteIndex = 0;

        Expression now = c.stagedExpr;
        copyKeySettings(now, c.expr); // key settings wait for the launch point
        now.muted = c.expr.muted;
        c.expr = now;
    }

    c.pendingDirty = c.pendingMute || rhythmRestarts(c.active, c.pending) || !sameNotes(c.active, c.pending) ||
                     c.active.forceOn != c.pending.forceOn || c.active.forceOff != c.pending.forceOff ||
                     !sameExpression(c.expr, c.pendingExpr) || !sameKeySettings(c.expr, c.pendingExpr);
}

void Engine::commitGlobalLocked()
{
    globalPending = globalStaged;
    if (!running)
    {
        globalActive = globalStaged;
        globalDirty = false;
    }
    else
    {
        globalDirty = !sameKey(globalPending, globalActive);
    }
}

void Engine::commit(int ch)
{
    if (!validChannel(ch))
        return;
    lock();
    commitLocked(ch, false);
    changeCount++;
    unlock();
}

void Engine::commitAll()
{
    lock();
    for (int ch = 0; ch < kChannels; ch++)
        commitLocked(ch, false);
    commitGlobalLocked();
    changeCount++;
    unlock();
}

void Engine::edited(int ch)
{
    changeCount++;
    Channel& c = channels[ch];
    clampRhythm(c.staged);
    c.stagedExpr = clampExpression(c.stagedExpr);
    if (!running || immediateEdits)
        commitLocked(ch, true);
}

void Engine::setOutputEnabled(bool enabled)
{
    lock();
    outputEnabled = enabled;
    if (!enabled)
        for (Channel& c : channels)
        {
            endGraces(c, false);
            closeNote(c);
        }
    unlock();
}

void Engine::setLayer(bool on)
{
    layer = on;
    changeCount++;
}

void Engine::setFreezeLength(FreezeLength f)
{
    freezeLength = f < FreezeLength::count ? f : FreezeLength::fourBars;
    changeCount++;
}

void Engine::setCaptureBuffer(NoteEvent* buffer, uint32_t capacity)
{
    lock();
    captureBuffer = buffer;
    captureCapacity = buffer != nullptr ? capacity : 0;
    captureCount = 0;
    unlock();
}

uint32_t Engine::captureFirst() const
{
    uint32_t end = captureCount;
    return end > captureCapacity ? end - captureCapacity : 0;
}

namespace
{
uint32_t gcd32(uint32_t a, uint32_t b)
{
    while (b != 0)
    {
        uint32_t t = a % b;
        a = b;
        b = t;
    }
    return a;
}

uint32_t lcm32(uint32_t a, uint32_t b)
{
    if (a == 0 || b == 0)
        return 0;
    return a / gcd32(a, b) * b;
}
} // namespace

uint32_t Engine::repeatLength(int ch) const
{
    if (!validChannel(ch))
        return 0;
    lock();
    const Rhythm r = channels[ch].active;
    const Expression x = channels[ch].expr;
    unlock();

    // Lanes that change the mode, order or step length make the notes too
    // hard to foresee: no repeat. (A chord lane counts like the pitch lane,
    // except on an arp, where the chord is the melody.)
    const bool arp = r.mode == NoteMode::arpUp || r.mode == NoteMode::arpUpDown;
    if (x.lanes[static_cast<int>(LaneKind::mode)].on || x.lanes[static_cast<int>(LaneKind::division)].on ||
        x.lanes[static_cast<int>(LaneKind::pulses)].on ||
        x.lanes[static_cast<int>(LaneKind::order)].on || (x.lanes[static_cast<int>(LaneKind::chord)].on && arp))
        return 0;

    const uint32_t cycle = static_cast<uint32_t>(r.steps) * divisionToMicroSteps(r.division);
    uint32_t pulses = 0;
    for (uint8_t i = 0; i < r.steps; i++)
        pulses += stepIsPulse(r, i);
    if (pulses == 0)
        return cycle;

    // How many pulses the note choice takes to come round again.
    uint32_t notePeriod = 1;
    switch (r.mode)
    {
        case NoteMode::seq:
        {
            uint32_t entries = entryCount(r);
            if (r.direction == NoteDirection::random)
                return 0;
            notePeriod = r.direction == NoteDirection::pingPong && entries > 1 ? 2 * (entries - 1) : entries;
            break;
        }
        case NoteMode::scaleUp:
        case NoteMode::scaleUpDown:
        case NoteMode::arpUp:
        case NoteMode::arpUpDown:
        {
            uint8_t intervals[12];
            uint32_t len = scaleIntervals(keyFor(x, globalActive), intervals);
            uint32_t n = len * x.range;
            if (r.mode == NoteMode::arpUp || r.mode == NoteMode::arpUpDown)
            {
                uint8_t steps[kMaxVoices];
                ChordType t = x.chord == ChordType::single ? ChordType::triad : x.chord;
                n = chordSteps(t, steps) * x.range;
            }
            bool upDown = r.mode == NoteMode::scaleUpDown || r.mode == NoteMode::arpUpDown;
            notePeriod = upDown && n > 1 ? 2 * (n - 1) : n;
            break;
        }
        case NoteMode::scale3s:
        case NoteMode::scale4s:
        case NoteMode::scale5s:
        case NoteMode::arp4ths:
        case NoteMode::arp5ths:
        case NoteMode::digital1235:
        case NoteMode::broken3rds:
        case NoteMode::triadsUp:
        case NoteMode::seventhsUp:
        case NoteMode::upper3579:
        case NoteMode::triadPairs:
        case NoteMode::quartalCells:
        {
            if (r.direction == NoteDirection::random)
                return 0;
            uint8_t intervals[12];
            const uint32_t len = scaleIntervals(keyFor(x, globalActive), intervals);
            const uint32_t n = static_cast<uint32_t>(
                patternLength(r.mode, static_cast<int16_t>(len * x.range), static_cast<int16_t>(len)));
            notePeriod = r.direction == NoteDirection::pingPong && n > 1 ? 2 * (n - 1) : n;
            break;
        }
        default: return 0; // Random, Walk
    }

    // The notes line up with the rhythm again after this many cycles.
    uint32_t cycles = lcm32(notePeriod, pulses) / pulses;
    uint32_t period = cycle * cycles;

    // Shift repeats too: per pulse every `length` notes, per step every
    // `length` steps.
    if (x.shift.on)
    {
        if (x.shift.advance == ShiftAdvance::perPulse)
            period = cycle * (lcm32(lcm32(notePeriod, x.shift.length), pulses) / pulses);
        else if (x.shift.advance == ShiftAdvance::perCycle)
            period = lcm32(period, cycle * x.shift.length);
        else
            period = lcm32(period, static_cast<uint32_t>(x.shift.length) * divisionToMicroSteps(r.division));
    }
    const Lane& cl = x.lanes[static_cast<int>(LaneKind::chord)];
    if (cl.on && period != 0)
    {
        if (cl.advance == ShiftAdvance::perPulse)
            period = lcm32(period, cycle * (lcm32(cl.length, pulses) / pulses));
        else if (cl.advance == ShiftAdvance::perCycle)
            period = lcm32(period, cycle * cl.length);
        else
            period = lcm32(period, static_cast<uint32_t>(cl.length) * divisionToMicroSteps(r.division));
    }
    return period;
}

void Engine::setLaunch(Launch l)
{
    if (l >= Launch::count)
        l = Launch::bar;
    launch = l;
    changeCount++;
}

//------------------------------------------------------------------------------
// Edits

void Engine::setRhythm(int ch, const Rhythm& r)
{
    if (!validChannel(ch))
        return;
    lock();
    channels[ch].staged = r;
    edited(ch);
    unlock();
}

void Engine::setExpression(int ch, const Expression& e)
{
    if (!validChannel(ch))
        return;
    lock();
    channels[ch].stagedExpr = e;
    edited(ch);
    // Mute is handled by setMuted, never through staging.
    unlock();
}

#define EUCLID_EDIT(layer, statement)                                                              \
    if (!validChannel(ch))                                                                         \
        return;                                                                                    \
    lock();                                                                                        \
    {                                                                                              \
        auto& v = channels[ch].layer;                                                              \
        statement;                                                                                 \
    }                                                                                              \
    edited(ch);                                                                                    \
    unlock();

void Engine::setSteps(int ch, uint8_t steps)
{
    // A new pattern (even the same one again) replaces the hand changes.
    EUCLID_EDIT(staged, {
        v.steps = clampValue<uint8_t>(steps, 1, kMaxSteps);
        if (v.pulses > v.steps)
            v.pulses = v.steps;
        v.forceOn = v.forceOff = 0;
    })
}
void Engine::setPulses(int ch, uint8_t pulses)
{
    EUCLID_EDIT(staged, {
        v.pulses = pulses;
        v.forceOn = v.forceOff = 0;
    })
}
void Engine::setRotation(int ch, uint8_t rotation)
{
    EUCLID_EDIT(staged, {
        v.rotation = rotation;
        v.forceOn = v.forceOff = 0;
    })
}
void Engine::toggleStep(int ch, uint8_t step)
{
    if (step >= 32)
        return;
    const uint32_t bit = 1u << step;
    EUCLID_EDIT(staged, {
        if (v.forceOn & bit)
            v.forceOn &= ~bit;
        else if (v.forceOff & bit)
            v.forceOff &= ~bit;
        else if (isPulse(v.steps, v.pulses, v.rotation, step))
            v.forceOff |= bit;
        else
            v.forceOn |= bit;
    })
}
void Engine::setDivision(int ch, Division d) { EUCLID_EDIT(staged, v.division = d) }
void Engine::setMode(int ch, NoteMode m) { EUCLID_EDIT(staged, v.mode = m) }
void Engine::setDirection(int ch, NoteDirection d) { EUCLID_EDIT(staged, v.direction = d) }
void Engine::setEnabled(int ch, bool enabled) { EUCLID_EDIT(stagedExpr, v.enabled = enabled) }
void Engine::setMidiChannel(int ch, uint8_t c) { EUCLID_EDIT(stagedExpr, v.midiChannel = c) }
void Engine::setVelocity(int ch, uint8_t velocity) { EUCLID_EDIT(stagedExpr, v.velocity = velocity) }
void Engine::setGate(int ch, uint8_t gate) { EUCLID_EDIT(stagedExpr, v.gate = gate) }
void Engine::setProbability(int ch, uint8_t p) { EUCLID_EDIT(stagedExpr, v.probability = p) }

#undef EUCLID_EDIT

void Engine::setNotes(int ch, const uint8_t* notes, uint8_t count, uint16_t tieMask)
{
    if (!validChannel(ch) || notes == nullptr || count == 0)
        return;
    if (count > kMaxNotes)
        count = kMaxNotes;
    lock();
    Rhythm& r = channels[ch].staged;
    for (uint8_t i = 0; i < count; i++)
        r.notes[i] = notes[i];
    r.noteCount = count;
    r.tieMask = tieMask;
    // The list is entered against the global key as it stands now.
    r.homeRoot = globalStaged.root;
    r.homeScale = globalStaged.scale;
    edited(ch);
    unlock();
}

void Engine::setMuted(int ch, bool muted)
{
    if (!validChannel(ch))
        return;
    lock();
    Channel& c = channels[ch];
    c.expr.muted = muted;
    c.pendingExpr.muted = muted;
    c.stagedExpr.muted = muted;
    changeCount++;
    unlock();
}

const char* channelRoleName(ChannelRole r)
{
    static const char* const kNames[] = { "None", "Bed", "Bass", "Melody", "Drums" };
    return r < ChannelRole::count ? kNames[static_cast<int>(r)] : kNames[0];
}

void Engine::setRole(int ch, ChannelRole r)
{
    if (!validChannel(ch))
        return;
    const uint8_t v = static_cast<uint8_t>(r < ChannelRole::count ? r : ChannelRole::none);
    lock();
    Channel& c = channels[ch];
    c.expr.role = v;
    c.pendingExpr.role = v;
    c.stagedExpr.role = v;
    changeCount++;
    unlock();
}

ChannelRole Engine::getRole(int ch) const
{
    return validChannel(ch) ? static_cast<ChannelRole>(channels[ch].stagedExpr.role) : ChannelRole::none;
}

uint8_t Engine::getName(int ch) const
{
    return validChannel(ch) ? names[ch] : 0;
}

void Engine::setName(int ch, uint8_t index)
{
    if (!validChannel(ch))
        return;
    names[ch] = index < channelNameCount() ? index : 0;
    textNames[ch][0] = 0;
    changeCount++;
}

const char* Engine::getTextName(int ch) const
{
    return validChannel(ch) ? textNames[ch] : "";
}

void Engine::setTextName(int ch, const char* text)
{
    if (!validChannel(ch))
        return;
    size_t n = 0;
    while (text != nullptr && text[n] != 0 && n < static_cast<size_t>(kTextNameLength))
    {
        const char c = text[n];
        textNames[ch][n] = c >= 32 && c < 127 ? c : ' ';
        n++;
    }
    while (n > 0 && textNames[ch][n - 1] == ' ')
        n--;
    textNames[ch][n] = 0;
    changeCount++;
}

const char* Engine::getNameShown(int ch) const
{
    if (!validChannel(ch))
        return nullptr;
    return textNames[ch][0] != 0 ? textNames[ch] : channelName(names[ch]);
}

void Engine::setMutedAtLaunch(int ch, bool muted)
{
    if (!validChannel(ch))
        return;
    lock();
    Channel& c = channels[ch];
    c.stagedExpr.muted = muted;
    c.pendingExpr.muted = muted;
    if (running)
    {
        if (muted != c.expr.muted)
        {
            c.pendingMute = true;
            c.pendingDirty = true;
        }
    }
    else
    {
        c.expr.muted = muted;
    }
    changeCount++;
    unlock();
}

void Engine::setGlobalKey(const Key& k)
{
    lock();
    if (progressing)
    {
        // A progression plays: this is its new home, the chord moved with it.
        progHome.root = static_cast<uint8_t>(k.root % 12);
        progHome.scale = k.scale <= MAX_SCALE ? k.scale : 0;
        applyProgSlotLocked();
        changeCount++;
        unlock();
        return;
    }
    globalStaged.root = static_cast<uint8_t>(k.root % 12);
    globalStaged.scale = k.scale <= MAX_SCALE ? k.scale : 0;
    if (!running || immediateEdits)
        commitGlobalLocked();
    changeCount++;
    unlock();
}

// Until there's a UI, the engine boots with a playable demo so the build can
// be heard on external gear: four channels on MIDI channels 1-4.
void loadDemoDefaults(Engine& e)
{
    struct Demo
    {
        uint8_t steps, pulses, rotation;
        Division division;
        uint8_t noteCount;
        uint8_t notes[4];
        uint8_t velocity, gate;
    };

    static const Demo demos[] = {
        {16, 4, 0, Division::d1_16, 1, {36}, 110, 25},             // kick-style four on the floor
        {16, 5, 2, Division::d1_16, 4, {48, 51, 55, 58}, 100, 50}, // bass line, C minor 7
        {8, 3, 0, Division::d1_8, 3, {60, 63, 67}, 90, 70},        // tresillo on 1/8s
        {13, 7, 0, Division::d1_16, 4, {72, 75, 79, 82}, 80, 40},  // 13-step polymeter
    };

    for (int ch = 0; ch < kChannels; ch++)
    {
        Rhythm r;
        Expression x;
        x.midiChannel = static_cast<uint8_t>(ch + 1);

        if (ch < static_cast<int>(sizeof(demos) / sizeof(demos[0])))
        {
            const Demo& d = demos[ch];
            r.steps = d.steps;
            r.pulses = d.pulses;
            r.rotation = d.rotation;
            r.division = d.division;
            r.noteCount = d.noteCount;
            for (uint8_t i = 0; i < d.noteCount; i++)
                r.notes[i] = d.notes[i];
            x.enabled = true;
            x.velocity = d.velocity;
            x.gate = d.gate;
        }

        e.setRhythm(ch, r);
        e.setExpression(ch, x);
    }
}

namespace
{
bool noteInKey(int note, const Key& k)
{
    const uint16_t mask = scaleDef[k.scale <= MAX_SCALE ? k.scale : 0] | 1u;
    return (mask >> ((note - k.root + 120) % 12)) & 1u;
}

int snapInKey(int note, const Key& k)
{
    for (int d = 0; d < 6; d++)
    {
        if (noteInKey(note - d, k))
            return note - d;
        if (noteInKey(note + d, k))
            return note + d;
    }
    return note;
}

int stepInKey(int note, int dir, const Key& k)
{
    note = snapInKey(note, k);
    do
        note += dir;
    while (note > 0 && note < 127 && !noteInKey(note, k));
    return note;
}
} // namespace

const char* noteTransformName(NoteTransform t)
{
    static const char* const kNames[] = { "Invert", "Reverse", "Rotate", "Up a step", "Down a step" };
    static_assert(sizeof(kNames) / sizeof(kNames[0]) == static_cast<size_t>(NoteTransform::count),
                  "a name for every transform");
    return t < NoteTransform::count ? kNames[static_cast<uint8_t>(t)] : "?";
}

bool transformNotes(Engine& e, int ch, NoteTransform t)
{
    if (ch < 0 || ch >= kChannels || t >= NoteTransform::count)
        return false;
    const Rhythm r = e.getRhythm(ch);
    const Key key = e.getGlobalKey();
    const uint8_t entries = entryCount(r);
    if (r.noteCount == 0 || entries == 0)
        return false;

    uint8_t start[kMaxNotes], length[kMaxNotes], order[kMaxNotes];
    int notes[kMaxNotes];
    for (uint8_t i = 0; i < entries; i++)
    {
        start[i] = entryStart(r, i);
        length[i] = entryLength(r, i);
        order[i] = i;
    }
    for (uint8_t i = 0; i < r.noteCount; i++)
        notes[i] = r.notes[i];

    switch (t)
    {
        case NoteTransform::invert:
        {
            // Each entry's first note turned round the middle of the range,
            // the rest of the entry moved with it.
            int lo = 127, hi = 0;
            for (uint8_t i = 0; i < entries; i++)
            {
                const int n = notes[start[i]];
                lo = n < lo ? n : lo;
                hi = n > hi ? n : hi;
            }
            for (uint8_t i = 0; i < entries; i++)
            {
                const int first = notes[start[i]];
                const int shift = snapInKey(lo + hi - first, key) - first;
                for (uint8_t j = 0; j < length[i]; j++)
                    notes[start[i] + j] += shift;
            }
            break;
        }
        case NoteTransform::reverse:
            for (uint8_t i = 0; i < entries; i++)
                order[i] = static_cast<uint8_t>(entries - 1 - i);
            break;
        case NoteTransform::rotate:
            for (uint8_t i = 0; i < entries; i++)
                order[i] = static_cast<uint8_t>((i + entries - 1) % entries);
            break;
        default:
            for (uint8_t i = 0; i < r.noteCount; i++)
                notes[i] = stepInKey(notes[i], t == NoteTransform::stepUp ? 1 : -1, key);
            break;
    }

    uint8_t out[kMaxNotes];
    uint16_t ties = 0;
    uint8_t count = 0;
    for (uint8_t i = 0; i < entries; i++)
    {
        const uint8_t from = order[i];
        for (uint8_t j = 0; j < length[from] && count < kMaxNotes; j++)
        {
            if (j > 0)
                ties = static_cast<uint16_t>(ties | (1u << count));
            const int n = notes[start[from] + j];
            out[count++] = static_cast<uint8_t>(n < 0 ? 0 : (n > 127 ? 127 : n));
        }
    }
    e.setNotes(ch, out, count, ties);
    return true;
}


} // namespace euclid
