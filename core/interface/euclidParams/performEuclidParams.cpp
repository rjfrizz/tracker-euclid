// The Perform page (the Performance key): live moves across all channels.
// Seven tools, a key each under the screen and a tab each across the top;
// a key turns its tool on, again off (hands free), and shows its tab, where
// its settings are, ending with a row a channel for which channels it takes
// (all to start with). Left and Right, or the Performance key, move between
// the tabs without turning anything on.
//   Freeze: holds the notes of the channels picked (and the clock, if
//     that's all of them); the wheel then moves each on through its next
//     notes, as many as Notes ahead, gliding (a single MIDI note bends,
//     chords move a voice at a time) or jumping; off carries on from the
//     notes it's nearest.
//   Walk, Arp, Scale: every channel in that mode from its next note (one of
//     them at a time), each starting near the note it played last.
//   Chord: every channel's single notes get the chord picked; the wheel
//     turns it through its inversions, and Spread opens it up (or leaves
//     each channel's own).
//   Pulses: every channel gets that many more pulses, and Range lifts
//     their range up to three octaves wider.
//   On a tool's channel rows, Shift + the wheel sets every channel with
//     that channel's role.
//   Heat: builds over a few bars: every channel louder, shorter, wider and
//     busier; or Cool: softer, longer, narrower and sparser. Off: back as
//     they were at once. Their settings aren't touched.
//   Progression: the master key moves through a progression's chords, each
//     on its beat, round and round (off: back to the key it started in).
//     Built-in ones, key changes (played once: the last chord is the new
//     key, and it stays), and four of your own to edit (editing a built-in
//     one copies it to the first empty one of yours); the pads jump to a
//     chord.
//     Voicing: lines transposed with each chord, or kept where they are and
//     moved to its nearest notes (Smooth, Chord tones). Pitch lanes can be
//     off while it plays. Held notes: what a chord change does to notes
//     still sounding (cut the ones out of the new key, keep, or cut all).
//     Rec + a scene key here saves the scene with it.

#include "euclidParams/euclidParams.h"

#include "euclid/euclidEngine.h"
#include "euclid/euclidPlatform.h"
#include "scales.h"
#include "mtStructs.h"

#include <stdio.h>
#include <string.h>

namespace
{
enum Tool : uint8_t
{
    toolFreeze = 0,
    toolWalk,
    toolArp,
    toolScale,
    toolChord,
    toolPulses,
    toolProg,
    toolHeat,
    toolCount
};
const char* const kToolNames[toolCount] = { "Freeze", "Walk", "Arp", "Scale", "Chord", "Pulses", "Prog", "Heat" };

// Each tab's rows before its channel rows.
const char* const kFreezeRows[] = { "Freeze", "Morph", "Move", "Notes ahead", "Bend range", "Octaves on top" };
const char* const kWalkRows[] = { "Walk" };
const char* const kArpRows[] = { "Arp", "Direction" };
const char* const kScaleRows[] = { "Scale", "Pattern" };
// The Scale tool's patterns: runs up the scale, then the scale patterns.
const euclid::NoteMode kScalePatterns[] = { euclid::NoteMode::scaleUp, euclid::NoteMode::scaleUpDown,
                                            euclid::NoteMode::scale3s, euclid::NoteMode::scale4s,
                                            euclid::NoteMode::scale5s, euclid::NoteMode::arp4ths,
                                            euclid::NoteMode::arp5ths };
const char* const kScalePatternNames[] = { "Up", "Up-down", "In 3s", "In 4s", "In 5s", "4ths", "5ths" };
constexpr uint8_t kScalePatternCount = sizeof(kScalePatterns) / sizeof(kScalePatterns[0]);
static_assert(sizeof(kScalePatternNames) / sizeof(kScalePatternNames[0]) == kScalePatternCount, "a name each");
const char* const kChordRows[] = { "Chord", "Type", "Inversion", "Spread" };
const char* const kPulsesRows[] = { "Pulses", "Add", "Range" };
const char* const kHeatRows[] = { "Heat", "Way", "Builds over", "Built" };
const char* const kProgRows[] = { "Progression", "Pick", "Chords",  "Chord",       "Root",       "Type",
                                   "Beats",       "Chords used", "Voicing", "Pitch lanes", "Held notes", "To a scene" };
const char* const kVoicingNames[] = { "Transpose", "Smooth", "Chord tones" };
// Notes still sounding when the key changes (euclid::HeldNotes).
const char* const kHeldNames[] = { "Cut clashing", "Keep", "Cut all" };
const char* const* const kRows[toolCount] = { kFreezeRows, kWalkRows, kArpRows, kScaleRows,
                                              kChordRows,  kPulsesRows, kProgRows, kHeatRows };
const uint8_t kRowCounts[toolCount] = { 6, 1, 2, 2, 4, 3, 12, 4 };
// Every tool's tab ends with a row a channel: whether it takes that one.
bool hasChannelRows(uint8_t tool)
{
    return tool < toolCount && tool != toolProg; // the progression moves the master key
}
// The row a tab opens on: what's played live.
const uint8_t kFirstRow[toolCount] = { 1, 0, 1, 1, 2, 1, 1, 1 };

// A chord's root as a degree of the key the progression started in.
const char* const kDegrees[12] = { "I", "bII", "II", "bIII", "III", "IV", "#IV", "V", "bVI", "VI", "bVII", "VII" };
const char* const kNoteNames[12] = { "C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B" };

// Presets first, then the key changes (played once), then the user ones.
uint8_t firstUserProg()
{
    return static_cast<uint8_t>(euclid::progressionPresetCount() + euclid::keyChangeCount());
}
uint8_t progCount()
{
    return static_cast<uint8_t>(firstUserProg() + euclid::kUserProgs);
}
const euclid::Progression& progAt(uint8_t i)
{
    const uint8_t presets = euclid::progressionPresetCount();
    if (i < presets)
        return euclid::progressionPreset(i);
    if (i < firstUserProg())
        return euclid::keyChange(static_cast<uint8_t>(i - presets));
    return euclidProgressions::user(static_cast<uint8_t>(i - firstUserProg()));
}
bool isUserProg(uint8_t i)
{
    return i >= firstUserProg();
}
// The key a progression is offered against: its home while one plays,
// the master key otherwise.
euclid::Key progHomeKey()
{
    return euclidEngine.isProgressing() ? euclidEngine.getProgressionHome() : euclidEngine.getLiveGlobalKey();
}
// The order Pick offers them in, for the key now: the presets that fit it,
// then ones that borrow (fewest notes first), then ones that start
// elsewhere; the key changes and user ones after, as they are.
constexpr uint8_t kMaxProgList = 64;
uint8_t progOrder(uint8_t* order)
{
    const uint8_t count = progCount() < kMaxProgList ? progCount() : kMaxProgList;
    const uint8_t presets = euclid::progressionPresetCount();
    const euclid::Key home = progHomeKey();
    uint16_t rank[kMaxProgList];
    for (uint8_t i = 0; i < count; i++)
    {
        order[i] = i;
        if (i < presets)
        {
            const euclid::ProgFit f = euclid::progressionFit(progAt(i), home);
            rank[i] = static_cast<uint16_t>(static_cast<uint8_t>(f.kind) * 100 + __builtin_popcount(f.outside));
        }
        else
            rank[i] = 1000;
    }
    // Insertion sort: stable, so equal ones keep their order.
    for (uint8_t i = 1; i < presets && i < count; i++)
        for (uint8_t j = i; j > 0 && rank[order[j]] < rank[order[j - 1]]; j--)
        {
            const uint8_t t = order[j];
            order[j] = order[j - 1];
            order[j - 1] = t;
        }
    return count;
}
// A progression index's place in that order, and the index at a place.
uint8_t progPosition(uint8_t index)
{
    uint8_t order[kMaxProgList];
    const uint8_t n = progOrder(order);
    for (uint8_t k = 0; k < n; k++)
        if (order[k] == index)
            return k;
    return 0;
}
uint8_t progAtPosition(int pos)
{
    uint8_t order[kMaxProgList];
    const uint8_t n = progOrder(order);
    return order[pos < 0 ? 0 : (pos >= n ? n - 1 : pos)];
}
// How progression i fits the key: a short tag for the Pick row, and a line
// saying how (the Pocket's footer).
const char* progFitTag(uint8_t i)
{
    const euclid::Progression& p = progAt(i);
    if (p.once || p.count == 0)
        return "";
    switch (euclid::progressionFit(p, progHomeKey()).kind)
    {
        case euclid::ProgFitKind::fits: return " (fits)";
        case euclid::ProgFitKind::borrows: return " (borrows)";
        default: return " (new key)";
    }
}
void progFitLine(uint8_t i, char* out, size_t length)
{
    const euclid::Progression& p = progAt(i);
    const euclid::Key home = progHomeKey();
    const euclid::ProgFit f = euclid::progressionFit(p, home);
    char notes[40];
    if (p.count == 0)
        snprintf(out, length, "Empty: edit it to start");
    else if (p.once)
        snprintf(out, length, "Key change to %s %s: it stays", euclid::rootName(f.last.root),
                 euclid::scaleName(f.last.scale));
    else if (f.kind == euclid::ProgFitKind::fits)
        snprintf(out, length, "Fits %s %s: every chord in the key", euclid::rootName(home.root),
                 euclid::scaleName(home.scale));
    else if (f.kind == euclid::ProgFitKind::borrows)
    {
        euclid::spellNotes(f.outside, home.root, notes, sizeof(notes));
        snprintf(out, length, "In %s %s, borrows %s", euclid::rootName(home.root), euclid::scaleName(home.scale),
                 notes);
    }
    else
    {
        euclid::spellNotes(f.firstOut, home.root, notes, sizeof(notes));
        snprintf(out, length, "Starts in %s %s (%s): new key", euclid::rootName(f.first.root),
                 euclid::scaleName(f.first.scale), notes);
    }
}
// The key the chords are named in: the progression's home while it plays.
uint8_t progHomeRoot()
{
    return euclidEngine.isProgressing() ? euclidEngine.getProgressionHome().root
                                        : euclidEngine.getLiveGlobalKey().root;
}


// Freeze's whole way (Notes ahead) in this many clicks.
constexpr int kMorphClicks = 20;

void noteList(char* out, size_t length, const uint8_t* notes, uint8_t count)
{
    size_t n = 0;
    out[0] = 0;
    for (uint8_t i = 0; i < count && n + 5 < length; i++)
        n += static_cast<size_t>(snprintf(out + n, length - n, i == 0 ? "%s" : " %s", mtNotes[notes[i] & 127]));
    if (count == 0)
        snprintf(out, length, "-");
}

int clampInt(int v, int lo, int hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}
} // namespace

uint8_t cEuclidParams::performRowCount() const
{
    const uint8_t t = performTab < toolCount ? performTab : 0;
    return static_cast<uint8_t>(kRowCounts[t] + (hasChannelRows(t) ? euclid::kChannels : 0));
}

bool cEuclidParams::performToolOn(uint8_t tool) const
{
    if (tool == toolFreeze)
        return euclidEngine.isFrozen();
    if (tool == toolProg)
        return euclidEngine.isProgressing();
    return tool < toolCount && ((performOn >> tool) & 1u);
}

// Walk, Arp or Scale: whichever is on (one at a time), or none.
void cEuclidParams::applyPerformMode()
{
    int8_t mode = -1;
    if (performOn & (1u << toolWalk))
        mode = static_cast<int8_t>(euclid::NoteMode::walk);
    else if (performOn & (1u << toolArp))
        mode = static_cast<int8_t>(performArpUpDown ? euclid::NoteMode::arpUpDown : euclid::NoteMode::arpUp);
    else if (performOn & (1u << toolScale))
        mode = static_cast<int8_t>(kScalePatterns[performScalePattern < kScalePatternCount ? performScalePattern : 0]);
    euclidEngine.setModeOverride(mode);
    const uint8_t modeTool = (performOn & (1u << toolArp)) ? toolArp : ((performOn & (1u << toolScale)) ? toolScale : toolWalk);
    euclidEngine.setOverrideMasks(performMask[modeTool], performMask[toolChord], performMask[toolPulses]);
    euclidEngine.setChordOverride((performOn & (1u << toolChord)) ? static_cast<int8_t>(performChord) : -1);
    euclidEngine.setChordSpreadOverride(performSpread);
    euclidEngine.setPulseBoost((performOn & (1u << toolPulses)) ? performPulses : 0);
    euclidEngine.setRangeLift((performOn & (1u << toolPulses)) ? performRange : 0);
    euclidEngine.setHeatMask(performMask[toolHeat]);
    euclidEngine.setHeat((performOn & (1u << toolHeat)) ? performHeatDir : 0);
}

void cEuclidParams::setPerformTool(uint8_t tool, bool on)
{
    if (tool == toolFreeze)
    {
        if (on && !euclidEngine.isFrozen())
        {
            if (!euclidEngine.isRunning())
            {
                showMessage("Play first: freeze holds what plays");
                return;
            }
            euclidFreeze();
            showMessage(euclidEngine.isFrozen() ? "Frozen: turn to morph" : "No channel playing is set to freeze");
        }
        else if (!on && euclidEngine.isFrozen())
            euclidEngine.unfreeze();
    }
    else if (tool == toolProg)
    {
        if (on)
        {
            const euclid::Progression& p = progAt(performProg);
            if (p.count == 0)
            {
                showMessage("Empty: pick another, or edit this one");
                return;
            }
            euclidEngine.startProgression(p);
            performProgSlot = 0;
            if (p.once)
            {
                char text[40];
                snprintf(text, sizeof(text), "Key change: %s, then it stays", p.name);
                showMessage(text);
            }
        }
        else
            euclidEngine.stopProgression();
    }
    else if (tool < toolCount)
    {
        if (on)
        {
            // Walk, Arp and Scale are modes: one at a time.
            if (tool == toolWalk || tool == toolArp || tool == toolScale)
                performOn = static_cast<uint8_t>(performOn & ~((1u << toolWalk) | (1u << toolArp) | (1u << toolScale)));
            performOn = static_cast<uint8_t>(performOn | (1u << tool));
        }
        else
            performOn = static_cast<uint8_t>(performOn & ~(1u << tool));
        applyPerformMode();
    }
}

// A key under the screen: its tool on or off, and its tab shown.
void cEuclidParams::performKey(uint8_t key)
{
    if (key >= toolCount)
        return;
    setPerformTool(key, !performToolOn(key));
    if (performTab != key)
    {
        performTab = key;
        selectedPerformRow = kFirstRow[key];
    }
    refreshPerform();
    refreshChannels();
    refreshTitle();
}

void cEuclidParams::nextPerformTab(int dir)
{
    performTab = static_cast<uint8_t>((performTab + toolCount + (dir < 0 ? -1 : 1)) % toolCount);
    selectedPerformRow = kFirstRow[performTab];
    refreshPerform();
}

// The progression to edit: the user one picked, or a copy of the preset
// picked in the first empty user one (picked from then on).
bool cEuclidParams::editPerformProg()
{
    if (isUserProg(performProg))
        return true;
    for (uint8_t u = 0; u < euclid::kUserProgs; u++)
    {
        euclid::Progression& p = euclidProgressions::user(u);
        if (p.count != 0)
            continue;
        p = progAt(performProg);
        p.once = false; // yours go round
        char msg[40];
        snprintf(msg, sizeof(msg), "Editing a copy: User %d", u + 1);
        showMessage(msg);
        performProg = static_cast<uint8_t>(firstUserProg() + u);
        euclidProgressions::changed();
        if (euclidEngine.isProgressing())
            euclidEngine.setProgression(p);
        return true;
    }
    showMessage("Your 4 are full: pick one of yours to edit");
    return false;
}

void cEuclidParams::changePerform(int16_t delta)
{
    const int dir = delta > 0 ? 1 : -1;
    const uint8_t row = selectedPerformRow;
    const bool shift = buttons->isButtonPressed(interfaceButtonShift);

    // Live: Freeze's wheel morphs.
    if (performTab == toolFreeze && euclidEngine.isFrozen())
    {
        const int click = euclidEngine.getMorphReach() * 1000 / kMorphClicks;
        euclidEngine.setMorph(euclidEngine.getMorph() + delta * (shift ? click / 5 : click));
        refreshPerform();
        return;
    }

    if (row == 0)
        setPerformTool(performTab, dir > 0);
    else if (hasChannelRows(performTab) && row >= kRowCounts[performTab])
    {
        // A channel row: whether the tool takes it. With Shift, every
        // channel with its role (all the melody channels, say).
        const uint8_t ch = static_cast<uint8_t>(row - kRowCounts[performTab]);
        uint8_t bit = static_cast<uint8_t>(1u << ch);
        const euclid::ChannelRole role = euclidEngine.getRole(ch);
        if (shift && role != euclid::ChannelRole::none)
            for (uint8_t other = 0; other < euclid::kChannels; other++)
                if (euclidEngine.getRole(other) == role)
                    bit = static_cast<uint8_t>(bit | (1u << other));
        if (performTab == toolFreeze)
        {
            const uint8_t m = euclidEngine.getFreezeMask();
            euclidEngine.setFreezeMask(static_cast<uint8_t>(dir > 0 ? (m | bit) : (m & ~bit)));
        }
        else
        {
            // Heard straight away if the tool's on.
            uint8_t& m = performMask[performTab];
            m = static_cast<uint8_t>(dir > 0 ? (m | bit) : (m & ~bit));
            applyPerformMode();
        }
    }
    else
    {
        switch (performTab)
        {
            case toolFreeze:
                if (row == 1)
                    showMessage("Freeze (key 1), then turn");
                else if (row == 2)
                    euclidEngine.setMorphJump(dir > 0);
                else if (row == 3)
                    euclidEngine.setMorphReach(static_cast<uint8_t>(euclidEngine.getMorphReach() + dir));
                else if (row == 4)
                    euclidEngine.setBendRange(static_cast<uint8_t>(clampInt(euclidEngine.getBendRange() + dir, 1, 24)));
                else if (row == 5)
                    euclidEngine.setFreezeOctaves(static_cast<uint8_t>(clampInt(euclidEngine.getFreezeOctaves() + dir, 0, 2)));
                break;
            case toolArp: performArpUpDown = dir > 0; break;
            case toolScale:
                performScalePattern = static_cast<uint8_t>(clampInt(performScalePattern + dir, 0, kScalePatternCount - 1));
                break;
            case toolChord:
                if (row == 1)
                    performChord = static_cast<uint8_t>(
                      clampInt(performChord + dir, 1, static_cast<int>(euclid::ChordType::count) - 1));
                else if (row == 2)
                    euclidEngine.setChordInversion(static_cast<int8_t>(euclidEngine.getChordInversion() + dir));
                else
                {
                    // Heard straight away if the tool's on.
                    performSpread = static_cast<int8_t>(clampInt(performSpread + dir, -1, euclid::kMaxSpread));
                    applyPerformMode();
                }
                break;
            case toolPulses:
                if (row == 1)
                    performPulses = static_cast<uint8_t>(clampInt(performPulses + dir, 1, 16));
                else
                    performRange = static_cast<uint8_t>(clampInt(performRange + dir, 0, 3));
                applyPerformMode(); // heard straight away if it's on
                break;
            case toolHeat:
                if (row == 1)
                {
                    // Heat or Cool: changing over builds again from nothing.
                    performHeatDir = dir > 0 ? 1 : -1;
                    applyPerformMode();
                }
                else if (row == 2)
                    euclidEngine.setHeatBeats(static_cast<uint8_t>(clampInt(euclidEngine.getHeatBeats() + dir * 4, 4, 32)));
                else
                    showMessage("Heat (key 8) to build it");
                break;
            case toolProg:
                if (row == 1)
                {
                    // Another progression (playing on, if it's on), in the
                    // order they fit the key, and how it fits.
                    performProg = progAtPosition(progPosition(performProg) + dir);
                    performProgSlot = 0;
                    char line[64];
                    progFitLine(performProg, line, sizeof(line));
                    showMessage(line);
                    if (euclidEngine.isProgressing() && progAt(performProg).count > 0)
                        euclidEngine.startProgression(progAt(performProg));
                }
                else if (row == 2)
                    showMessage("Pads jump to a chord while it plays");
                else if (row == 8)
                {
                    const int v = clampInt(static_cast<int>(euclidEngine.getProgressionVoicing()) + dir, 0,
                                           static_cast<int>(euclid::ProgVoicing::count) - 1);
                    euclidEngine.setProgressionVoicing(static_cast<euclid::ProgVoicing>(v));
                }
                else if (row == 9)
                    euclidEngine.setProgressionMutesLanes(dir > 0);
                else if (row == 10)
                {
                    const int v = clampInt(static_cast<int>(euclidEngine.getHeldNotes()) + dir, 0,
                                           static_cast<int>(euclid::HeldNotes::count) - 1);
                    euclidEngine.setHeldNotes(static_cast<euclid::HeldNotes>(v));
                }
                else if (row == 11)
                    showMessage("Rec + a scene key saves it with the progression");
                else if (row == 3)
                {
                    const euclid::Progression& p = progAt(performProg);
                    performProgSlot = static_cast<uint8_t>(clampInt(performProgSlot + dir, 0, p.count > 0 ? p.count - 1 : 0));
                }
                else if (editPerformProg())
                {
                    euclid::Progression& p = euclidProgressions::user(
                      static_cast<uint8_t>(performProg - firstUserProg()));
                    if (p.count == 0)
                    {
                        // An empty one starts with a chord on the key's root.
                        p.count = 1;
                        p.slot[0] = euclid::ProgSlot();
                        snprintf(p.name, sizeof(p.name), "User %d", performProg - firstUserProg() + 1);
                    }
                    if (performProgSlot >= p.count)
                        performProgSlot = static_cast<uint8_t>(p.count - 1);
                    euclid::ProgSlot& slot = p.slot[performProgSlot];
                    if (row == 4)
                        slot.root = static_cast<uint8_t>((slot.root + 12 + dir) % 12);
                    else if (row == 5)
                        slot.scale = static_cast<uint8_t>(clampInt(slot.scale + dir, 1, MAX_SCALE));
                    else if (row == 6)
                        slot.beats = static_cast<uint8_t>(clampInt(slot.beats + dir, 1, 16));
                    else if (row == 7)
                    {
                        // Fewer chords keeps the rest for coming back to; more
                        // brings them back, then repeats the progression.
                        const int count = clampInt(p.count + dir, 1, euclid::kProgSlots);
                        const int kept = p.kept > p.count ? p.kept : p.count;
                        for (int k = p.count; k < count; k++)
                            if (k >= kept)
                                p.slot[k] = p.slot[k % p.count];
                        p.count = static_cast<uint8_t>(count);
                        p.kept = static_cast<uint8_t>(count > kept ? count : kept);
                        if (performProgSlot >= p.count)
                            performProgSlot = static_cast<uint8_t>(p.count - 1);
                    }
                    euclidProgressions::changed();
                    if (euclidEngine.isProgressing())
                        euclidEngine.setProgression(p);
                }
                break;
            default: break;
        }
        applyPerformMode(); // heard straight away if the tool's on
    }
    refreshPerform();
    refreshChannels();
    refreshTitle();
}

void cEuclidParams::movePerformRow(int delta)
{
    const int r = selectedPerformRow + delta;
    selectedPerformRow = static_cast<uint8_t>(r < 0 ? 0 : (r >= performRowCount() ? performRowCount() - 1 : r));
    refreshPerform();
}

void cEuclidParams::refreshPerform()
{
    if (view != View::perform)
        return;
    const bool frozen = euclidEngine.isFrozen();
    lastPerformFrozen = frozen;
    lastPerformMorph = euclidEngine.getMorph();
    const uint8_t tab = performTab < toolCount ? performTab : 0;

    // The tools as tabs, the ones on marked.
    panelData.tabCount = toolCount;
    panelData.tabSelected = static_cast<int8_t>(tab);
    panelData.tabOn = 0;
    for (uint8_t i = 0; i < toolCount; i++)
    {
        panelData.tabs[i] = kToolNames[i];
        if (performToolOn(i))
            panelData.tabOn = static_cast<uint8_t>(panelData.tabOn | (1u << i));
    }

    panelData.mode = strEuclidPanelData::Mode::list;
    panelData.rows = performRowCount();
    if (selectedPerformRow >= panelData.rows)
        selectedPerformRow = static_cast<uint8_t>(panelData.rows - 1);
    for (uint8_t i = 0; i < strEuclidPanelData::kMaxRows; i++)
    {
        panelData.names[i] = nullptr;
        panelData.values[i] = nullptr;
    }
    const uint8_t header = kRowCounts[tab];
    for (uint8_t i = 0; i < header; i++)
    {
        panelData.names[i] = kRows[tab][i];
        panelData.values[i] = performText[i];
    }
    const size_t tn = sizeof(performText[0]);
    if (performToolOn(tab))
        snprintf(performText[0], tn, "On");
    else
        snprintf(performText[0], tn, "Off  (key %d)", tab + 1);
    uint32_t dim = 0;
    lastPerformHeat = euclidEngine.getHeatLevel() / 50; // the update loop's check, on any tab
    switch (tab)
    {
        case toolFreeze:
        {
            const int morph = euclidEngine.getMorph();
            snprintf(performText[1], tn, "%d.%d notes", morph / 1000, (morph % 1000) / 100);
            snprintf(performText[2], tn, "%s", euclidEngine.getMorphJump() ? "Jump" : "Glide");
            snprintf(performText[3], tn, "%d", euclidEngine.getMorphReach());
            snprintf(performText[4], tn, "+/-%d", euclidEngine.getBendRange());
            {
                const uint8_t o = euclidEngine.getFreezeOctaves();
                snprintf(performText[5], tn, "%s", o == 0 ? "Off" : (o == 1 ? "+1 oct" : "+1 and +2 oct"));
            }
            if (!frozen)
                dim |= 1ul << 1;
            if (euclidEngine.getMorphJump())
                dim |= 1ul << 4; // no bends
            break;
        }
        case toolArp: snprintf(performText[1], tn, "%s", performArpUpDown ? "Up-down" : "Up"); break;
        case toolScale:
            snprintf(performText[1], tn, "%s",
                     kScalePatternNames[performScalePattern < kScalePatternCount ? performScalePattern : 0]);
            break;
        case toolChord:
        {
            snprintf(performText[1], tn, "%s",
                     euclid::laneValueName(euclid::LaneKind::chord, static_cast<int8_t>(performChord)));
            const int inv = euclidEngine.getChordInversion();
            if (inv == 0)
                snprintf(performText[2], tn, "Root position");
            else
                snprintf(performText[2], tn, "%+d", inv);
            snprintf(performText[3], tn, "%s", performSpread < 0 ? "Each channel's" : euclid::chordSpreadName(static_cast<uint8_t>(performSpread)));
            break;
        }
        case toolPulses:
            snprintf(performText[1], tn, "+%d", performPulses);
            if (performRange == 0)
                snprintf(performText[2], tn, "As set");
            else
                snprintf(performText[2], tn, "+%d oct", performRange);
            break;
        case toolHeat:
        {
            snprintf(performText[1], tn, "%s", performHeatDir > 0 ? "Heat: louder, busier" : "Cool: softer, sparser");
            const int beats = euclidEngine.getHeatBeats();
            if (beats % 4 == 0)
                snprintf(performText[2], tn, "%d bar%s", beats / 4, beats == 4 ? "" : "s");
            else
                snprintf(performText[2], tn, "%d beats", beats);
            const int level = euclidEngine.getHeatLevel();
            if (euclidEngine.getHeat() == 0)
            {
                snprintf(performText[3], tn, "-");
                dim |= 1ul << 3;
            }
            else
                snprintf(performText[3], tn, "%d%%", level / 10);
            break;
        }
        case toolProg:
        {
            const euclid::Progression& p = progAt(performProg);
            const uint8_t home = progHomeRoot();
            if (isUserProg(performProg))
                snprintf(performText[1], tn, "%s%s", p.count > 0 ? p.name : "(empty: edit to start)",
                         progFitTag(performProg));
            else if (p.once)
                snprintf(performText[1], tn, "Key: %s", p.name);
            else
                snprintf(performText[1], tn, "%s%s", p.name, progFitTag(performProg));
            // The chords, the one playing in brackets.
            const bool playing = euclidEngine.isProgressing();
            const uint8_t at = euclidEngine.getProgressionSlot();
            size_t n = 0;
            performText[2][0] = 0;
            for (uint8_t k = 0; k < p.count && n + 10 < tn; k++)
            {
                char c[12];
                euclid::progressionChordName(p.slot[k], home, c, sizeof(c));
                const bool now = playing && k == at;
                n += static_cast<size_t>(snprintf(performText[2] + n, tn - n, "%s%s%s%s", k > 0 ? " " : "",
                                                  now ? "[" : "", c, now ? "]" : ""));
            }
            if (p.count == 0)
                snprintf(performText[2], tn, "-");
            if (performProgSlot >= p.count && p.count > 0)
                performProgSlot = static_cast<uint8_t>(p.count - 1);
            if (p.count > 0)
            {
                const euclid::ProgSlot& sl = p.slot[performProgSlot];
                char c[12];
                euclid::progressionChordName(sl, home, c, sizeof(c));
                snprintf(performText[3], tn, "%d of %d  (%s)", performProgSlot + 1, p.count, c);
                snprintf(performText[4], tn, "%s  (%s)", kDegrees[sl.root % 12], kNoteNames[(home + sl.root) % 12]);
                snprintf(performText[5], tn, "%s", sl.scale <= MAX_SCALE ? scaleNames[sl.scale] : "?");
                snprintf(performText[6], tn, "%d beat%s", sl.beats, sl.beats == 1 ? "" : "s");
                snprintf(performText[7], tn, "%d", p.count);
            }
            else
                for (uint8_t r = 3; r < 8; r++)
                    snprintf(performText[r], tn, "-");
            snprintf(performText[8], tn, "%s", kVoicingNames[static_cast<int>(euclidEngine.getProgressionVoicing()) % 3]);
            snprintf(performText[9], tn, "%s", euclidEngine.getProgressionMutesLanes() ? "Off while it plays" : "Play");
            snprintf(performText[10], tn, "%s", kHeldNames[static_cast<int>(euclidEngine.getHeldNotes()) % 3]);
            snprintf(performText[11], tn, "Rec + a scene key");
            lastPerformProg = playing;
            lastPerformProgSlot = at;
            break;
        }
        default: break;
    }

    if (hasChannelRows(tab))
    {
        for (uint8_t ch = 0; ch < euclid::kChannels; ch++)
        {
            const uint8_t row = static_cast<uint8_t>(header + ch);
            const char* name = euclidEngine.getNameShown(ch);
            if (name != nullptr)
                snprintf(performNames[ch], sizeof(performNames[ch]), "%d %.12s", ch + 1, name);
            else
                snprintf(performNames[ch], sizeof(performNames[ch]), "Channel %d", ch + 1);
            panelData.names[row] = performNames[ch];
            char* t = performText[row];
            const size_t n = sizeof(performText[row]);
            const euclid::Expression x = euclidEngine.getLiveExpression(ch);
            const bool playing = x.enabled && !x.muted;
            if (tab == toolFreeze && frozen && euclidEngine.isChannelFrozen(ch))
            {
                // The notes it's nearest, the ones after, and how far on.
                uint8_t steps = 0;
                const uint8_t at = euclidEngine.getMorphStep(ch, &steps);
                uint8_t now[8], next[8];
                char a[20], b[20];
                noteList(a, sizeof(a), now, euclidEngine.getMorphNotes(ch, at, now));
                if (steps == 0)
                    snprintf(t, n, "holds");
                else if (at < steps)
                {
                    noteList(b, sizeof(b), next, euclidEngine.getMorphNotes(ch, static_cast<uint8_t>(at + 1), next));
                    if (steps == 1)
                        snprintf(t, n, "%s  >  %s", a, b);
                    else
                        snprintf(t, n, "%s > %s  %d/%d", a, b, at, steps);
                }
                else
                    snprintf(t, n, "%s  %d/%d", a, at, steps);
            }
            else if (tab == toolFreeze && frozen)
            {
                snprintf(t, n, "%s", playing ? "plays on" : "off");
                dim |= 1ul << row;
            }
            else
            {
                // Whether the tool will take it (the wheel sets it).
                const uint8_t mask = tab == toolFreeze ? euclidEngine.getFreezeMask() : performMask[tab];
                const bool picked = (mask >> ch) & 1u;
                if (!playing)
                    snprintf(t, n, "off");
                else
                    snprintf(t, n, "%s", picked ? kToolNames[tab] : "Plays on");
                if (!picked || !playing)
                    dim |= 1ul << row;
            }
            panelData.values[row] = t;
        }
    }
    panelData.dimRows = dim;
    panelData.stagedRows = 0;
    panelData.meterCount = 0;
    refreshFrame();
}
