#pragma once

#include <stddef.h>
#include <stdint.h>

// Generative Euclidean MIDI engine for the EUCLID edition.
//
// The engine is driven by the stock sequencer's micro-step clock
// (48 micro-steps per 1/16 step, 192 per beat) and only runs while the
// sequencer is playing, so it follows the Tracker's tempo, external sync,
// MIDI clock output and transport.
//
// Settings live in three layers per channel:
//   staged    - what the screen edits and shows
//   committed - sent by commit() (the Rec key) or an immediate edit (Shift
//               held), waiting for the next launch point
//   playing   - what is heard now
// Edits go to the staged layer. commit() moves staged settings to the
// committed layer, and they start playing at the next launch point (a beat,
// a bar, 2 bars or 4 bars). With setImmediate(true), each edit is committed
// as it's made: rhythm, key and mode changes still wait for the launch point
// so the timing stays tight, while velocity, gate, chance, MIDI channel and
// note edits play straight away. While stopped every edit applies at once.
// Mute is never staged.
//
// Threading: onMicroStep(), start() and stop() run from the audio callback.
// Everything else is called from the main loop, protected by the platform's
// interrupt guard.
//
// This file has no platform dependencies so the timing logic can be tested
// on a host machine (see core/tests/euclid/).

namespace euclid
{

constexpr int kChannels = 8;
constexpr int kMaxSteps = 32;
constexpr int kMaxNotes = 16;      // notes in a SEQ list, shared by its entries
constexpr int kMaxVoices = 6;      // notes a channel can play at once
constexpr int kMaxEntryNotes = 6;  // notes in one SEQ chord entry
constexpr int kMicroStepsPerStep = 48; // one 1/16 note
constexpr int kStepsPerBar = 16;       // 4/4
constexpr int kMicroStepsPerBar = kMicroStepsPerStep * kStepsPerBar;

enum class Division : uint8_t
{
    d1_32 = 0,
    d1_16T,
    d1_16,
    d1_8T,
    d1_8,
    d1_4,
    count
};

enum class NoteDirection : uint8_t
{
    forward = 0,
    backward,
    pingPong,
    random,
    count
};

// Where a channel's notes come from: its own list (SEQ) or generated from
// its key.
enum class NoteMode : uint8_t
{
    seq = 0,
    random,   // any note of the scale within the range
    walk,     // moves up or down by up to two scale steps
    scaleUp,    // climbs the scale, wrapping at the top of the range
    scaleUpDown,
    arpUp,      // climbs the chord's tones across the range
    arpUpDown,
    // Patterns up the scale (added after the others so saved sets keep
    // their modes). Order turns them round: Back descends, Ping-pong goes up
    // and back down.
    scale3s,    // in 3s: C D E, D E F, E F G... each group a step higher
    scale4s,    // in 4s: C D E F, D E F G...
    scale5s,    // in 5s
    arp4ths,    // the scale in 4ths across the range: C F B E...
    arp5ths,    // in 5ths: C G D A...
    // A walking bass: the chord's root on its first pulse, scale steps (chord
    // tones on the beat) toward the next chord's root, and a chromatic (or a
    // fifth's) approach into it on the step before it changes.
    walkBass,
    // Modern jazz patterns up the scale (Order turns them round, as above):
    digital1235, // 1 2 3 5 on each step: C D E G, D E F A...
    broken3rds,  // up a 3rd, back a step: C E, D F, E G...
    triadsUp,    // the scale's triads, each a step higher: C E G, D F A...
    seventhsUp,  // its 7th chords: C E G B, D F A C...
    upper3579,   // 3 5 7 9 on each step (the chord's upper structure)
    triadPairs,  // the triads on 1 and 2 in turn, an octave at a time
    quartalCells, // three notes in 4ths on each step: C F B, D G C...
    count
};
// Whether a mode is one of the scale patterns (in 3s-5s, 4ths, 5ths, the
// jazz patterns).
bool isScalePattern(NoteMode m);

// Chords, as scale steps stacked on the note played, so they follow the
// channel's scale. Stored in set files, so only add at the end.
enum class ChordType : uint8_t
{
    single = 0,
    triad,   // 1 3 5
    seventh, // 1 3 5 7
    ninth,   // 1 3 5 7 9
    sus2,    // 1 2 5
    sus4,    // 1 4 5
    power,   // 1 5
    quartal, // stacked 4ths
    // Two notes (dyads), the second this many scale steps up: a third, a
    // fourth, a ninth, an eleventh (Power is the fifth). Added after the
    // others so saved sets keep their chords.
    dyad3,  // 1 3
    dyad4,  // 1 4
    dyad9,  // 1 9
    dyad11, // 1 11
    // Jazz: extended chords, and voicings of the 7th chord (added after the
    // others so saved sets keep their chords).
    eleventh,   // 1 3 5 7 9 11
    thirteenth, // 1 3 5 7 9 13
    sixNine,    // 1 3 5 6 9
    shell,      // 1 3 7
    rootless,   // 3 5 7 9 (the note played is the root left out)
    altered,    // 1 3 b7 #9 b13, in semitones whatever the scale
    dyad6,      // 1 6
    dyad10,     // 1 10 (a 3rd an octave up)
    count
};

const char* chordTypeName(ChordType t);
// Spread: a chord's notes moved apart by octaves, the lowest down and the
// highest up the most (outer notes `spread` octaves, inner ones less, a
// middle one staying), so the harmony stays and the voicing opens.
// Past Widest, jazz voicings: Drop 2 (the second voice from the top an
// octave down) and Drop 2+4 (the fourth too).
constexpr uint8_t kMaxSpread = 3;
constexpr uint8_t kSpreadDrop2 = 4;
constexpr uint8_t kSpreadDrop24 = 5;
constexpr uint8_t kSpreadCount = 6;
const char* chordSpreadName(uint8_t spread); // Close, Open, Wide, Widest, Drop 2, Drop 2+4
void spreadChord(uint8_t* notes, uint8_t count, uint8_t spread);
// Voice leading: a chord's notes moved, each by octaves, to the voicing
// nearest the last chord's (`from`): the lowest note stays where it is (the
// bass line is the channel's own); the others keep their pitch classes and go
// to the places that move the voices least in all (as the last chord's upper
// voices to these, one each, when they have as many). Kept within a fifth of
// where they were given, so the chords don't creep up or down.
void voiceLeadChord(const uint8_t* from, uint8_t fromCount, uint8_t* notes, uint8_t count);
// Scale steps above the note for each tone (the first 0 but for Rootless;
// Altered gives a 7th's, for arps).
uint8_t chordSteps(ChordType t, uint8_t* steps);
// A chord built in semitones rather than scale steps (Altered): its
// semitones above the note, how many; 0 for the others.
uint8_t chordSemitones(ChordType t, uint8_t* semis);

// A channel's melodic language, on its single notes (not a walking bass).
// Guide tones: the 3rd or 7th of the chord on each beat. Bebop: a chord
// tone on each beat, and the step before a beat a chromatic note leading
// into it (above or below). Stored in set files, so only add at the end.
enum class Language : uint8_t
{
    plain = 0,
    guide,
    bebop,
    count
};
const char* languageName(Language l);
// Phrasing: the channel plays so many bars, then rests so many (its line
// picking up where it left off), counted from Play. 0 is off.
constexpr uint8_t kPhraseCount = 8;
const char* phraseName(uint8_t phrase); // Off, 1+1, 2+1, 2+2, 3+1, 4+2, 4+4, 6+2
uint8_t phrasePlayBars(uint8_t phrase);
uint8_t phraseRestBars(uint8_t phrase);

// Which key a channel follows.
//   Generated modes: follow = the global key, offset = the global scale with
//   the root keyOffset semitones up, own = ownRoot and ownScale.
//   SEQ: own = the list exactly as entered; follow and offset move the list
//   from its home key to that key and snap stray notes into the scale.
enum class KeyMode : uint8_t
{
    follow = 0,
    offset,
    own,
    count
};

// Root 0-11 (C = 0) and a scale index from the stock scales.h table.
struct Key
{
    uint8_t root = 0;
    uint8_t scale = 1; // Minor
};

uint16_t divisionToMicroSteps(Division d);
const char* divisionName(Division d);
const char* noteModeName(NoteMode m);
uint8_t scaleCount();
const char* scaleName(uint8_t scale);
const char* rootName(uint8_t root);

// Euclidean pattern: true at index i if step i is a pulse, after rotation.
// Rotation shifts the pattern later in time (a pulse on step 0 moves to
// step `rotation`).
bool isPulse(uint8_t steps, uint8_t pulses, uint8_t rotation, uint8_t index);

// Rhythm settings. A change to steps, pulses, rotation, division or mode
// restarts the channel when it starts playing; note edits don't.
//
// The SEQ list is notes[0 .. noteCount-1] split into entries: bit i of
// tieMask set means note i is played together with note i - 1, so a chord
// entry is a run of tied notes. Entries play in order, one per pulse.
struct Rhythm
{
    uint8_t steps = 16;
    uint8_t pulses = 4;
    uint8_t rotation = 0;
    Division division = Division::d1_16;
    uint8_t noteCount = 1;
    uint8_t notes[kMaxNotes] = {60};
    uint16_t tieMask = 0;
    NoteDirection direction = NoteDirection::forward;
    NoteMode mode = NoteMode::seq;

    // The global key when the note list was last edited: what a following
    // SEQ channel transposes from.
    uint8_t homeRoot = 0;
    uint8_t homeScale = 1; // Minor

    // Steps changed by hand (the Pattern page's pads), bit per step: added
    // pulses and muted ones. Editing steps, pulses or rotation clears them.
    uint32_t forceOn = 0;
    uint32_t forceOff = 0;
};

// Whether step i plays: the Euclidean pattern with the hand changes.
bool stepIsPulse(const Rhythm& r, uint8_t i);

// Expression settings: how the channel's notes are played.
// Modulators. Each channel has four (A-D). A modulator's shape gives a value
// that's scaled by its amount and added to its destination; any number can
// share a destination, and they add up.
//
// Smooth shapes run on the bar grid from Play, one cycle per `rate`, offset
// by `phase`, and swing both ways around the setting (-1..+1):
//   sine, triangle, sawUp, sawDown, square
//   smoothRandom - glides to a new random level each cycle
//   drift        - wanders: each cycle's level is a small random step from
//                  the last, glided to, so it never quite repeats
//   randomSteps  - a new random level each cycle, held
// Euclidean shapes use the modulator's own rhythm (steps, pulses, rotation,
// division, auto-rotation every few bars) and only push one way (0..1):
//   euclidAccent   - full on pulses, nothing between
//   euclidEnvelope - jumps on a pulse, then falls away over `length` steps
//   euclidRandom   - a new random level on each pulse, held
// A modulator can also drive another one on the same channel (`target`):
// its depth (modAmount: 0 to twice the amount set) or its speed (modRate:
// half to twice as fast).
//
// Stored in set files, so only add at the end of these enums.
enum class ModDest : uint8_t
{
    off = 0,
    velocity,
    gate,
    chance,
    pitch, // amount -100..+100 = -24..+24 semitones
    cc,    // sent on the channel's MIDI channel; see Engine::updateMods
    modAmount,
    modRate,
    finePitch, // pitch bend, MIDI: amount -100..+100% of the synth's bend range
    count
};

enum class ModShape : uint8_t
{
    euclidAccent = 0,
    euclidEnvelope,
    euclidRandom,
    sine,
    triangle,
    square,
    randomSteps,
    sawUp,
    sawDown,
    smoothRandom,
    drift,
    count
};

// Cycle lengths for the smooth shapes: on the bar grid, or free running
// (Hz, from the clock, whatever the tempo).
enum class ModRate : uint8_t
{
    r1_16 = 0,
    r1_8,
    r1_4,
    r1_2,
    bar1,
    bar2,
    bar4,
    bar8,
    bar16,
    bar32,
    bar64,
    hz0_05,
    hz0_1,
    hz0_2,
    hz0_5,
    hz1,
    hz2,
    hz3,
    hz5,
    hz8,
    hz12,
    count
};

struct Mod
{
    ModDest dest = ModDest::off;
    ModShape shape = ModShape::sine;
    int8_t amount = 50; // -100..+100
    ModRate rate = ModRate::bar1;
    uint8_t phase = 0;  // percent of a cycle, 0-99
    uint8_t target = 0; // modulator 0-3 for modAmount / modRate
    // Euclidean shapes:
    uint8_t steps = 16;
    uint8_t pulses = 4;
    uint8_t rotation = 0;
    Division division = Division::d1_16;
    uint8_t autoRotate = 0; // bars between rotations: 0 (off), 1, 2, 4 or 8
    uint8_t length = 4;     // euclidEnvelope: decay, in its steps
    uint8_t cc = 74;        // MIDI CC number for ModDest::cc
    // Fine pitch and CC: after each new note, nothing for `delay`, then a
    // fade up to the full amount over `fade` (indexes into modTimeMs; 0 =
    // none), as a synth's vibrato delay.
    uint8_t delay = 0;
    uint8_t fade = 0;
};

constexpr uint8_t kModTimeCount = 16;
uint16_t modTimeMs(uint8_t index);

constexpr int kModsPerChannel = 4;

const char* modDestName(ModDest d);
const char* modShapeName(ModShape s);
const char* modRateName(ModRate r);
uint32_t modRateToMicroSteps(ModRate r); // synced rates
bool isFreeRate(ModRate r);
uint32_t modRateCentiHz(ModRate r); // free rates, in 1/100 Hz
bool isEuclidShape(ModShape s);
// The rate nearest to a period, in micro-steps (for older set files).
ModRate modRateNearest(uint32_t microSteps);

// Shift: a hand-drawn lane of transpositions over whatever the channel
// plays. Per step, the lane follows the channel's step grid (so a lane of a
// different length drifts against the rhythm); per pulse, each note takes
// the next value. Scale steps move notes within the channel's key. Stored in
// set files, so only add at the end of these enums.
enum class ShiftAdvance : uint8_t
{
    perStep = 0,
    perPulse,
    perCycle, // once each time the rhythm comes round to its first step
    count
};

enum class ShiftUnits : uint8_t
{
    semitones = 0,
    scaleSteps,
    count
};

constexpr int kShiftSteps = 32;
constexpr int kMaxShift = 24;

struct Shift
{
    bool on = false;
    uint8_t length = 16; // 1-32
    ShiftAdvance advance = ShiftAdvance::perStep;
    ShiftUnits units = ShiftUnits::semitones;
    int8_t step[kShiftSteps] = {};
};

// More Shift lanes, beside the pitch one: each step sets the channel's
// mode, division, note order (SEQ, scales and arps), chord, sample instrument (sampler
// output; 0-based), pulses (that cycle's, in the rhythm's steps; more than
// the steps play every step) or grace notes (a Grace, before the note) for
// the notes it applies to, or is kLaneNone (the channel's own setting). Each lane has its own length and
// advance; division and pulses lanes only change per cycle, so a cycle keeps
// one step length and one rhythm. Stored in set files, so only add at the end.
enum class LaneKind : uint8_t
{
    mode = 0,
    division,
    order,
    chord,
    sample,
    pulses,
    grace,
    // Transposition over the notes: down an octave, a 5th, a 4th, none, up
    // a 4th, a 5th, an octave (laneTransposeSemitones), low to high.
    transpose,
    count
};
constexpr int8_t laneTransposeSemitones(int8_t v)
{
    return v == 0 ? -12 : v == 1 ? -7 : v == 2 ? -5 : v == 4 ? 5 : v == 5 ? 7 : v == 6 ? 12 : 0;
}
constexpr int kLaneKinds = static_cast<int>(LaneKind::count);
constexpr int8_t kLaneNone = -1;

struct Lane
{
    bool on = false;
    uint8_t length = 4; // 1-32
    ShiftAdvance advance = ShiftAdvance::perCycle;
    int8_t step[kShiftSteps];
    Lane()
    {
        for (int8_t& v : step)
            v = kLaneNone;
    }
};

// Grace notes: quick notes into the note a pulse plays, on the beat, the
// note itself coming in after them (kGraceMicroSteps each). Steps are scale
// steps in the channel's key, from the top note of a chord (the melody);
// Lead is a semitone below. Softer than the note. On a one-shot sample
// they're the same sound again: a flam, or a drag. Stored in set files, so
// only add at the end.
enum class Grace : uint8_t
{
    up1 = 0, // the step above
    down1,   // the step below
    lead,    // a semitone below
    up2,     // two steps down into it
    down2,   // two steps up into it
    up3,     // three
    down3,
    mordent, // the note, the step above, the note
    turn,    // above, the note, below, the note
    flam,    // the note itself, quickly first
    count
};
constexpr int kMaxGraceNotes = 3;
constexpr uint8_t kGraceMicroSteps = 8; // a grace note's length (a 1/96: about 25 ms at 100 bpm)
// A grace's notes, as scale steps from the note (semitones for Lead); how many.
uint8_t graceSteps(Grace g, int8_t* steps);
const char* graceName(Grace g); // long name, for help lines

// How many values a lane's steps can take (besides none).
uint8_t laneValueCount(LaneKind k);
// A step's value, short enough for a grid cell ("-" for none).
const char* laneValueName(LaneKind k, int8_t value);

// Stored in set files, so only add at the end.
enum class ChannelOutput : uint8_t
{
    midi = 0,
    sampler,
    count
};
constexpr uint8_t kSampleInstruments = 48;

struct Expression
{
    bool enabled = false;
    bool muted = false;
    uint8_t midiChannel = 1; // 1-16
    uint8_t velocity = 100;  // 1-127
    uint8_t gate = 50;       // 1-100: percent of a step; 101-170: 110-800%; 171: legato (see gatePercentOf)
    uint8_t probability = 100; // percent, 0-100

    // Key. Generated modes and SEQ each have their own key mode, so
    // switching Mode doesn't change how a channel follows the key.
    KeyMode keyMode = KeyMode::follow; // generated modes
    KeyMode seqKeyMode = KeyMode::follow; // SEQ (new lists follow the master key)
    uint8_t keyOffset = 7; // semitones, 1-11 (KeyMode::offset, both)
    uint8_t ownRoot = 0;   // 0-11 (KeyMode::own, generated)
    uint8_t ownScale = 2;  // Major (KeyMode::own, generated)
    uint8_t octave = 3;    // lowest octave, Tracker numbering (C3 = note 36)
    uint8_t range = 2;     // octaves, 1-4
    int8_t transpose = 0;  // semitones, -24 to +24, every mode, after the key

    // Chords, every mode. Arps use the chord's tones (Single counts as a
    // triad) and ignore chordChance.
    ChordType chord = ChordType::single;
    uint8_t chordChance = 100; // percent of pulses that play the chord
    uint8_t chordSpread = 0;   // 0 close .. kMaxSpread: its notes apart by octaves; then the drops
    bool voiceLead = false;    // each chord voiced nearest the last (voiceLeadChord)
    uint8_t role = 0;          // ChannelRole: what the channel is for (a label: never staged)

    // Groove. Avoid: a channel (1-8, 0 none) whose pulses this one rests on,
    // so a bass and a kick make one line. Swing (0-7): every second step
    // later, up to half a step. Lay back (0-7): every step that many
    // micro-steps late. Ghost pulses (0-31): a second, quiet Euclidean
    // pattern on the rests, replaying the last notes softly.
    uint8_t avoid = 0;
    uint8_t swing = 0;
    uint8_t layBack = 0;
    uint8_t ghostPulses = 0;

    // Where the notes go: MIDI (the channel's MIDI channel), or the
    // project's sample instrument on the audio track of the same number. A
    // track plays one note at a time, so a chord plays its first note.
    ChannelOutput output = ChannelOutput::midi;
    uint8_t instrument = 0; // 0-based sample instrument

    Language language = Language::plain;
    uint8_t phrase = 0; // 0 off, else play/rest bars (phraseName)

    Mod mod[kModsPerChannel];
    Shift shift;
    Lane lanes[kLaneKinds]; // by LaneKind
};

// SEQ list entries.
uint8_t entryCount(const Rhythm& r);
uint8_t entryStart(const Rhythm& r, uint8_t entry);
uint8_t entryLength(const Rhythm& r, uint8_t entry);

constexpr int kMaxTranspose = 24;

// When committed changes start playing. Stored in set files, so the
// values must not change.
enum class Launch : uint8_t
{
    bar = 0,
    beat,
    twoBars,
    fourBars,
    count
};

// Channel names, shown on the screen keys. 0 is no name ("Ch 1"). Stored in
// set files by index, so only add names at the end.
uint8_t channelNameCount();
const char* channelName(uint8_t index); // nullptr for 0

uint16_t launchToMicroSteps(Launch l);
const char* launchName(Launch l);

// A note the engine played, for freezing. Time is in micro-steps since Play.
struct NoteEvent
{
    uint32_t time;
    uint16_t gate; // micro-steps
    uint8_t channel; // engine channel 0-7
    uint8_t note;
    uint8_t velocity;
    uint8_t midiChannel;
};

// Freeze length, saved with sets.
enum class FreezeLength : uint8_t
{
    fourBars = 0,
    oneBar,
    twoBars,
    eightBars,
    count
};
uint8_t freezeLengthBars(FreezeLength f);

// Gate values: 1-100 are percent of a step, 101-170 are 110% to 800% (in
// 10% steps: a note can last up to 8 steps), and kGateLegato holds each
// note until the next pulse plays (overlapping it, for legato and slides).
constexpr uint8_t kGateLegato = 171;
constexpr int gatePercentOf(uint8_t v)
{
    return v <= 100 ? v : (v >= kGateLegato ? 0 : 100 + (v - 100) * 10);
}

struct Output
{
    void (*noteOn)(uint8_t note, uint8_t velocity, uint8_t channel) = nullptr;
    void (*noteOff)(uint8_t note, uint8_t channel) = nullptr;
    // Sampler output: a note on channel ch's audio track, and its end.
    void (*sampleOn)(uint8_t ch, uint8_t instrument, uint8_t note, uint8_t velocity) = nullptr;
    void (*sampleOff)(uint8_t ch) = nullptr;
    void (*controlChange)(uint8_t cc, uint8_t value, uint8_t channel) = nullptr;
    // -8192..8191, 0 = none.
    void (*pitchBend)(int16_t value, uint8_t channel) = nullptr;
    // Returns a value in [0, 100).
    uint8_t (*randomPercent)() = nullptr;
    // Returns a value in [0, n).
    uint8_t (*randomBelow)(uint8_t n) = nullptr;
    // Milliseconds, for the free-running modulator rates.
    uint32_t (*millis)() = nullptr;
    void (*lock)() = nullptr;
    void (*unlock)() = nullptr;
};

// What a channel is for (Expression::role): the screens set channels up by
// it and mute them by it. Stored in set files (3 bits), so only add at the end.
enum class ChannelRole : uint8_t
{
    none = 0,
    bed,
    bass,
    melody,
    drums,
    count
};
const char* channelRoleName(ChannelRole r); // None, Bed, Bass, Melody, Drums

// What happens to notes still sounding when the key changes (Engine::
// setHeldNotes). Stored in set files (0 the default), so only add at the end.
enum class HeldNotes : uint8_t
{
    releaseClashing = 0,
    keep,
    releaseAll,
    count
};

// Progressions (the Perform page's Progression): a list of chords, each a
// root (semitones above the master key's root when the progression starts),
// a scale (scales.h) and a length in beats. Playing one sets the master key
// to each in turn, on its beat (not the launch point), round and round.
constexpr int kProgSlots = 16;
constexpr int kProgNameLength = 16;
struct ProgSlot
{
    uint8_t root = 0;  // 0-11 above the progression's home root
    uint8_t scale = 2; // scales.h, major to start
    uint8_t beats = 4; // 1-16
};
struct Progression
{
    char name[kProgNameLength] = {};
    uint8_t count = 0; // slots used, 0-16 (0: an empty user one)
    uint8_t kept = 0;  // slots holding chords, past count too (not saved)
    // A key change: plays through once, and when its last chord comes the
    // master key stays there (no longer progressing) instead of going round.
    bool once = false;
    ProgSlot slot[kProgSlots];
};
// How a progression moves the channels (Follow and Offset ones; Own ones
// keep their key): Transpose moves each line to the chord's root; Smooth
// keeps lines where they are, a single note moving to the nearest note of
// the chord's scale and a chord's voices to the nearest chord tones; Chord
// tones puts every note on the nearest chord tone. Arps always follow the
// chord's root. Stored in set files, so only add at the end.
enum class ProgVoicing : uint8_t
{
    transpose = 0,
    smooth,
    chordTones,
    count
};

// The built-in ones, modelled on solo piano improvising.
uint8_t progressionPresetCount();
const Progression& progressionPreset(uint8_t i);
// Key changes (once set), in the manner of Keith Jarrett's solo concerts:
// long vamps, modal colour, gospel plagal motion, moves through a shared
// pedal or scale. Each ends in the new key, and stays there.
uint8_t keyChangeCount();
const Progression& keyChange(uint8_t i);
// A short chord name for a slot in a key: "Am", "G7", "Ddor"...
void progressionChordName(const ProgSlot& s, uint8_t homeRoot, char* out, size_t length);
// How a progression sits in a key: each chord's scale against the key's
// notes. Fits: every chord's scale in the key. Borrows: its first chord's
// root, 3rd and 5th in the key, some notes from outside along the way.
// Elsewhere: its first chord isn't, so the key changes audibly as it starts.
enum class ProgFitKind : uint8_t
{
    fits = 0,
    borrows,
    elsewhere
};
struct ProgFit
{
    ProgFitKind kind = ProgFitKind::fits;
    uint16_t outside = 0;  // pitch classes (bit per note, C = bit 0) it brings from outside the key
    uint16_t firstOut = 0; // its first chord's root, 3rd and 5th outside the key
    Key first, last;       // its first and last chords' keys
};
ProgFit progressionFit(const Progression& p, const Key& home);
// Pitch classes spelt from a key's root, space-separated: the flat 2nd, 3rd,
// 6th and 7th as flats (borrowed notes mostly are: "Bb Eb"), the rest as
// sharps (a raised 4th: F#).
void spellNotes(uint16_t mask, uint8_t root, char* out, size_t length);

// User progressions: kUserProgs of them, kept in a file (euclidSets.h).
constexpr int kUserProgs = 4;

class Engine
{
  public:
    void init(const Output& out);

    // Freeze (the Perform page): everything holds where it is, the notes
    // sounding stay on and nothing moves on (the sequencer stops calling
    // onMicroStep, so the clock pauses too; see setFreezeMask). Each
    // channel's next notes, as many as the reach (1-4), are worked out on
    // scratch (a copy of the engine run on). setMorph slides each channel
    // from the notes it held towards those, 1000 a note: a single MIDI note
    // glides with pitch bend (in steps of bendRange semitones, re-striking
    // past it), chords and sampler channels move a voice at a time, the
    // nearest first. unfreeze lands on the nearest notes on the way and
    // carries on from there, as if their pulse had just played.
    void freeze(Engine& scratch);
    void setMorph(int amount); // 0 (as held) .. 1000 a note ahead
    int getMorph() const { return morphAmount; }
    // A mode every channel plays in for now (the Perform page's Walk, Arp
    // and Scale keys, held), from its next pulse; -1 for each its own. A
    // channel coming into it starts from the note nearest its last one.
    void setModeOverride(int8_t mode) { modeOverride = mode < -1 || mode >= static_cast<int8_t>(NoteMode::count) ? -1 : mode; }
    // Which channels the mode override, the chord override and the pulse
    // boost reach (bit per channel; all by default).
    void setOverrideMasks(uint8_t mode, uint8_t chord, uint8_t pulses)
    {
        modeMask = mode;
        chordMask = chord;
        boostMask = pulses;
    }
    int8_t getModeOverride() const { return modeOverride; }
    // Freeze's move: glide there (a single MIDI note bends, chords a voice
    // at a time), or jump: the notes change as the wheel passes halfway.
    void setMorphJump(bool jump) { morphJump = jump; }
    bool getMorphJump() const { return morphJump; }
    // The Perform page's Chord: every channel's single notes get this chord
    // (every time, whatever its chance), turned the inversion over (+n:
    // the lowest n tones up an octave, -n: the highest down); -1 for none.
    void setChordOverride(int8_t chord) { chordOverride = chord < -1 || chord >= static_cast<int8_t>(ChordType::count) ? -1 : chord; }
    int8_t getChordOverride() const { return chordOverride; }
    void setChordInversion(int8_t n) { chordInversion = n < -kMaxInversion ? -kMaxInversion : (n > kMaxInversion ? kMaxInversion : n); }
    int8_t getChordInversion() const { return chordInversion; }
    // The Perform page's chord spread, over the channels' (-1: theirs).
    void setChordSpreadOverride(int8_t s)
    {
        chordSpreadOverride = s < -1 ? -1 : (s >= kSpreadCount ? static_cast<int8_t>(kSpreadCount - 1) : s);
    }
    int8_t getChordSpreadOverride() const { return chordSpreadOverride; }
    static constexpr int8_t kMaxInversion = 8;
    // The Perform page's Pulses: this many more pulses on every channel (up
    // to its steps), from its next step.
    void setPulseBoost(uint8_t n) { pulseBoost = n > kMaxSteps ? kMaxSteps : n; }
    uint8_t getPulseBoost() const { return pulseBoost; }
    // The Pulses tool's Range: the same channels' range this many octaves
    // wider (0-3; up to 4 octaves in all), from their next note.
    void setRangeLift(uint8_t octaves) { rangeLift = octaves > 3 ? 3 : octaves; }
    // Speed, for now (a performance key held): the channels in `mask` step
    // faster or slower than their division (kSpeed*), from their next step;
    // kSpeedOff puts them back, in step with the bar as if they'd never
    // changed.
    static constexpr int8_t kSpeedOff = 0, kSpeedDouble = 1, kSpeedHalf = 2, kSpeedQuadruple = 3, kSpeedTriplets = 4;
    void setSpeedOverride(int8_t speed, uint8_t mask);
    int8_t getSpeedOverride() const { return speedOverride; }
    // Transposition, for now: the channels in `mask` this many semitones
    // up (or down), from their next pulse; 0 for none.
    void setTransposeOverride(int8_t semitones, uint8_t mask)
    {
        transposeMask = mask;
        transposeOverride = semitones < -24 ? -24 : (semitones > 24 ? 24 : semitones);
    }
    int8_t getTransposeOverride() const { return transposeOverride; }
    uint8_t getRangeLift() const { return rangeLift; }
    // The Perform page's Heat: the channels in heatMask build, over
    // heatBeats beats of the clock, toward hot (dir 1: louder, shorter,
    // wider, busier) or cool (dir -1: softer, longer, narrower, sparser,
    // fewer notes by chance). 0 is off: back as they were at once. A change
    // of direction builds again from nothing. Their settings aren't touched.
    void setHeat(int8_t dir)
    {
        dir = dir > 0 ? 1 : (dir < 0 ? -1 : 0);
        if (dir != heatDir)
            heatTicks = 0;
        heatDir = dir;
    }
    int8_t getHeat() const { return heatDir; }
    void setHeatMask(uint8_t mask) { heatMask = mask; }
    void setHeatBeats(uint8_t beats) { heatBeats = beats < 1 ? 1 : (beats > 64 ? 64 : beats); }
    uint8_t getHeatBeats() const { return heatBeats; }
    int getHeatLevel() const; // 0..1000: how far it has built
    // Heat's harmony (on by default): as Heat builds, chords extend (triads
    // to 7ths, 7ths to 9ths, then 13ths), single notes take guide tones then
    // bebop's chromatic approaches, a walking bass walks chromatically, and
    // past two thirds the dominants (Mixolydian, Altered, Phrygian dominant)
    // get their tritone substitute. Cool plays plainer: triads, guide tones.
    // Off: Heat only moves velocity, length, density and range.
    void setHeatHarmony(bool on) { heatHarmony = on; }
    bool getHeatHarmony() const { return heatHarmony; }
    // Freeze's octaves on top: while frozen, each held MIDI note also an
    // octave (1) or two (2) up, softer (not on a note already sounding).
    void setFreezeOctaves(uint8_t n);
    uint8_t getFreezeOctaves() const { return freezeOctaves; }
    // Progression: plays p from its first chord (home: the master key now,
    // put back by stopProgression). Ticks on the beat while running;
    // setProgression swaps the chords in while it plays (an edit).
    void startProgression(const Progression& p);
    void setProgression(const Progression& p);
    void stopProgression();
    void jumpProgression(uint8_t slot); // straight to that chord
    bool isProgressing() const { return progressing; }
    // Key changes that have landed (Progression::once): counts up each time,
    // for a screen to say so.
    uint16_t getKeyChangesLanded() const { return keyChangesLanded; }
    const Progression& getProgression() const { return progression; }
    void setProgressionVoicing(ProgVoicing v) { progVoicing = v < ProgVoicing::count ? v : ProgVoicing::smooth; }
    ProgVoicing getProgressionVoicing() const { return progVoicing; }
    // Pitch lanes off while a progression plays (it does the harmony).
    void setProgressionMutesLanes(bool mute) { progMutesLanes = mute; }
    bool getProgressionMutesLanes() const { return progMutesLanes; }
    // Notes still sounding when the key changes (a progression's next
    // chord, a key edit landing): released if they're out of the new key
    // (the default; common tones and pedals ring on), all released, or kept
    // to their gate. Not while Freeze holds them. Saved with a progression.
    void setHeldNotes(HeldNotes h) { heldNotes = h < HeldNotes::count ? h : HeldNotes::releaseClashing; }
    HeldNotes getHeldNotes() const { return heldNotes; }
    // From a set or scene: starts p (or stops the one playing, for none) at
    // the launch point, with the set's own changes (now, if stopped).
    void queueProgression(const Progression* p);
    uint8_t getProgressionSlot() const { return progSlot; }
    Key getProgressionHome() const { return progHome; }
    void setMorphReach(uint8_t notes) { morphReach = notes < 1 ? 1 : (notes > kMorphSteps ? kMorphSteps : notes); }
    uint8_t getMorphReach() const { return morphReach; }
    void unfreeze();
    bool isFrozen() const { return frozen; }
    // Which channels Freeze holds (bit per channel; all by default). The
    // others play on, and so does the clock; it pauses only when every
    // channel playing is held. Held channels keep their place in the
    // rhythm, so they come back in time.
    void setFreezeMask(uint8_t mask) { freezeMask = mask; }
    uint8_t getFreezeMask() const { return freezeMask; }
    bool isChannelFrozen(int ch) const { return frozen && (frozenChannels & (1u << ch)) != 0; }
    bool isClockHeld() const { return frozen && clockHeld; }
    void setBendRange(uint8_t semitones) { bendRange = semitones < 1 ? 1 : (semitones > 48 ? 48 : semitones); }
    uint8_t getBendRange() const { return bendRange; }
    // The notes a channel held and its next ones (0 if none), for the screen.
    uint8_t getHeldNotes(int ch, uint8_t* notes) const;
    uint8_t getNextNotesFor(int ch, uint8_t* notes) const;
    // Where the morph has a channel: the nearest of its notes on the way
    // (0 = as held) of how many there are after the held ones (0: none).
    uint8_t getMorphStep(int ch, uint8_t* stepCount) const;
    // The notes at a step of the way (0 = as held).
    uint8_t getMorphNotes(int ch, uint8_t step, uint8_t* notes) const;

    // Transport, called from the sequencer.
    void start();
    void stop();
    void onMicroStep();

    //--------------------------------------------------------------------------
    // Main-loop API

    // Staged settings: what the screen shows and edits.
    Rhythm getRhythm(int ch) const;
    Expression getExpression(int ch) const;
    Key getGlobalKey() const { return globalStaged; }
    // The key to save: a progression playing changes the key, not the set's.
    Key getSavedGlobalKey() const { return progressing ? progHome : globalStaged; }
    // The key a channel plays in, from its staged settings. For a SEQ
    // channel set to Own it's the list's home key.
    Key getChannelKey(int ch) const;

    // Committed settings (playing, or waiting for the launch point).
    Rhythm getLiveRhythm(int ch) const;
    Expression getLiveExpression(int ch) const;
    Key getLiveGlobalKey() const { return globalDirty ? globalPending : globalActive; }

    // What is playing right now.
    Rhythm getActiveRhythm(int ch) const;
    Key getActiveGlobalKey() const { return globalActive; }

    // Edits. They change the staged settings; see the file comment for when
    // they're heard.
    void setRhythm(int ch, const Rhythm& r);
    void setExpression(int ch, const Expression& e);
    void setSteps(int ch, uint8_t steps);
    void setPulses(int ch, uint8_t pulses);
    void setRotation(int ch, uint8_t rotation);
    // A step by hand: a pulse is muted, a rest becomes a pulse, and a
    // changed step goes back to the pattern.
    void toggleStep(int ch, uint8_t step);
    void setDivision(int ch, Division d);
    void setMode(int ch, NoteMode m);
    void setNotes(int ch, const uint8_t* notes, uint8_t count, uint16_t tieMask = 0);
    void setDirection(int ch, NoteDirection d);
    void setEnabled(int ch, bool enabled);
    void setMidiChannel(int ch, uint8_t midiChannel);
    void setVelocity(int ch, uint8_t velocity);
    void setGate(int ch, uint8_t gate);
    void setProbability(int ch, uint8_t probability);
    void setGlobalKey(const Key& k);

    // Mute bypasses staging: it's a performance control.
    void setMuted(int ch, bool muted);
    // A mute that changes at the next launch point (or now, while stopped),
    // for loading sets and scenes in time with everything else.
    void setMutedAtLaunch(int ch, bool muted);
    // What the channel is for. A label, so never staged.
    void setRole(int ch, ChannelRole r);
    ChannelRole getRole(int ch) const;

    // A channel's name (channelName() index). Just a label: never staged.
    uint8_t getName(int ch) const;
    void setName(int ch, uint8_t index); // also clears a text name
    // A name of its own (a synth patch's, say), which shows instead of the
    // list's. Empty for none.
    static constexpr int kTextNameLength = 10;
    const char* getTextName(int ch) const;
    void setTextName(int ch, const char* text);
    // What the channel is called: its text name, the list name, or nullptr.
    const char* getNameShown(int ch) const;

    // While true, every edit is committed as it's made (Shift held).
    void setImmediate(bool immediate) { immediateEdits = immediate; }

    // Staged edits that haven't been committed.
    bool hasStagedChange(int ch) const;
    bool hasStagedGlobalKey() const;
    bool hasAnyStagedChange() const;

    // Sends staged settings to play from the next launch point.
    void commit(int ch);
    void commitAll(); // all channels and the global key

    // Committed changes waiting for the launch point.
    bool hasPendingChange(int ch) const;
    bool hasPendingGlobalKey() const { return globalDirty; }

    Launch getLaunch() const { return launch; }
    void setLaunch(Launch l);

    FreezeLength getFreezeLength() const { return freezeLength; }
    void setFreezeLength(FreezeLength f);

    // Whether the engine's notes are heard (and captured). The engine keeps
    // running either way, so turning it back on lands in time.
    bool isOutputEnabled() const { return outputEnabled; }
    void setOutputEnabled(bool enabled);
    // Layer: play the live engine over Pattern and Song playback too.
    // Saved with sets.
    bool getLayer() const { return layer; }
    void setLayer(bool on);

    //--------------------------------------------------------------------------
    // Capture: every note played since Play is kept in a ring buffer (the
    // newest `capacity` notes) so it can be frozen into a pattern.
    void setCaptureBuffer(NoteEvent* buffer, uint32_t capacity);
    uint32_t getPlayTime() const { return playTime; } // micro-steps since Play
    // Notes are numbered from 0 since Play; the oldest still kept is
    // captureFirst(), and captureEnd() is one past the newest.
    uint32_t captureFirst() const;
    uint32_t captureEnd() const { return captureCount; }
    const NoteEvent& captureAt(uint32_t index) const { return captureBuffer[index % captureCapacity]; }
    // How long a channel's output takes to repeat with its current
    // settings, in micro-steps, assuming nothing random is involved (the
    // freeze checks that against what was actually played). 0 if unknown.
    uint32_t repeatLength(int ch) const;

    // A modulator's value right now (-1000..1000; Euclidean shapes 0..1000)
    // and where its rhythm is, for the screen.
    int16_t getModValue(int ch, int mod) const;
    // What a modulator puts out now, -1000..1000: its value by its amount
    // (after other modulators' depth) and its delay and fade. For a host
    // applying CC modulators itself, at its own rate.
    int16_t getModOutput(int ch, int mod) const;
    // The modulator as playing (not as staged).
    const Mod& getLiveMod(int ch, int mod) const;
    uint8_t getModStep(int ch, int mod) const;
    uint8_t getModRotation(int ch, int mod) const; // including auto-rotation
    // The Shift step the channel last played (for the screen), or -1.
    int8_t getShiftStep(int ch) const;
    int8_t getLaneStep(int ch, LaneKind k) const; // the step used last, -1 for none
    int8_t getCyclePulses(int ch) const;          // a pulses lane's this cycle, -1 for none
    // The notes the channel played last (they stay until the next pulse that
    // plays), and how many; 0 before any.
    uint8_t getLastNotes(int ch, uint8_t* notes) const;
    // The Shift lane's pitch step playing now (semitones or scale steps, as
    // set), 0 if none; and a note moved by it, as the channel plays it.
    int8_t getShiftAmount(int ch) const;
    uint8_t shiftedNote(int ch, uint8_t note) const;
    uint32_t getNoteCount(int ch) const; // changes each time it plays
    // The notes a generated mode can play, low to high (the scale across the
    // range, or for arps the chord's tones), at most max; 0 for SEQ.
    uint8_t getNotePool(int ch, uint8_t* notes, uint8_t max) const;

    // Goes up on every settings change, for autosave and for screens that
    // need to notice changes made elsewhere (such as loading a set).
    uint32_t getChangeCount() const { return changeCount; }

    // Playback position, for the UI.
    bool isRunning() const { return running; }
    uint8_t getCurrentStep(int ch) const;
    // Index of the SEQ entry the next pulse will play.
    uint8_t getNextNoteIndex(int ch) const;
    uint32_t getBarMicroStep() const { return launchCounter % kMicroStepsPerBar; }

  private:
    struct Channel
    {
        Rhythm staged;
        Expression stagedExpr;

        Rhythm pending;
        Expression pendingExpr;
        bool pendingDirty = false;
        bool pendingMute = false; // pendingExpr.muted applies at the launch point

        Rhythm active;
        Expression expr;

        uint16_t microStepInStep = 0; // 0 .. stepLength-1
        uint8_t step = 0;             // 0 .. active.steps-1
        uint8_t noteIndex = 0;
        int8_t pingPongDir = 1;
        uint32_t shiftCounter = 0; // Shift steps advanced since the channel started
        int8_t shiftPlayed = -1;   // Shift step used last, for the screen
        uint8_t shiftIndex = 0;    // the Shift step in use (per cycle: all cycle long)
        uint32_t laneCounter[kLaneKinds] = {};
        uint8_t laneIndex[kLaneKinds] = {};
        int8_t lanePlayed[kLaneKinds] = { -1, -1, -1, -1, -1, -1, -1, -1 };
        int16_t approach = -1;          // Bebop: the chord tone the last note led into
        int16_t walkNote = -1;          // a walking bass's last note
        uint32_t walkChord = 0xFFFFFFFF; // the chord it last started
        int8_t cyclePulses = -1; // this cycle's pulses (a pulses lane), -1 = the rhythm's
        int8_t overrideSeen = -1; // the mode override it last played in
        int16_t seedNote = -1;    // a generated mode starts nearest this, once
        int8_t overrideOctave = -1; // a SEQ channel's octave while overridden
        Division stepDivision = Division::d1_16; // this cycle's (a division lane)
        int16_t degree = 0; // position in the scale, generated modes
        int8_t degreeDir = 1;

        uint8_t openCount = 0; // notes sounding
        uint8_t openNotes[kMaxVoices] = {};
        uint8_t openMidiChannel = 1;
        uint8_t openVelocity = 100; // the last notes struck's
        uint8_t copyCount = 0;      // Freeze's octaves on top, sounding
        uint8_t copyNotes[kMaxVoices * 2] = {};
        uint8_t copyMidiChannel = 1;
        bool openSampler = false; // the open note is on the audio track
        uint8_t lastNotes[kMaxVoices] = {};
        uint8_t lastCount = 0;
        uint8_t leadNotes[kMaxVoices] = {}; // the last chord, as voiced (voice leading's from)
        uint8_t leadCount = 0;
        bool avoidHit = false; // the avoided channel starts a pulse with this step
        uint32_t notesPlayed = 0;
        uint16_t gateRemaining = 0;

        // Grace notes playing before a pulse's notes, and those notes,
        // waiting to be struck when they're done.
        uint8_t graceNotes[kMaxGraceNotes] = {};
        uint8_t graceCount = 0;    // 0: none playing
        uint8_t graceAt = 0;       // the one sounding
        uint8_t graceLeft = 0;     // micro-steps until the next
        uint8_t graceLength = 0;   // micro-steps each
        uint8_t graceVelocity = 0;
        bool graceSounding = false; // graceNotes[graceAt] is on
        bool graceSampler = false;
        uint8_t graceMidiChannel = 1;
        struct Strike
        {
            uint8_t notes[kMaxVoices] = {};
            uint8_t count = 0;
            uint8_t velocity = 100;
            uint16_t gate = 1;
            bool legato = false;
            uint8_t instrument = 0;
        } strike;
        bool strikePending = false;

        struct ModState
        {
            uint32_t phase = 0;   // smooth shapes: position in the cycle, 2^32 = one cycle
            uint32_t cycle = 0;   // smooth shapes: cycles completed
            uint32_t lastStep = 0xFFFFFFFFu; // Euclidean shapes: last step seen
            int16_t from = 0;     // random shapes: level at the start of the cycle
            int16_t to = 0;       // random shapes: level at the end of it
            int16_t value = 0;    // -1000..1000, updated every micro-step
            uint32_t lastMs = 0;  // free rates: the clock when last moved on
            bool timed = false;   // lastMs is set
        } modState[kModsPerChannel];
        int16_t lastBend = 0; // Fine pitch: the bend sent last
        uint32_t noteMs = 0;  // the clock at its last new note (mod delays)
        int16_t lastCc[kModsPerChannel] = { -1, -1, -1, -1 }; // last value sent, by first modulator of a CC
        int16_t modEffectiveAmount[kModsPerChannel] = {};     // amount after other modulators' depth
    };

    void lock() const;
    void unlock() const;
    void clampRhythm(Rhythm& r) const;
    Expression clampExpression(const Expression& e) const;
    void resetChannelPosition(Channel& c);
    void closeNote(Channel& c);
    void triggerStep(Channel& c);
    void strikeNotes(Channel& c, Channel::Strike s);
    void startGraces(Channel& c, Grace g, const Channel::Strike& s);
    void tickGraces(Channel& c);
    void endGraces(Channel& c, bool strike); // strike: the notes waiting play now
    uint8_t nextNotes(Channel& c, uint8_t* notes);
    uint8_t nextSeqNotes(Channel& c, uint8_t* notes);
    uint8_t nextGeneratedNotes(Channel& c, uint8_t* notes);
    bool rollChord(const Channel& c);
    int shiftNote(const Channel& c, int note, int8_t amount) const;
    int stepNote(const Channel& c, int note, int8_t amount, bool scaleSteps) const;
    uint8_t modRotationAt(const Mod& m, uint32_t t) const;
    void morphChannel(int ch, int amount);
    void setSounding(Channel& c, const uint8_t* notes, uint8_t count);
    void updateMods(Channel& c);
    void resetMods(Channel& c);
    int onsetLevel(const Channel& c, int k) const;
    int randomLevel(); // -1000..1000
    Key keyFor(const Expression& x, const Key& global) const;
    Key seqKeyFor(const Expression& x, const Rhythm& r, const Key& global) const;
    uint8_t seqNote(const Channel& c, uint8_t listNote) const;

    // After an edit to channel ch's staged settings; call with the lock held.
    void edited(int ch);
    void commitLocked(int ch, bool immediate);
    void commitGlobalLocked();
    void applyPending(Channel& c);

    Output out;
    Channel channels[kChannels];
    bool running = false;
    bool immediateEdits = false;
    Launch launch = Launch::bar;
    uint32_t launchCounter = 0; // micro-steps since start, wraps every 4 bars
    uint32_t changeCount = 0;   // main loop only
    FreezeLength freezeLength = FreezeLength::fourBars;
    bool outputEnabled = true;
    bool layer = false;

    uint32_t playTime = 0;
    NoteEvent* captureBuffer = nullptr;
    uint32_t captureCapacity = 0;
    volatile uint32_t captureCount = 0;

    uint8_t names[kChannels] = {};
    char textNames[kChannels][kTextNameLength + 1] = {};

    Key globalStaged;
    Key globalPending;
    Key globalActive;
    bool globalDirty = false;

    // Freeze and morph.
    static constexpr int kMorphSteps = 4; // notes ahead at most
    struct MorphStep
    {
        uint8_t notes[kMaxVoices] = {};
        uint8_t count = 0;
        // The channel's note choosing just after this step's pulse.
        uint8_t noteIndex = 0;
        int8_t pingPongDir = 1;
        int8_t degreeDir = 1;
        int16_t degree = 0;
    };
    struct Morph
    {
        MorphStep way[kMorphSteps + 1]; // [0]: as held
        uint8_t steps = 0;              // after the held notes
        int16_t bend = 0;               // last bend sent
    };
    void morphBetween(int ch, const MorphStep& a, const MorphStep& b, int amount);
    Morph morph[kChannels];
    bool frozen = false;
    uint8_t freezeMask = 0xFF;
    uint8_t frozenChannels = 0; // this freeze's
    bool clockHeld = false;
    int morphAmount = 0;
    uint8_t morphReach = 3; // notes ahead Freeze goes to
    bool morphJump = false;
    volatile int8_t modeOverride = -1;
    bool progressing = false;
    uint16_t keyChangesLanded = 0;
    Progression progression;
    Key progHome;
    uint8_t progSlot = 0;
    uint8_t progBeatsLeft = 0;
    bool progSkipBeat = false; // started between beats: the next one doesn't count
    ProgVoicing progVoicing = ProgVoicing::smooth;
    bool progMutesLanes = false;
    HeldNotes heldNotes = HeldNotes::releaseClashing;
    Key heardKey;          // the key the held notes were played in
    void releaseHeld();    // the key changed: per heldNotes
    uint8_t pulsesStarting = 0; // channels whose step starting now is a pulse (Avoid)
    bool pulseStartsNow(const Channel& c) const;
    void playGhost(Channel& c);
    // A scale or arp run's next place (0..n-1) from i: up, or up and down,
    // turned round by the channel's note order (Back), bouncing (Pong) or
    // anywhere (Rand).
    int16_t advanceRun(Channel& c, int16_t i, int16_t n, bool upDown);
    uint8_t progQueued = 0; // 1: start progQueue at the launch point, 2: stop
    Progression progQueue;
    bool voicedFor(const Channel& c) const;
    void voiceNotes(const Channel& c, uint8_t* notes, uint8_t count) const;
    void applyProgSlotLocked();
    void startQueuedProgression(); // under the lock, or from the clock
    void progressionTick();
    volatile int8_t chordOverride = -1;
    volatile int8_t chordInversion = 0;
    volatile int8_t chordSpreadOverride = -1;
    volatile uint8_t pulseBoost = 0;
    volatile uint8_t modeMask = 0xFF;
    volatile uint8_t chordMask = 0xFF;
    volatile uint8_t boostMask = 0xFF;
    volatile uint8_t rangeLift = 0;
    volatile int8_t heatDir = 0;
    volatile uint8_t heatMask = 0xFF;
    volatile bool heatHarmony = true;
    volatile int8_t speedOverride = 0;
    volatile uint8_t speedMask = 0xFF;
    volatile int8_t transposeOverride = 0;
    volatile uint8_t transposeMask = 0xFF;
    uint16_t stepLength(const Channel& c) const; // its division's, at the speed override
    uint32_t progChanges = 0; // chords a progression has started
    int hotFor(const Channel& c) const;  // Heat's harmony on this channel: 0..1000
    int coolFor(const Channel& c) const; // Cool's
    ChordType heatedChord(const Channel& c, ChordType t) const;
    Key harmonyKey(const Channel& c, const Key& k) const; // a tritone sub, hot
    uint32_t untilChordChange(const Channel& c) const;    // from the step's start
    Key nextChordKey(const Channel& c) const;
    uint8_t walkBassNote(Channel& c, uint8_t* notes);
    void applyLanguage(Channel& c, uint8_t* notes, uint8_t count);
    uint8_t heatBeats = 16;
    uint32_t heatTicks = 0;
    uint8_t rangeFor(const Channel& c) const; // the channel's range, the Perform page's lift and heat in it
    uint8_t freezeOctaves = 0;
    void syncOctavesLocked(); // Freeze's octave copies to what's held now
    void tickChannel(Channel& c, bool launchPoint);
    uint8_t bendRange = 2;
};

void loadDemoDefaults(Engine& e);

// Note transformations on a channel's SEQ list (DeSantis, "Creating
// Variation 3"), a whole entry (a note, or tied notes: a chord) at a time,
// its shape kept: invert (upside down round the middle of its range, in the
// key), reverse, rotate (each pulse takes the entry before's notes; the
// rhythm stays), a scale step up or down. In the global key; staged like any
// note edit. Shared by the Tracker and the Pocket.
enum class NoteTransform : uint8_t
{
    invert = 0,
    reverse,
    rotate,
    stepUp,
    stepDown,
    count
};
const char* noteTransformName(NoteTransform t); // Invert, Reverse, Rotate, Up a step, Down a step
bool transformNotes(Engine& e, int ch, NoteTransform t);

} // namespace euclid

extern euclid::Engine euclidEngine;
