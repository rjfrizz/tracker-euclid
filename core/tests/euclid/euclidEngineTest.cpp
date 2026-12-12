// Host-side tests for the Euclidean engine. Not part of the firmware build.
//   c++ -std=c++17 -I core/source core/tests/euclid/euclidEngineTest.cpp \
//       core/source/euclid/euclidEngine.cpp -o /tmp/euclidTest && /tmp/euclidTest

#include "euclid/euclidEngine.h"
#include "scales.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <map>
#include <set>
#include <vector>

using namespace euclid;

struct Event
{
    bool on;
    uint32_t tick;
    uint8_t note, channel;
    uint8_t velocity = 0;
};

static std::vector<Event> events;
static uint32_t now = 0;
static int failures = 0;

static void onNote(uint8_t n, uint8_t v, uint8_t ch) { events.push_back({true, now, n, ch, v}); }
static void offNote(uint8_t n, uint8_t ch) { events.push_back({false, now, n, ch}); }
static uint8_t zeroPercent() { return 0; }
static uint8_t ninetyNine() { return 99; }
static uint8_t zeroBelow(uint8_t) { return 0; }

#define CHECK(cond)                                                                                \
    do                                                                                             \
    {                                                                                              \
        if (!(cond))                                                                               \
        {                                                                                          \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                            \
            failures++;                                                                            \
        }                                                                                          \
    } while (0)

static std::string patternString(uint8_t steps, uint8_t pulses, uint8_t rot)
{
    std::string s;
    for (uint8_t i = 0; i < steps; i++)
        s += isPulse(steps, pulses, rot, i) ? 'x' : '.';
    return s;
}

static Engine makeEngine(uint8_t (*pct)() = zeroPercent)
{
    Output o;
    o.noteOn = onNote;
    o.noteOff = offNote;
    o.randomPercent = pct;
    o.randomBelow = zeroBelow;
    Engine e;
    e.init(o);
    return e;
}

static void run(Engine& e, uint32_t ticks)
{
    for (uint32_t i = 0; i < ticks; i++)
    {
        e.onMicroStep();
        now++;
    }
}

static std::vector<uint32_t> onTicks(uint8_t channel)
{
    std::vector<uint32_t> t;
    for (auto& ev : events)
        if (ev.on && ev.channel == channel)
            t.push_back(ev.tick);
    return t;
}

static void reset()
{
    events.clear();
    now = 0;
}

static void testPatterns()
{
    CHECK(patternString(8, 3, 0) == "x..x..x.");
    CHECK(patternString(16, 4, 0) == "x...x...x...x...");
    CHECK(patternString(8, 3, 1) == ".x..x..x");
    CHECK(patternString(5, 0, 0) == ".....");
    CHECK(patternString(5, 5, 0) == "xxxxx");
    for (int s = 1; s <= kMaxSteps; s++)
        for (int p = 0; p <= s; p++)
        {
            int count = 0;
            for (int i = 0; i < s; i++)
                count += isPulse(s, p, 0, i);
            CHECK(count == p);
        }
}

static void testTimingAndGate()
{
    reset();
    Engine e = makeEngine();
    Rhythm r;
    r.steps = 16;
    r.pulses = 4;
    e.setRhythm(0, r);
    Expression x;
    x.enabled = true;
    x.midiChannel = 3;
    x.gate = 50;
    e.setExpression(0, x);

    e.start();
    run(e, kMicroStepsPerBar);
    auto on = onTicks(3);
    CHECK(on.size() == 4);
    CHECK(on.size() == 4 && on[0] == 0 && on[1] == 192 && on[2] == 384 && on[3] == 576);

    // Gate 50% of a 1/16 = 24 micro-steps.
    bool sawOff = false;
    for (auto& ev : events)
        if (!ev.on && ev.channel == 3)
        {
            CHECK(ev.tick == 24 || ev.tick == 216 || ev.tick == 408 || ev.tick == 600);
            sawOff = true;
        }
    CHECK(sawOff);

    e.stop();
    int ons = 0, offs = 0;
    for (auto& ev : events)
        (ev.on ? ons : offs)++;
    CHECK(ons == offs);
}

static void testFullGateReleasesBeforeNextNote()
{
    reset();
    Engine e = makeEngine();
    Rhythm r;
    r.steps = 4;
    r.pulses = 4;
    e.setRhythm(0, r);
    Expression x;
    x.enabled = true;
    x.gate = 100;
    e.setExpression(0, x);
    e.start();
    run(e, 48 * 3);
    // on, off, on, off, on: never two note-ons in a row.
    for (size_t i = 1; i < events.size(); i++)
        CHECK(events[i].on != events[i - 1].on);
    e.stop();
}

static void testBarQueuedChange()
{
    reset();
    Engine e = makeEngine();
    Rhythm r;
    r.steps = 16;
    r.pulses = 4;
    e.setRhythm(0, r);
    e.setEnabled(0, true);
    e.start();
    e.setImmediate(true); // edits below behave as with Shift held
    run(e, 100); // mid-bar
    e.setPulses(0, 8);
    CHECK(e.hasPendingChange(0));
    CHECK(e.getActiveRhythm(0).pulses == 4);
    CHECK(e.getRhythm(0).pulses == 8);
    run(e, kMicroStepsPerBar - 100); // to the end of bar 1
    CHECK(onTicks(1).size() == 4);
    run(e, 1); // first tick of bar 2 applies the change
    CHECK(!e.hasPendingChange(0));
    run(e, kMicroStepsPerBar - 1);
    CHECK(onTicks(1).size() == 4 + 8);
    e.stop();
}

static void testStoppedChangeAppliesImmediately()
{
    reset();
    Engine e = makeEngine();
    e.setPulses(0, 7);
    CHECK(!e.hasPendingChange(0));
    CHECK(e.getActiveRhythm(0).pulses == 7);
}

static void testNoteSequenceAndMute()
{
    reset();
    Engine e = makeEngine();
    Rhythm r;
    r.steps = 4;
    r.pulses = 4;
    r.noteCount = 3;
    r.notes[0] = 60;
    r.notes[1] = 62;
    r.notes[2] = 64;
    e.setRhythm(0, r);
    e.setEnabled(0, true);
    e.start();
    run(e, 48 * 2); // 60, 62
    e.setMuted(0, true);
    run(e, 48); // 64 is skipped but the sequence still advances
    e.setMuted(0, false);
    run(e, 48); // back to 60
    std::vector<uint8_t> notes;
    for (auto& ev : events)
        if (ev.on)
            notes.push_back(ev.note);
    CHECK((notes == std::vector<uint8_t>{60, 62, 60}));
    e.stop();
}

static void testProbabilityAndDisabled()
{
    reset();
    Engine e = makeEngine(ninetyNine);
    Rhythm r;
    r.steps = 4;
    r.pulses = 4;
    e.setRhythm(0, r);
    e.setRhythm(1, r);
    Expression x;
    x.enabled = true;
    x.probability = 50;
    e.setExpression(0, x); // roll 99 >= 50: never plays
    x.midiChannel = 2;
    x.enabled = false;
    e.setExpression(1, x);
    e.start();
    run(e, kMicroStepsPerBar);
    CHECK(events.empty());
    e.stop();
}

static void testDivisions()
{
    reset();
    Engine e = makeEngine();
    Rhythm r;
    r.steps = 3;
    r.pulses = 3;
    r.division = Division::d1_8T;
    e.setRhythm(0, r);
    e.setEnabled(0, true);
    e.start();
    run(e, 192); // one beat = three 1/8 triplets
    auto on = onTicks(1);
    CHECK((on == std::vector<uint32_t>{0, 64, 128}));
    e.stop();
}

static void testNoteEditsApplyImmediately()
{
    reset();
    Engine e = makeEngine();
    Rhythm r;
    r.steps = 4;
    r.pulses = 4;
    r.noteCount = 3;
    r.notes[0] = 60;
    r.notes[1] = 62;
    r.notes[2] = 64;
    e.setRhythm(0, r);
    e.setEnabled(0, true);
    e.start();
    e.setImmediate(true); // edits below behave as with Shift held
    run(e, 48 * 2); // 60, 62; the next note would be index 2
    CHECK(e.getNextNoteIndex(0) == 2);

    // Shorten the list mid-bar: no pending change, and the index wraps.
    const uint8_t two[] = {70, 72};
    e.setNotes(0, two, 2);
    CHECK(!e.hasPendingChange(0));
    CHECK(e.getActiveRhythm(0).noteCount == 2);
    CHECK(e.getNextNoteIndex(0) == 0);
    run(e, 48 * 2); // 70, 72

    e.setDirection(0, NoteDirection::backward);
    run(e, 48 * 2); // from index 0 going backward: 70, 72

    std::vector<uint8_t> notes;
    for (auto& ev : events)
        if (ev.on)
            notes.push_back(ev.note);
    CHECK((notes == std::vector<uint8_t>{60, 62, 70, 72, 70, 72}));
    e.stop();
}

static std::vector<uint8_t> playedNotes()
{
    std::vector<uint8_t> notes;
    for (auto& ev : events)
        if (ev.on)
            notes.push_back(ev.note);
    return notes;
}

// Every step a pulse, so each 1/16 plays one note.
static Engine makeGeneratedEngine(NoteMode mode, uint8_t (*below)(uint8_t) = zeroBelow)
{
    Output o;
    o.noteOn = onNote;
    o.noteOff = offNote;
    o.randomPercent = zeroPercent;
    o.randomBelow = below;
    Engine e;
    e.init(o);
    Rhythm r;
    r.steps = 4;
    r.pulses = 4;
    r.mode = mode;
    e.setRhythm(0, r);
    Expression x;
    x.enabled = true;
    x.octave = 3;
    x.range = 1;
    e.setExpression(0, x);
    return e;
}

static void testScaleUpInCMajor()
{
    reset();
    Engine e = makeGeneratedEngine(NoteMode::scaleUp);
    e.setGlobalKey(Key{0, 2}); // C major
    e.start();
    run(e, 48 * 8);
    CHECK((playedNotes() == std::vector<uint8_t>{36, 38, 40, 41, 43, 45, 47, 36}));
    e.stop();
}

static void testScaleUpDownAndOffsetKey()
{
    reset();
    Engine e = makeGeneratedEngine(NoteMode::scaleUpDown);
    Expression x = e.getExpression(0);
    x.keyMode = KeyMode::offset;
    x.keyOffset = 2; // D
    e.setExpression(0, x);
    e.setGlobalKey(Key{0, 17}); // C minor pentatonic -> D minor pentatonic
    e.start();
    run(e, 48 * 9);
    // D F G A C, then back down and up again.
    CHECK((playedNotes() == std::vector<uint8_t>{38, 41, 43, 45, 48, 45, 43, 41, 38}));
    e.stop();
}

static uint8_t lcgBelow(uint8_t n)
{
    static uint32_t s = 12345;
    s = s * 1103515245u + 12345u;
    return static_cast<uint8_t>((s >> 16) % n);
}

static bool inScale(uint8_t note, uint8_t root, uint8_t scale)
{
    return (scaleDef[scale] | 1u) & (1u << ((note + 12 - root) % 12));
}

static void testRandomAndWalkStayInKeyAndRange()
{
    for (NoteMode mode : {NoteMode::random, NoteMode::walk})
    {
        reset();
        Engine e = makeGeneratedEngine(mode, lcgBelow);
        Expression x = e.getExpression(0);
        x.keyMode = KeyMode::own;
        x.ownRoot = 9;   // A
        x.ownScale = 26; // Hirajoshi, 5 notes
        x.range = 2;
        e.setExpression(0, x);
        e.start();
        run(e, 48 * 200);
        auto notes = playedNotes();
        CHECK(notes.size() == 200);
        int lastDegree = -1;
        for (uint8_t n : notes)
        {
            CHECK(inScale(n, 9, 26));
            CHECK(n >= 36 + 9 && n < 36 + 9 + 24);
            if (mode == NoteMode::walk)
            {
                // Count scale notes between the lowest note and this one.
                int degree = 0;
                for (int k = 36 + 9; k < n; k++)
                    degree += inScale(static_cast<uint8_t>(k), 9, 26);
                if (lastDegree >= 0)
                    CHECK(degree - lastDegree <= 2 && lastDegree - degree <= 2);
                lastDegree = degree;
            }
        }
        e.stop();
    }
}

static void testGlobalKeyWaitsForBar()
{
    reset();
    Engine e = makeGeneratedEngine(NoteMode::scaleUp);
    e.setGlobalKey(Key{0, 2});
    e.start();
    e.setImmediate(true); // edits below behave as with Shift held
    run(e, 100);
    e.setGlobalKey(Key{7, 2}); // G major
    CHECK(e.hasPendingGlobalKey());
    CHECK(e.getActiveGlobalKey().root == 0);
    CHECK(e.getChannelKey(0).root == 7);
    run(e, kMicroStepsPerBar - 100);
    CHECK(e.getActiveGlobalKey().root == 0);
    run(e, 1);
    CHECK(!e.hasPendingGlobalKey());
    CHECK(e.getActiveGlobalKey().root == 7);
    e.stop();
}

static Engine makeFourOnTheFloor()
{
    Engine e = makeEngine();
    Rhythm r;
    r.steps = 16;
    r.pulses = 4;
    e.setRhythm(0, r);
    Expression x;
    x.enabled = true;
    x.velocity = 100;
    e.setExpression(0, x);
    return e;
}

static void testStagedChangesWaitForCommit()
{
    reset();
    Engine e = makeFourOnTheFloor();
    e.start();
    run(e, 100);

    e.setPulses(0, 8);
    e.setVelocity(0, 40);
    CHECK(e.hasStagedChange(0));
    CHECK(e.hasAnyStagedChange());
    CHECK(!e.hasPendingChange(0));
    CHECK(e.getRhythm(0).pulses == 8);     // the screen shows the staged value
    CHECK(e.getLiveRhythm(0).pulses == 4); // nothing committed yet

    // Two bar lines pass and nothing staged is heard.
    run(e, kMicroStepsPerBar * 2 - 100);
    CHECK(onTicks(1).size() == 8);

    // Commit mid-bar: it lands on the next bar line.
    run(e, 50);
    e.commitAll();
    CHECK(!e.hasStagedChange(0));
    CHECK(e.hasPendingChange(0));
    run(e, kMicroStepsPerBar - 50); // to the end of bar 3, still 4 pulses
    CHECK(onTicks(1).size() == 12);
    run(e, kMicroStepsPerBar); // bar 4 has 8
    CHECK(onTicks(1).size() == 20);
    CHECK(!e.hasPendingChange(0));
    e.stop();
}

static uint8_t lastVelocity = 0;
static void onNoteVel(uint8_t n, uint8_t v, uint8_t ch)
{
    lastVelocity = v;
    onNote(n, v, ch);
}

static void testImmediateExpressionPlaysNow()
{
    reset();
    Output o;
    o.noteOn = onNoteVel;
    o.noteOff = offNote;
    o.randomPercent = zeroPercent;
    o.randomBelow = zeroBelow;
    Engine e;
    e.init(o);
    Rhythm r;
    r.steps = 4;
    r.pulses = 4;
    e.setRhythm(0, r);
    Expression x;
    x.enabled = true;
    x.velocity = 100;
    e.setExpression(0, x);
    e.start();
    run(e, 48); // one note at 100
    CHECK(lastVelocity == 100);

    e.setImmediate(true);
    e.setVelocity(0, 30); // Shift held: plays from the next note, not the bar
    e.setImmediate(false);
    CHECK(!e.hasStagedChange(0));
    CHECK(!e.hasPendingChange(0));
    run(e, 48);
    CHECK(lastVelocity == 30);

    // Key settings committed immediately still wait for the launch point.
    e.setImmediate(true);
    Expression k = e.getExpression(0);
    k.octave = 5;
    e.setExpression(0, k);
    e.setImmediate(false);
    CHECK(e.hasPendingChange(0));
    CHECK(e.getLiveExpression(0).octave == 5);
    e.stop();
}

static void testCommitOneChannel()
{
    reset();
    Engine e = makeFourOnTheFloor();
    Rhythm r = e.getRhythm(0);
    e.setRhythm(1, r);
    Expression x = e.getExpression(0);
    x.midiChannel = 2;
    e.setExpression(1, x);
    e.start();
    e.setPulses(0, 2);
    e.setPulses(1, 3);
    e.commit(1);
    CHECK(e.hasStagedChange(0));
    CHECK(!e.hasStagedChange(1));
    CHECK(e.hasPendingChange(1));
    run(e, kMicroStepsPerBar + 1);
    CHECK(e.getActiveRhythm(1).pulses == 3);
    CHECK(e.getActiveRhythm(0).pulses == 4);
    e.stop();
}

static void testLaunchBeat()
{
    reset();
    Engine e = makeFourOnTheFloor();
    e.setLaunch(Launch::beat);
    e.start();
    run(e, 10);
    e.setPulses(0, 16);
    e.commitAll();
    run(e, 192 - 10); // to the end of beat 1
    CHECK(e.hasPendingChange(0));
    run(e, 1); // beat 2 starts
    CHECK(!e.hasPendingChange(0));
    CHECK(e.getActiveRhythm(0).pulses == 16);
    e.stop();
}

static void testMuteIsNeverStaged()
{
    reset();
    Engine e = makeFourOnTheFloor();
    e.start();
    e.setVelocity(0, 50); // something staged
    e.setMuted(0, true);
    CHECK(e.getLiveExpression(0).muted);
    run(e, kMicroStepsPerBar);
    CHECK(onTicks(1).empty()); // muted at once
    e.commitAll();             // committing doesn't undo the mute
    run(e, kMicroStepsPerBar * 2);
    CHECK(onTicks(1).empty());
    CHECK(e.getExpression(0).muted);
    e.stop();
}

static void testStagedGlobalKey()
{
    reset();
    Engine e = makeGeneratedEngine(NoteMode::scaleUp);
    e.setGlobalKey(Key{0, 2});
    e.start();
    e.setGlobalKey(Key{5, 2}); // F major, staged
    CHECK(e.hasStagedGlobalKey());
    CHECK(!e.hasPendingGlobalKey());
    run(e, kMicroStepsPerBar * 2);
    CHECK(e.getActiveGlobalKey().root == 0);
    e.commitAll();
    CHECK(e.hasPendingGlobalKey());
    CHECK(!e.hasStagedGlobalKey());
    run(e, kMicroStepsPerBar + 1);
    CHECK(e.getActiveGlobalKey().root == 5);
    e.stop();
}

// A SEQ channel with every step a pulse and the given list, entered while
// the global key is `home`.
static Engine makeSeqEngine(Key home, std::vector<uint8_t> notes)
{
    Engine e = makeEngine();
    e.setGlobalKey(home);
    Rhythm r;
    r.steps = 4;
    r.pulses = 4;
    e.setRhythm(0, r);
    e.setNotes(0, notes.data(), static_cast<uint8_t>(notes.size()));
    e.setEnabled(0, true);
    return e;
}

static std::vector<uint8_t> playSeq(Engine& e, int pulses)
{
    reset();
    e.start();
    run(e, 48 * pulses);
    e.stop();
    return playedNotes();
}

static void testSeqOwnIgnoresGlobalKey()
{
    CHECK(Expression().seqKeyMode == KeyMode::follow); // new lists follow the master key
    Engine e = makeSeqEngine(Key{0, 1}, {36, 39, 43});
    Expression x = e.getExpression(0);
    x.seqKeyMode = KeyMode::own;
    e.setExpression(0, x);
    e.setGlobalKey(Key{5, 2}); // F major: an Own list doesn't care
    CHECK((playSeq(e, 3) == std::vector<uint8_t>{36, 39, 43}));
    CHECK(e.getRhythm(0).homeRoot == 0 && e.getRhythm(0).homeScale == 1);
}

static void testSeqFollowMovesWithTheRoot()
{
    Engine e = makeSeqEngine(Key{0, 1}, {36, 39, 43}); // C Eb G in C minor
    Expression x = e.getExpression(0);
    x.seqKeyMode = KeyMode::follow;
    e.setExpression(0, x);
    e.setGlobalKey(Key{5, 1}); // F minor: up a fourth
    CHECK((playSeq(e, 3) == std::vector<uint8_t>{41, 44, 48}));
    e.setGlobalKey(Key{7, 1}); // G minor: the short way round is down a fourth
    CHECK((playSeq(e, 3) == std::vector<uint8_t>{31, 34, 38}));
}

static void testSeqFollowSnapsToTheScale()
{
    Engine e = makeSeqEngine(Key{0, 2}, {36, 40, 43}); // C E G in C major
    Expression x = e.getExpression(0);
    x.seqKeyMode = KeyMode::follow;
    e.setExpression(0, x);
    e.setGlobalKey(Key{0, 1}); // C minor: E has no place, the lower neighbour Eb wins
    CHECK((playSeq(e, 3) == std::vector<uint8_t>{36, 39, 43}));
}

static void testSeqOffsetAndTranspose()
{
    Engine e = makeSeqEngine(Key{0, 1}, {36});
    Expression x = e.getExpression(0);
    x.seqKeyMode = KeyMode::offset;
    x.keyOffset = 3; // Eb minor
    e.setExpression(0, x);
    CHECK((playSeq(e, 1) == std::vector<uint8_t>{39}));

    x.seqKeyMode = KeyMode::own;
    x.transpose = -5;
    e.setExpression(0, x);
    CHECK((playSeq(e, 1) == std::vector<uint8_t>{31}));
}

static void testTransposeGeneratedMode()
{
    reset();
    Engine e = makeGeneratedEngine(NoteMode::scaleUp);
    e.setGlobalKey(Key{0, 2});
    Expression x = e.getExpression(0);
    x.transpose = 12;
    e.setExpression(0, x);
    e.start();
    run(e, 48 * 3);
    CHECK((playedNotes() == std::vector<uint8_t>{48, 50, 52}));
    e.stop();
}

static Engine makeChordEngine(NoteMode mode, ChordType chord, uint8_t range, Key key)
{
    Engine e = makeGeneratedEngine(mode);
    e.setGlobalKey(key);
    Expression x = e.getExpression(0);
    x.chord = chord;
    x.range = range;
    e.setExpression(0, x);
    return e;
}

static std::vector<uint8_t> playFor(Engine& e, int pulses)
{
    reset();
    e.start();
    run(e, 48 * pulses);
    e.stop();
    return playedNotes();
}

static void testScaleUpWithTriads()
{
    Engine e = makeChordEngine(NoteMode::scaleUp, ChordType::triad, 1, Key{0, 2});
    CHECK((playFor(e, 2) == std::vector<uint8_t>{36, 40, 43, 38, 41, 45})); // C E G, then D F A

    int ons = 0, offs = 0;
    for (auto& ev : events)
        (ev.on ? ons : offs)++;
    CHECK(ons == offs); // every chord note released
}

static void testArps()
{
    Engine up = makeChordEngine(NoteMode::arpUp, ChordType::single, 2, Key{0, 1}); // single = triad
    CHECK((playFor(up, 7) == std::vector<uint8_t>{36, 39, 43, 48, 51, 55, 36}));

    Engine power = makeChordEngine(NoteMode::arpUpDown, ChordType::power, 1, Key{0, 1});
    CHECK((playFor(power, 4) == std::vector<uint8_t>{36, 43, 36, 43}));

    Engine ninth = makeChordEngine(NoteMode::arpUp, ChordType::ninth, 1, Key{0, 2});
    CHECK((playFor(ninth, 6) == std::vector<uint8_t>{36, 40, 43, 47, 50, 36}));
}

// Dyads: the note and one more, that many scale steps up (in C major: a
// major third on C, a minor one on D).
static void testDyads()
{
    Engine third = makeChordEngine(NoteMode::scaleUp, ChordType::dyad3, 1, Key{0, 2});
    CHECK((playFor(third, 2) == std::vector<uint8_t>{36, 40, 38, 41})); // C E, D F
    Engine fourth = makeChordEngine(NoteMode::scaleUp, ChordType::dyad4, 1, Key{0, 2});
    CHECK((playFor(fourth, 2) == std::vector<uint8_t>{36, 41, 38, 43})); // C F, D G
    Engine ninth = makeChordEngine(NoteMode::scaleUp, ChordType::dyad9, 1, Key{0, 2});
    CHECK((playFor(ninth, 2) == std::vector<uint8_t>{36, 50, 38, 52})); // C D', D E'
    Engine eleventh = makeChordEngine(NoteMode::scaleUp, ChordType::dyad11, 1, Key{0, 2});
    CHECK((playFor(eleventh, 2) == std::vector<uint8_t>{36, 53, 38, 55})); // C F', D G'
    CHECK(std::string(chordTypeName(ChordType::dyad11)) == "Dyad 11th");
    CHECK(std::string(laneValueName(LaneKind::chord, static_cast<int8_t>(ChordType::dyad11))) == "Dy11");
}

// Note transformations: whole entries, a chord (C E tied) keeping its shape.
static void testTransformNotes()
{
    auto after = [](NoteTransform t, std::vector<uint8_t>& notes, uint16_t& ties) {
        Engine e = makeSeqEngine(Key{0, 2}, {}); // C major
        const uint8_t list[] = { 60, 64, 67, 62 };
        e.setNotes(0, list, 4, 1u << 1); // [C E] G D
        CHECK(transformNotes(e, 0, t));
        const Rhythm r = e.getRhythm(0);
        notes.assign(r.notes, r.notes + r.noteCount);
        ties = r.tieMask;
    };
    std::vector<uint8_t> n;
    uint16_t ties = 0;
    after(NoteTransform::reverse, n, ties);
    CHECK((n == std::vector<uint8_t>{62, 67, 60, 64}) && ties == (1u << 3));
    after(NoteTransform::rotate, n, ties);
    CHECK((n == std::vector<uint8_t>{62, 60, 64, 67}) && ties == (1u << 2));
    after(NoteTransform::invert, n, ties); // round C..G: C->G, G->C, D->F
    CHECK((n == std::vector<uint8_t>{67, 71, 60, 65}) && ties == (1u << 1));
    after(NoteTransform::stepUp, n, ties);
    CHECK((n == std::vector<uint8_t>{62, 65, 69, 64}) && ties == (1u << 1));
    after(NoteTransform::stepDown, n, ties);
    CHECK((n == std::vector<uint8_t>{59, 62, 65, 60}) && ties == (1u << 1));
    CHECK(std::string(noteTransformName(NoteTransform::stepDown)) == "Down a step");
}

// Progressions against a key (C major): all in it, borrowing on the way,
// or starting elsewhere; borrowed notes spelt as flats.
static void testProgressionFit()
{
    const Key c{0, 2};
    auto prog = [](std::vector<std::pair<uint8_t, uint8_t>> chords) {
        Progression p;
        for (auto& ch : chords)
        {
            p.slot[p.count].root = ch.first;
            p.slot[p.count].scale = ch.second;
            p.count++;
        }
        return p;
    };
    // Each chord's whole scale counts: C major, D Dorian, F Lydian are all
    // C major's notes (F major would bring Bb).
    const ProgFit fits = progressionFit(prog({{0, 2}, {2, 3}, {5, 4}}), c);
    CHECK(fits.kind == ProgFitKind::fits && fits.outside == 0);
    const ProgFit borrows = progressionFit(prog({{0, 2}, {10, 2}}), c); // C, then Bb major
    CHECK(borrows.kind == ProgFitKind::borrows && borrows.firstOut == 0);
    char text[32];
    spellNotes(borrows.outside, 0, text, sizeof(text));
    CHECK(std::string(text) == "Eb Bb");
    const ProgFit elsewhere = progressionFit(prog({{2, 2}, {7, 2}}), c); // D major first
    CHECK(elsewhere.kind == ProgFitKind::elsewhere && elsewhere.first.root == 2 && elsewhere.last.root == 7);
    spellNotes(elsewhere.firstOut, 0, text, sizeof(text));
    CHECK(std::string(text) == "F#");
    for (uint8_t i = 0; i < progressionPresetCount(); i++) // every preset gets a kind
        CHECK(progressionFit(progressionPreset(i), c).kind <= ProgFitKind::elsewhere);
}

static void testChordChance()
{
    Engine e = makeChordEngine(NoteMode::scaleUp, ChordType::triad, 1, Key{0, 2});
    Expression x = e.getExpression(0);
    x.chordChance = 0; // the stub's roll is 0, so only 0% skips the chord
    e.setExpression(0, x);
    CHECK((playFor(e, 2) == std::vector<uint8_t>{36, 38}));
}

static void testSeqChordEntries()
{
    // C E G tied into one entry, then a single D.
    Engine e = makeSeqEngine(Key{0, 2}, {36});
    const uint8_t notes[] = {36, 40, 43, 50};
    e.setNotes(0, notes, 4, (1u << 1) | (1u << 2));
    Rhythm r = e.getRhythm(0);
    CHECK(entryCount(r) == 2);
    CHECK(entryStart(r, 1) == 3 && entryLength(r, 0) == 3 && entryLength(r, 1) == 1);
    CHECK((playSeq(e, 3) == std::vector<uint8_t>{36, 40, 43, 50, 36, 40, 43}));

    // The Chord setting stacks on single entries only.
    Expression x = e.getExpression(0);
    x.chord = ChordType::seventh;
    e.setExpression(0, x);
    CHECK((playSeq(e, 2) == std::vector<uint8_t>{36, 40, 43, 50, 53, 57, 60})); // D F A C
}

struct CcEvent
{
    uint8_t cc, value, channel;
};
static std::vector<CcEvent> ccs;
static std::vector<uint8_t> velocitiesHeard;
static void onNoteRecord(uint8_t n, uint8_t v, uint8_t ch)
{
    velocitiesHeard.push_back(v);
    onNote(n, v, ch);
}
static void onCc(uint8_t cc, uint8_t value, uint8_t ch) { ccs.push_back({cc, value, ch}); }

static Engine makeModEngine(Mod m, uint8_t velocity = 60)
{
    Output o;
    o.noteOn = onNoteRecord;
    o.noteOff = offNote;
    o.controlChange = onCc;
    o.randomPercent = zeroPercent;
    o.randomBelow = zeroBelow;
    Engine e;
    e.init(o);
    Rhythm r;
    r.steps = 4;
    r.pulses = 4;
    e.setRhythm(0, r);
    Expression x;
    x.enabled = true;
    x.velocity = velocity;
    x.mod[0] = m;
    e.setExpression(0, x);
    return e;
}

static void testAccentOnVelocity()
{
    reset();
    velocitiesHeard.clear();
    Mod m;
    m.dest = ModDest::velocity;
    m.shape = ModShape::euclidAccent;
    m.amount = 50; // +63
    m.steps = 4;
    m.pulses = 1;
    Engine e = makeModEngine(m);
    e.start();
    run(e, 48 * 8);
    e.stop();
    CHECK((velocitiesHeard == std::vector<uint8_t>{123, 60, 60, 60, 123, 60, 60, 60}));
}

static void testAccentOnPitchIsAnOctave()
{
    reset();
    Mod m;
    m.dest = ModDest::pitch;
    m.shape = ModShape::euclidAccent;
    m.amount = 50; // +12 semitones
    m.steps = 2;
    m.pulses = 1;
    Engine e = makeModEngine(m);
    e.start();
    run(e, 48 * 4);
    e.stop();
    CHECK((playedNotes() == std::vector<uint8_t>{72, 60, 72, 60}));
}

static void testAutoRotate()
{
    Mod m;
    m.dest = ModDest::velocity;
    m.steps = 4;
    m.pulses = 1;
    m.shape = ModShape::euclidAccent;
    m.autoRotate = 1; // one step later every bar
    Engine e = makeModEngine(m);
    e.start();
    CHECK(e.getModRotation(0, 0) == 0);
    run(e, kMicroStepsPerBar);
    CHECK(e.getModRotation(0, 0) == 1);
    run(e, kMicroStepsPerBar * 3);
    CHECK(e.getModRotation(0, 0) == 0); // wrapped after 4 bars
    e.stop();
}

static void testEnvelopeDecays()
{
    Mod m;
    m.dest = ModDest::gate;
    m.shape = ModShape::euclidEnvelope;
    m.steps = 4;
    m.pulses = 1;
    m.length = 2; // falls to nothing over two 1/16 steps
    Engine e = makeModEngine(m);
    e.start();
    // getModValue() is the value worked out for the micro-step just played.
    run(e, 1); // on the pulse
    int16_t a = e.getModValue(0, 0);
    run(e, 48);
    int16_t b = e.getModValue(0, 0); // one step later: half way
    run(e, 48);
    int16_t c = e.getModValue(0, 0); // two steps later: gone
    e.stop();
    CHECK(a > 980);
    CHECK(b == 500);
    CHECK(c == 0);
}

static void testCcSquareLfo()
{
    reset();
    ccs.clear();
    Mod m;
    m.dest = ModDest::cc;
    m.shape = ModShape::square;
    m.amount = 100;
    m.rate = ModRate::r1_4; // one cycle a beat
    m.cc = 74;
    Engine e = makeModEngine(m);
    Expression x = e.getExpression(0);
    x.midiChannel = 5;
    e.setExpression(0, x);
    e.start();
    run(e, 192 * 2); // two periods
    e.stop();
    // Only changes are sent: high, low, high, low, swinging around 64.
    CHECK(ccs.size() == 4);
    CHECK(ccs.size() == 4 && ccs[0].value == 127 && ccs[1].value == 1 && ccs[0].cc == 74 && ccs[0].channel == 5);
}

static void testSineIsBipolarAndBarLocked()
{
    Mod m;
    m.dest = ModDest::velocity;
    m.shape = ModShape::sine;
    m.rate = ModRate::bar1;
    Engine e = makeModEngine(m);
    e.start();
    run(e, kMicroStepsPerBar / 4 + 1); // a quarter of the way: the top
    int16_t top = e.getModValue(0, 0);
    run(e, kMicroStepsPerBar / 2); // three quarters: the bottom
    int16_t bottom = e.getModValue(0, 0);
    run(e, kMicroStepsPerBar / 4); // a bar later: back to the start
    int16_t again = e.getModValue(0, 0);
    e.stop();
    CHECK(top > 990);
    CHECK(bottom < -990);
    CHECK(again > -20 && again < 20);
}

static void testPhaseOffset()
{
    Mod m;
    m.dest = ModDest::velocity;
    m.shape = ModShape::sawUp;
    m.rate = ModRate::bar1;
    m.phase = 50; // half a cycle on
    Engine e = makeModEngine(m);
    e.start();
    run(e, 1);
    int16_t v = e.getModValue(0, 0);
    e.stop();
    CHECK(v > -20 && v < 20); // a saw from -1 to 1, half way: 0
}

static void testModAmountScalesAnother()
{
    // Mod A: a full square on velocity. Mod B: a square on Mod A's depth.
    Mod a;
    a.dest = ModDest::velocity;
    a.shape = ModShape::euclidAccent;
    a.amount = 20; // +25 velocity on pulses
    a.steps = 1;
    a.pulses = 1; // every step
    Engine e = makeModEngine(a);
    Expression x = e.getExpression(0);
    Mod& b = x.mod[1];
    b.dest = ModDest::modAmount;
    b.target = 0;
    b.shape = ModShape::square;
    b.amount = 100;
    b.rate = ModRate::bar1; // first half of the bar +1 (depth x2), second half -1 (depth 0)
    e.setExpression(0, x);

    reset();
    velocitiesHeard.clear();
    e.start();
    run(e, kMicroStepsPerBar);
    e.stop();
    // A note every 1/16: 16 in the bar.
    CHECK(velocitiesHeard.size() == 16);
    CHECK(velocitiesHeard.size() == 16 && velocitiesHeard[1] == 60 + 50); // depth doubled
    CHECK(velocitiesHeard.size() == 16 && velocitiesHeard[12] == 60);     // depth 0
}

static void testModRateSpeedsAnotherUp()
{
    // Mod A: a 1-bar saw. Mod B, steady at +1, on Mod A's rate: twice as fast.
    Mod a;
    a.dest = ModDest::velocity;
    a.shape = ModShape::sawUp;
    a.rate = ModRate::bar1;
    Engine e = makeModEngine(a);
    Expression x = e.getExpression(0);
    Mod& b = x.mod[1];
    b.dest = ModDest::modRate;
    b.target = 0;
    b.shape = ModShape::euclidAccent; // always on: 1
    b.steps = 1;
    b.pulses = 1;
    b.amount = 100;
    e.setExpression(0, x);
    e.start();
    run(e, kMicroStepsPerBar / 2 + 2);
    int16_t v = e.getModValue(0, 0); // half a bar at double speed: a whole cycle
    e.stop();
    CHECK(v < -950); // back at the start of the saw
}

static void testTwoModulatorsOnOneCcAddUp()
{
    reset();
    ccs.clear();
    Mod a;
    a.dest = ModDest::cc;
    a.shape = ModShape::square;
    a.rate = ModRate::bar1;
    a.amount = 50; // +-31
    a.cc = 20;
    Engine e = makeModEngine(a);
    Expression x = e.getExpression(0);
    x.mod[1] = a; // the same again: together +-63
    e.setExpression(0, x);
    e.start();
    run(e, 24 * 2);
    e.stop();
    CHECK(!ccs.empty() && ccs[0].cc == 20 && ccs[0].value == 64 + 62);
    CHECK(ccs.size() == 1); // one stream for the CC, not one per modulator
}

static void testMuteAtLaunch()
{
    reset();
    Engine e = makeFourOnTheFloor();
    e.start();
    run(e, 100);
    e.setMutedAtLaunch(0, true);
    CHECK(!e.getLiveExpression(0).muted); // not yet
    e.commitAll();                         // a commit with nothing else staged keeps it
    CHECK(e.hasPendingChange(0));
    run(e, kMicroStepsPerBar - 100);
    CHECK(!e.getLiveExpression(0).muted);
    run(e, 1); // the bar line
    CHECK(e.getLiveExpression(0).muted);
    size_t heard = onTicks(1).size();
    run(e, kMicroStepsPerBar);
    CHECK(onTicks(1).size() == heard); // silent from the bar
    e.stop();
}

static void testShiftPerStepDriftsAgainstTheRhythm()
{
    // A 3-step lane (0, +12, -12) on a 4-step rhythm with every step a pulse.
    Engine e = makeSeqEngine(Key{0, 1}, {60});
    Expression x = e.getExpression(0);
    x.shift.on = true;
    x.shift.length = 3;
    x.shift.step[1] = 12;
    x.shift.step[2] = -12;
    e.setExpression(0, x);
    CHECK((playSeq(e, 6) == std::vector<uint8_t>{60, 72, 48, 60, 72, 48}));
}

static void testShiftPerPulseSkipsRests()
{
    // Pulses on steps 0 and 2 of 4: per pulse, each note takes the next value.
    Engine e = makeSeqEngine(Key{0, 1}, {60});
    Rhythm r = e.getRhythm(0);
    r.pulses = 2;
    e.setRhythm(0, r);
    Expression x = e.getExpression(0);
    x.shift.on = true;
    x.shift.length = 2;
    x.shift.advance = ShiftAdvance::perPulse;
    x.shift.step[1] = 7;
    e.setExpression(0, x);
    CHECK((playSeq(e, 8) == std::vector<uint8_t>{60, 67, 60, 67}));

    // Per step, the rests use up lane steps: always step 0 here.
    x.shift.advance = ShiftAdvance::perStep;
    e.setExpression(0, x);
    CHECK((playSeq(e, 8) == std::vector<uint8_t>{60, 60, 60, 60}));
}

static void testShiftPerCycleHoldsForTheCycle()
{
    // A 2-step lane (0, +12) on a 4-step rhythm: a whole cycle each.
    Engine e = makeSeqEngine(Key{0, 1}, {60});
    Expression x = e.getExpression(0);
    x.shift.on = true;
    x.shift.length = 2;
    x.shift.advance = ShiftAdvance::perCycle;
    x.shift.step[1] = 12;
    e.setExpression(0, x);
    CHECK((playSeq(e, 12) == std::vector<uint8_t>{60, 60, 60, 60, 72, 72, 72, 72, 60, 60, 60, 60}));

    // Rests don't matter: pulses on steps 0 and 2 still change by cycle.
    Rhythm r = e.getRhythm(0);
    r.pulses = 2;
    e.setRhythm(0, r);
    CHECK((playSeq(e, 12) == std::vector<uint8_t>{60, 60, 72, 72, 60, 60}));

    // It repeats after length cycles: 2 cycles of 4 sixteenths.
    CHECK(e.repeatLength(0) == 2u * 4 * 48);
}

static void testChordLanePerPulse()
{
    // C major, a lone C: every other note a triad.
    Engine e = makeSeqEngine(Key{0, 2}, {60});
    Expression x = e.getExpression(0);
    Lane& l = x.lanes[static_cast<int>(LaneKind::chord)];
    l.on = true;
    l.length = 2;
    l.advance = ShiftAdvance::perPulse;
    l.step[1] = static_cast<int8_t>(ChordType::triad);
    e.setExpression(0, x);
    CHECK((playSeq(e, 4) == std::vector<uint8_t>{60, 60, 64, 67, 60, 60, 64, 67}));
    CHECK(e.getExpression(0).chord == ChordType::single); // the channel's own chord is untouched
}

static void testDivisionLanePerCycle()
{
    // Four 1/16 pulses, then a cycle of 1/8s, then 1/16s again.
    Engine e = makeSeqEngine(Key{0, 2}, {60});
    Expression x = e.getExpression(0);
    Lane& l = x.lanes[static_cast<int>(LaneKind::division)];
    l.on = true;
    l.length = 2;
    l.advance = ShiftAdvance::perStep; // division lanes go per cycle whatever this says
    l.step[1] = static_cast<int8_t>(Division::d1_8);
    e.setExpression(0, x);
    reset();
    e.start();
    run(e, 48 * 4 + 96 * 4 + 48 * 2);
    e.stop();
    CHECK((onTicks(1) == std::vector<uint32_t>{0, 48, 96, 144, 192, 288, 384, 480, 576, 624}));
    CHECK(e.repeatLength(0) == 0); // a division lane: no repeat worked out
}

static void testModeLaneAndNone()
{
    // Scale up with a lane that does nothing plays as without it...
    Engine plain = makeGeneratedEngine(NoteMode::scaleUp);
    plain.setGlobalKey(Key{0, 2});
    reset();
    plain.start();
    run(plain, 48 * 8);
    const std::vector<uint8_t> want = playedNotes();

    Engine e = makeGeneratedEngine(NoteMode::scaleUp);
    e.setGlobalKey(Key{0, 2});
    Expression x = e.getExpression(0);
    x.lanes[static_cast<int>(LaneKind::mode)].on = true; // all steps "-"
    e.setExpression(0, x);
    reset();
    e.start();
    run(e, 48 * 8);
    CHECK(playedNotes() == want);

    // ...and a SEQ step plays the list's note in its place.
    e.stop();
    e.setNotes(0, std::vector<uint8_t>{72}.data(), 1);
    x = e.getExpression(0);
    Lane& l = x.lanes[static_cast<int>(LaneKind::mode)];
    l.length = 2;
    l.advance = ShiftAdvance::perPulse;
    l.step[1] = static_cast<int8_t>(NoteMode::seq);
    e.setExpression(0, x);
    reset();
    e.start();
    run(e, 48 * 4);
    std::vector<uint8_t> got = playedNotes();
    CHECK(got.size() == 4 && got[1] == 72 && got[3] == 72 && got[0] != 72);
    CHECK(e.getRhythm(0).mode == NoteMode::scaleUp);
    CHECK(laneValueName(LaneKind::mode, static_cast<int8_t>(NoteMode::seq))[0] == 'S');
    CHECK(laneValueName(LaneKind::chord, kLaneNone)[0] == '-');
}

static std::vector<std::pair<uint32_t, int>> sampleEvents; // (tick, note or -1 for off)
static uint8_t sampleInstrument = 255;
static void onSample(uint8_t ch, uint8_t instrument, uint8_t note, uint8_t)
{
    if (ch == 0)
    {
        sampleEvents.push_back({ now, note });
        sampleInstrument = instrument;
    }
}
static void offSample(uint8_t ch)
{
    if (ch == 0)
        sampleEvents.push_back({ now, -1 });
}

static void testSamplerOutput()
{
    // A triad on the sampler: its first note only, on instrument 5, no MIDI.
    Engine e = makeSeqEngine(Key{0, 2}, {60});
    Output o;
    o.noteOn = onNote;
    o.noteOff = offNote;
    o.sampleOn = onSample;
    o.sampleOff = offSample;
    o.randomPercent = zeroPercent;
    e.init(o);
    e.setGlobalKey(Key{0, 2});
    Rhythm r;
    r.steps = 4;
    r.pulses = 4;
    e.setRhythm(0, r);
    uint8_t n = 60;
    e.setNotes(0, &n, 1);
    e.setEnabled(0, true);
    Expression x = e.getExpression(0);
    x.chord = ChordType::triad;
    x.output = ChannelOutput::sampler;
    x.instrument = 5;
    x.gate = 50;
    x.mod[0].dest = ModDest::cc; // CCs only go to MIDI
    x.mod[0].amount = 100;
    x.mod[0].shape = ModShape::sine;
    e.setExpression(0, x);
    reset();
    sampleEvents.clear();
    e.start();
    run(e, 48 * 2);
    e.stop();
    CHECK(events.empty());
    CHECK(sampleInstrument == 5);
    CHECK(sampleEvents.size() >= 4);
    CHECK(sampleEvents[0].first == 0 && sampleEvents[0].second == 60);
    CHECK(sampleEvents[1].first == 24 && sampleEvents[1].second == -1); // half a 1/16
    CHECK(sampleEvents[2].first == 48 && sampleEvents[2].second == 60);
}

// The Sample lane: each pulse its own instrument (a step at "-" keeps the
// channel's), the note still the sequence's.
static std::vector<uint8_t> samplesHeard;
static void onSampleRecord(uint8_t ch, uint8_t instrument, uint8_t, uint8_t)
{
    if (ch == 0)
        samplesHeard.push_back(instrument);
}
static void testSampleLane()
{
    Engine e = makeSeqEngine(Key{0, 2}, {60});
    Output o;
    o.sampleOn = onSampleRecord;
    o.randomPercent = zeroPercent;
    e.init(o);
    Rhythm r;
    r.steps = 4;
    r.pulses = 4;
    e.setRhythm(0, r);
    uint8_t n = 60;
    e.setNotes(0, &n, 1);
    e.setEnabled(0, true);
    Expression x = e.getExpression(0);
    x.output = ChannelOutput::sampler;
    x.instrument = 5;
    Lane& l = x.lanes[static_cast<int>(LaneKind::sample)];
    l.on = true;
    l.length = 3;
    l.advance = ShiftAdvance::perPulse;
    l.step[0] = 0;
    l.step[1] = kLaneNone;
    l.step[2] = 11;
    e.setExpression(0, x);
    samplesHeard.clear();
    e.start();
    run(e, 48 * 6);
    e.stop();
    CHECK((samplesHeard == std::vector<uint8_t>{ 0, 5, 11, 0, 5, 11 }));
    CHECK(e.getExpression(0).instrument == 5);
    CHECK(laneValueCount(LaneKind::sample) == kSampleInstruments);
    CHECK(std::string(laneValueName(LaneKind::sample, 11)) == "12");
}

// The Pulses lane: each cycle its own number of pulses (a step at "-" the
// rhythm's), the Euclidean spread worked out afresh.
static void testPulsesLane()
{
    Engine e = makeSeqEngine(Key{0, 2}, {60});
    Rhythm r;
    r.steps = 8;
    r.pulses = 2;
    e.setRhythm(0, r);
    uint8_t n = 60;
    e.setNotes(0, &n, 1);
    e.setEnabled(0, true);
    Expression x = e.getExpression(0);
    Lane& l = x.lanes[static_cast<int>(LaneKind::pulses)];
    l.on = true;
    l.length = 3;
    l.advance = ShiftAdvance::perPulse; // made per cycle
    l.step[0] = 4;
    l.step[1] = kLaneNone;
    l.step[2] = 40; // out of range: none
    e.setExpression(0, x);
    CHECK(e.getExpression(0).lanes[static_cast<int>(LaneKind::pulses)].advance == ShiftAdvance::perCycle);
    CHECK(e.getExpression(0).lanes[static_cast<int>(LaneKind::pulses)].step[2] == kLaneNone);
    x = e.getExpression(0);
    x.lanes[static_cast<int>(LaneKind::pulses)].step[2] = 20; // more than the steps: all of them
    e.setExpression(0, x);
    reset();
    e.start();
    std::vector<int> perCycle;
    for (int cycle = 0; cycle < 3; cycle++)
    {
        const size_t before = events.size();
        run(e, 48 * 8);
        int on = 0;
        for (size_t i = before; i < events.size(); i++)
            on += events[i].on;
        perCycle.push_back(on);
        if (cycle == 0)
            CHECK(e.getCyclePulses(0) == 4);
    }
    e.stop();
    CHECK((perCycle == std::vector<int>{ 4, 2, 8 }));
    CHECK(std::string(laneValueName(LaneKind::pulses, 12)) == "12");
}

// The Perform page's Walk, Arp and Scale: every channel in that mode for
// now, starting near its last note (a SEQ channel in its own octave), then
// back to its own.
static void testModeOverride()
{
    Engine e = makeSeqEngine(Key{0, 2}, {72, 74}); // C major, around C5
    reset();
    e.start();
    run(e, 48 * 2); // 72 74
    e.setModeOverride(static_cast<int8_t>(NoteMode::arpUp));
    run(e, 48 * 4); // the triad from near 74 in that octave (C5, a tie with E5), up
    e.setModeOverride(-1);
    run(e, 48 * 2); // the sequence where it was: 72 74
    e.stop();
    CHECK((playedNotes() == std::vector<uint8_t>{ 72, 74, 72, 76, 79, 84, 72, 74 }));
    CHECK(e.getRhythm(0).mode == NoteMode::seq);
    // Scale up from near the last note.
    Engine s = makeSeqEngine(Key{0, 2}, {64});
    reset();
    s.start();
    run(s, 48);
    s.setModeOverride(static_cast<int8_t>(NoteMode::scaleUp));
    run(s, 48 * 3);
    s.stop();
    CHECK((playedNotes() == std::vector<uint8_t>{ 64, 64, 65, 67 }));
    s.setModeOverride(99);
    CHECK(s.getModeOverride() == -1);
}

// The Perform page's Chord: a chord on every note, turned over by the wheel.
static void testChordOverride()
{
    Engine e = makeSeqEngine(Key{0, 2}, {60});
    e.setChordOverride(static_cast<int8_t>(ChordType::triad));
    auto chordHeard = [&](int8_t inversion) {
        e.setChordInversion(inversion);
        reset();
        e.start();
        run(e, 10);
        e.stop();
        std::set<uint8_t> s;
        for (auto& ev : events)
            if (ev.on)
                s.insert(ev.note);
        return s;
    };
    CHECK(chordHeard(0) == std::set<uint8_t>({ 60, 64, 67 }));
    CHECK(chordHeard(1) == std::set<uint8_t>({ 64, 67, 72 }));
    CHECK(chordHeard(2) == std::set<uint8_t>({ 67, 72, 76 }));
    CHECK(chordHeard(-1) == std::set<uint8_t>({ 55, 60, 64 }));
    e.setChordOverride(-1);
    CHECK(chordHeard(1) == std::set<uint8_t>({ 60 })); // off: the note as it was
    CHECK(e.getExpression(0).chord == ChordType::single);
}

// The Perform page's Pulses: more pulses on every channel, up to its steps.
static void testPulseBoost()
{
    Engine e = makeSeqEngine(Key{0, 2}, {60});
    Rhythm r;
    r.steps = 8;
    r.pulses = 2;
    e.setRhythm(0, r);
    auto pulsesIn = [&](uint8_t boost) {
        e.setPulseBoost(boost);
        reset();
        e.start();
        run(e, 48 * 8);
        e.stop();
        return playedNotes().size();
    };
    CHECK(pulsesIn(0) == 2);
    CHECK(pulsesIn(3) == 5);
    CHECK(pulsesIn(20) == 8);
}

// Heat builds over its beats: louder, busier, wider; Cool softer and
// sparser; off, back at once. The channel's own settings aren't touched.
static void testHeat()
{
    Engine e = makeSeqEngine(Key{0, 2}, {60});
    Rhythm r;
    r.steps = 8;
    r.pulses = 2;
    e.setRhythm(0, r);
    e.setVelocity(0, 64);
    auto bar = [&](int8_t dir, uint32_t lead) {
        e.setHeat(0);
        e.setHeat(dir);
        reset();
        e.start();
        run(e, lead);   // building
        events.clear();
        run(e, 48 * 8); // a cycle, measured
        e.stop();
        int count = 0, velocity = 0;
        for (auto& ev : events)
            if (ev.on)
            {
                count++;
                velocity = ev.velocity;
            }
        return std::make_pair(count, velocity);
    };
    e.setHeatBeats(4);
    CHECK(e.getHeatLevel() == 0);
    auto plain = bar(0, 0);
    CHECK(plain.first == 2 && plain.second == 64);
    auto hot = bar(1, 48 * 16); // a bar: fully built
    CHECK(e.getHeatLevel() == 1000);
    CHECK(hot.first == 8 && hot.second == 127); // six more pulses (to the steps), loud
    e.setHeat(0);
    CHECK(e.getHeatLevel() == 0 && e.getExpression(0).velocity == 64);
    auto cool = bar(-1, 48 * 16);
    CHECK(cool.first == 2 && cool.second < 64 && cool.second > 20);
    // Half built: in between.
    auto warm = bar(1, 48 * 8 - 48 * 4);
    CHECK(warm.second > 64 && warm.second < 127);
    // Left out of the mask: as it was.
    e.setHeatMask(0xFE);
    auto masked = bar(1, 48 * 16);
    CHECK(masked.first == 2 && masked.second == 64);
    e.setHeat(0);
    e.setHeatMask(0xFF);
}

// The Pulses tool's Range: a scale over more octaves.
static void testRangeLift()
{
    Engine e = makeEngine();
    e.setGlobalKey(Key{0, 2});
    Rhythm r;
    r.steps = 16;
    r.pulses = 16;
    r.mode = NoteMode::scaleUp;
    e.setRhythm(0, r);
    e.setEnabled(0, true);
    auto highest = [&]() {
        reset();
        e.start();
        run(e, 48 * 16 * 4);
        e.stop();
        int top = 0;
        for (auto& ev : events)
            if (ev.on && ev.note > top)
                top = ev.note;
        return top;
    };
    const int one = highest(); // range 1: within an octave
    e.setRangeLift(2);
    const int three = highest();
    CHECK(three - one >= 24);
    e.setOverrideMasks(0xFF, 0xFF, 0xFE); // not this channel
    CHECK(highest() == one);
    e.setOverrideMasks(0xFF, 0xFF, 0xFF);
    e.setRangeLift(0);
    CHECK(highest() == one);
}

// Freeze's octaves on top: copies of the held notes, softer, released on
// unfreeze; none on a note already sounding.
static void testFreezeOctaves()
{
    Engine g = makeSeqEngine(Key{0, 2}, {60});
    g.setVelocity(0, 100);
    reset();
    g.start();
    run(g, 10);
    static Engine scratch;
    g.freeze(scratch);
    CHECK(g.isFrozen());
    events.clear();
    g.setFreezeOctaves(2);
    CHECK(events.size() == 2 && events[0].on && events[0].note == 72 && events[1].note == 84);
    CHECK(events[0].velocity == 75);
    g.setFreezeOctaves(1);
    CHECK(events.size() == 3 && !events[2].on && events[2].note == 84);
    events.clear();
    g.unfreeze();
    bool off72 = false;
    for (auto& ev : events)
        off72 |= !ev.on && ev.note == 72;
    CHECK(off72);
    g.setFreezeOctaves(0);
    g.stop();
}

// The tools' channel toggles: a channel left out plays on as it was.
static void testOverrideMasks()
{
    Engine e = makeEngine();
    e.setGlobalKey(Key{0, 2});
    Rhythm r;
    r.steps = 4;
    r.pulses = 4;
    for (int ch = 0; ch < 2; ch++)
    {
        e.setRhythm(ch, r);
        Expression x = e.getExpression(ch);
        x.enabled = true;
        x.midiChannel = static_cast<uint8_t>(ch + 1);
        e.setExpression(ch, x);
    }
    const uint8_t n = 60;
    e.setNotes(0, &n, 1);
    e.setNotes(1, &n, 1);
    e.setChordOverride(static_cast<int8_t>(ChordType::triad));
    e.setOverrideMasks(0xFF, 0x02, 0xFF); // the chord on channel 2 only
    reset();
    e.start();
    run(e, 10);
    e.stop();
    int on1 = 0, on2 = 0;
    for (auto& ev : events)
        if (ev.on)
            (ev.channel == 1 ? on1 : on2)++;
    CHECK(on1 == 1 && on2 == 3);
}

// Progressions: the master key to each chord on its beat, round and round;
// the set keeps its own key; off puts it back.
static void testProgression()
{
    Engine e = makeSeqEngine(Key{0, 2}, {60}); // C major, a C that follows the key
    Rhythm r;
    r.steps = 4;
    r.pulses = 4;
    e.setRhythm(0, r);
    const uint8_t n = 60;
    e.setNotes(0, &n, 1);
    Progression gospel = progressionPreset(1); // I IV, 4 beats each
    CHECK(std::string(gospel.name) == "Gospel I-IV" && gospel.count == 2);
    e.setProgressionVoicing(ProgVoicing::transpose); // the line moves with each root
    reset();
    e.start();
    e.startProgression(gospel);
    CHECK(e.isProgressing() && e.getLiveGlobalKey().root == 0);
    run(e, 192 * 4); // a bar of I
    CHECK(e.getProgressionSlot() == 0);
    run(e, 1); // the IV, on the bar
    CHECK(e.getProgressionSlot() == 1 && e.getLiveGlobalKey().root == 5);
    CHECK(e.getSavedGlobalKey().root == 0); // the set keeps C
    run(e, 192 * 4); // round again: I
    CHECK(e.getProgressionSlot() == 0 && e.getLiveGlobalKey().root == 0);
    // The notes move with it: the C up to the F on the IV.
    bool gotF = false;
    for (auto& ev : events)
        gotF |= ev.on && ev.note == 65;
    CHECK(gotF);
    // A new key by hand: the progression's new home.
    e.setGlobalKey(Key{7, 2});
    CHECK(e.getLiveGlobalKey().root == 7 && e.getSavedGlobalKey().root == 7);
    // A half-bar vamp: two beats a chord (started mid-beat here: that part
    // of a beat goes with the first chord too).
    e.startProgression(progressionPreset(2));
    run(e, 192 * 3);
    CHECK(e.getProgressionSlot() == 1);
    e.jumpProgression(0);
    CHECK(e.getProgressionSlot() == 0);
    e.stopProgression();
    CHECK(!e.isProgressing() && e.getLiveGlobalKey().root == 7);
    e.stop();
    char name[12];
    ProgSlot s;
    s.root = 10;
    s.scale = 9;
    progressionChordName(s, 9, name, sizeof(name)); // bVII7 in A: G7
    CHECK(std::string(name) == "G7");
    for (uint8_t i = 0; i < progressionPresetCount(); i++)
        CHECK(progressionPreset(i).count > 0 && progressionPreset(i).name[0] != 0);
}

// Key changes play once: when the last chord comes, that's the key, and it
// stays (no going round, no going back home).
static void testKeyChange()
{
    Engine e = makeSeqEngine(Key{0, 2}, {60}); // C major
    for (uint8_t i = 0; i < keyChangeCount(); i++)
        CHECK(keyChange(i).once && keyChange(i).count > 1 && keyChange(i).name[0] != 0);
    for (uint8_t i = 0; i < progressionPresetCount(); i++)
        CHECK(!progressionPreset(i).once);
    const Progression* up3 = nullptr;
    for (uint8_t i = 0; i < keyChangeCount(); i++)
        if (std::string(keyChange(i).name) == "Up a 3rd")
            up3 = &keyChange(i);
    CHECK(up3 != nullptr && up3->count == 3); // I (8 beats), I Lydian (4), III (4)
    reset();
    e.start();
    e.startProgression(*up3);
    run(e, 192 * 12); // the I and the Lydian I
    CHECK(e.isProgressing() && e.getProgressionSlot() == 1 && e.getLiveGlobalKey().root == 0);
    run(e, 1); // the III: E major, to stay
    CHECK(!e.isProgressing());
    CHECK(e.getLiveGlobalKey().root == 4 && e.getLiveGlobalKey().scale == 2);
    CHECK(e.getSavedGlobalKey().root == 4);
    run(e, 192 * 16);
    CHECK(!e.isProgressing() && e.getLiveGlobalKey().root == 4);
    // Turned off before it lands: back where it started, as any progression.
    e.startProgression(*up3);
    run(e, 192 * 2);
    e.stopProgression();
    CHECK(e.getLiveGlobalKey().root == 4);
    e.stop();
}

// A channel keeping its own key isn't reached by the Perform page's chord
// or mode.
static void testOwnKeyIgnoresOverrides()
{
    Engine e = makeSeqEngine(Key{0, 2}, {60});
    Expression x = e.getExpression(0);
    x.seqKeyMode = KeyMode::own;
    e.setExpression(0, x);
    e.setChordOverride(static_cast<int8_t>(ChordType::triad));
    e.setModeOverride(static_cast<int8_t>(NoteMode::arpUp));
    reset();
    e.start();
    run(e, 48 * 3);
    e.stop();
    CHECK((playedNotes() == std::vector<uint8_t>{ 60, 60, 60 }));
    // Following the key, it is.
    x.seqKeyMode = KeyMode::follow;
    e.setExpression(0, x);
    e.setModeOverride(-1);
    reset();
    e.start();
    run(e, 10);
    e.stop();
    CHECK(playedNotes().size() == 3);
}

// Voicing: Smooth keeps a line where it is (a single note to the chord's
// scale, a chord's voices to its tones), Chord tones puts every note on one;
// pitch lanes can be off while a progression plays.
static void testProgressionVoicing()
{
    auto heard = [](ProgVoicing v, std::vector<uint8_t> list, uint16_t tieMask, bool lanes) {
        Engine e = makeSeqEngine(Key{0, 2}, list); // C major
        Rhythm r;
        r.steps = 4;
        r.pulses = 4;
        e.setRhythm(0, r);
        e.setNotes(0, list.data(), static_cast<uint8_t>(list.size()), tieMask);
        Expression x = e.getExpression(0);
        x.shift.on = true;
        x.shift.length = 1;
        x.shift.step[0] = 2; // a pitch lane: +2
        e.setExpression(0, x);
        e.setProgressionVoicing(v);
        e.setProgressionMutesLanes(!lanes);
        Progression p;
        p.count = 1;
        p.slot[0].root = 7; // G7 (Mixolydian)
        p.slot[0].scale = 9;
        p.slot[0].beats = 4;
        reset();
        e.start();
        e.startProgression(p);
        run(e, 10);
        e.stop();
        std::set<uint8_t> got;
        for (auto& ev : events)
            if (ev.on)
                got.insert(ev.note);
        return got;
    };
    // A single E (64), lanes off: Transpose moves it down to the G's B (59,
    // the shorter way round);
    // Smooth keeps E (it's in G Mixolydian); Chord tones moves it to the
    // nearest of G B D F: F (65).
    CHECK(heard(ProgVoicing::transpose, { 64 }, 0, false) == std::set<uint8_t>({ 59 }));
    CHECK(heard(ProgVoicing::smooth, { 64 }, 0, false) == std::set<uint8_t>({ 64 }));
    CHECK(heard(ProgVoicing::chordTones, { 64 }, 0, false) == std::set<uint8_t>({ 65 }));
    // A C major chord (C E G) into G7, smoothly: B F G (each voice the least).
    CHECK(heard(ProgVoicing::smooth, { 60, 64, 67 }, 0x06, false) == std::set<uint8_t>({ 59, 65, 67 }));
    // With the pitch lane playing: E + 2 = F#, kept by Smooth's scale (F# isn't
    // in G Mixolydian, but the lane comes after the voicing).
    CHECK(heard(ProgVoicing::smooth, { 64 }, 0, true) == std::set<uint8_t>({ 66 }));
}

static void testNotePoolAndLastNotes()
{
    // C major from C3 (note 36), one octave: the seven notes.
    Engine e = makeGeneratedEngine(NoteMode::scaleUp);
    e.setGlobalKey(Key{0, 2});
    uint8_t pool[32];
    CHECK(e.getNotePool(0, pool, 32) == 7 && pool[0] == 36 && pool[2] == 40 && pool[6] == 47);
    // Arps: the chord's tones (a triad for Single): C E G.
    Expression x = e.getExpression(0);
    Rhythm r = e.getRhythm(0);
    r.mode = NoteMode::arpUp;
    e.setRhythm(0, r);
    CHECK(e.getNotePool(0, pool, 32) == 3 && pool[1] == 40 && pool[2] == 43);
    // SEQ has its own list.
    r.mode = NoteMode::seq;
    e.setRhythm(0, r);
    CHECK(e.getNotePool(0, pool, 32) == 0);

    // The last notes stay after the gate closes.
    r.mode = NoteMode::scaleUp;
    e.setRhythm(0, r);
    reset();
    e.start();
    run(e, 48 + 40); // the second pulse is playing (D)
    uint8_t last[8];
    CHECK(e.getLastNotes(0, last) == 1 && last[0] == 38);
    const uint32_t n = e.getNoteCount(0);
    run(e, 30);
    CHECK(e.getLastNotes(0, last) == 1 && last[0] == 40 && e.getNoteCount(0) == n + 1);
    e.stop();
    (void)x;
}

static void testShiftedNoteShown()
{
    // Per cycle: 0 then +12 (4 pulses a cycle).
    Engine e = makeSeqEngine(Key{0, 2}, {60});
    Expression x = e.getExpression(0);
    x.shift.on = true;
    x.shift.length = 2;
    x.shift.advance = ShiftAdvance::perCycle;
    x.shift.step[1] = 12;
    e.setExpression(0, x);
    CHECK(e.getShiftAmount(0) == 0 && e.shiftedNote(0, 60) == 60); // stopped: as written
    reset();
    e.start();
    run(e, 48 * 2);
    CHECK(e.getShiftAmount(0) == 0 && e.shiftedNote(0, 62) == 62);
    run(e, 48 * 3);
    CHECK(e.getShiftAmount(0) == 12 && e.shiftedNote(0, 62) == 74);
    // In scale steps: C major, +2 from E is G.
    x.shift.units = ShiftUnits::scaleSteps;
    x.shift.step[1] = 2;
    e.setImmediate(true);
    e.setExpression(0, x);
    e.setImmediate(false);
    run(e, 1);
    CHECK(e.shiftedNote(0, 64) == 67);
    e.stop();
}

static void testStepsByHand()
{
    // E(4,16) has pulses on 0, 4, 8, 12. Mute 4, add 2.
    reset();
    Engine e = makeEngine();
    Rhythm r;
    r.steps = 16;
    r.pulses = 4;
    e.setRhythm(0, r);
    e.setEnabled(0, true);
    e.toggleStep(0, 4);
    e.toggleStep(0, 2);
    Rhythm s = e.getRhythm(0);
    CHECK(s.forceOff == (1u << 4) && s.forceOn == (1u << 2));
    CHECK(stepIsPulse(s, 2) && !stepIsPulse(s, 4) && stepIsPulse(s, 0));
    e.start();
    run(e, 48 * 16);
    e.stop();
    CHECK((onTicks(1) == std::vector<uint32_t>{0, 96, 384, 576}));
    // Again: back to the pattern.
    e.toggleStep(0, 4);
    CHECK(e.getRhythm(0).forceOff == 0 && e.getRhythm(0).forceOn == (1u << 2));
    // A new pattern, even the same pulses again, clears the hand changes.
    e.setPulses(0, 4);
    CHECK(e.getRhythm(0).forceOn == 0 && e.getRhythm(0).forceOff == 0);

    // While playing: staged, then live at the launch point after a commit.
    e.start();
    run(e, 48 * 3);
    e.toggleStep(0, 4); // mute step 4
    CHECK(e.getLiveRhythm(0).forceOff == 0);
    e.commitAll();
    run(e, 48 * 16 * 2);
    CHECK(e.getLiveRhythm(0).forceOff == (1u << 4));
    // Immediate (Shift): live straight away.
    e.setImmediate(true);
    e.toggleStep(0, 4);
    e.setImmediate(false);
    CHECK(e.getLiveRhythm(0).forceOff == 0);
    e.stop();
}

// Freeze and morph: holding, gliding a single note, a chord a voice at a
// time, and carrying on from whichever notes it's left on.
static std::vector<std::pair<int16_t, uint8_t>> bends;
static void onBend(int16_t v, uint8_t ch) { bends.push_back({v, ch}); }

static std::set<uint8_t> sounding()
{
    std::set<uint8_t> s;
    for (auto& ev : events)
        if (ev.on)
            s.insert(ev.note);
        else
            s.erase(ev.note);
    return s;
}

static void testFreezeGlide()
{
    Output o;
    o.noteOn = onNote;
    o.noteOff = offNote;
    o.pitchBend = onBend;
    o.randomPercent = zeroPercent;
    o.randomBelow = zeroBelow;
    Engine g;
    g.init(o);
    g.setGlobalKey(Key{0, 2});
    Rhythm r;
    r.steps = 4;
    r.pulses = 4;
    g.setRhythm(0, r);
    const uint8_t notes[] = { 60, 64, 67 };
    g.setNotes(0, notes, 3);
    g.setEnabled(0, true);
    g.setBendRange(2);
    reset();
    bends.clear();
    g.start();
    run(g, 10);
    static Engine scratch;
    CHECK(sounding() == std::set<uint8_t>({ 60 }));
    g.freeze(scratch);
    CHECK(g.isFrozen());
    uint8_t next[8];
    CHECK(g.getNextNotesFor(0, next) == 1 && next[0] == 64);
    const size_t before = events.size();
    run(g, 200); // frozen: nothing happens, the note holds
    CHECK(events.size() == before && sounding() == std::set<uint8_t>({ 60 }));
    g.setMorph(500); // 62: a whole-tone bend, the range
    CHECK(!bends.empty() && bends.back().first == 8191 && events.size() == before);
    g.setMorph(1000); // 64: past the range, struck afresh
    CHECK(sounding() == std::set<uint8_t>({ 64 }) && bends.back().first == 0);
    g.unfreeze();
    CHECK(!g.isFrozen());
    // Carries on after the next notes: 67 comes next, not 64 again.
    reset();
    run(g, 48);
    bool got67 = false, got64 = false;
    for (auto& ev : events)
        if (ev.on)
        {
            got67 |= ev.note == 67;
            got64 |= ev.note == 64;
        }
    CHECK(got67 && !got64);
    g.stop();
}

// Fine pitch: a pitch bend, the amount a share of the bend range; a free
// rate runs on the clock (here a millisecond a micro-step), not the bars.
static uint32_t testMillis() { return now; }
static void testFinePitchFreeRate()
{
    Mod m;
    m.dest = ModDest::finePitch;
    m.shape = ModShape::square;
    m.amount = 50;
    m.rate = ModRate::hz1; // 1000 ms a cycle
    Engine e = makeModEngine(m);
    Output o;
    o.noteOn = onNoteRecord;
    o.noteOff = offNote;
    o.pitchBend = onBend;
    o.millis = testMillis;
    e.init(o);
    Expression x;
    x.enabled = true;
    x.mod[0] = m;
    e.setExpression(0, x);
    Rhythm r;
    r.steps = 4;
    r.pulses = 4;
    e.setRhythm(0, r);
    reset();
    bends.clear();
    e.start();
    run(e, 100);
    CHECK(!bends.empty() && bends.back().first == 4095); // first half: up, half the range
    run(e, 500);                                         // 600 ms: second half
    CHECK(bends.back().first == -4095);
    run(e, 500); // 1100 ms: up again
    CHECK(bends.back().first == 4095);
    e.stop();
    CHECK(bends.back().first == 0);
    CHECK(isFreeRate(ModRate::hz12) && !isFreeRate(ModRate::bar64));
    CHECK(modRateNearest(kMicroStepsPerBar * 64) == ModRate::bar64);
}

// A delay and fade: after each note, nothing, then up to the full amount.
static void testFinePitchDelay()
{
    Mod m;
    m.dest = ModDest::finePitch;
    m.shape = ModShape::square;
    m.amount = 50;
    m.rate = ModRate::hz1;
    m.delay = 4; // 200 ms
    m.fade = 4;  // then 200 ms up
    CHECK(modTimeMs(4) == 200);
    Output o;
    o.noteOn = onNoteRecord;
    o.noteOff = offNote;
    o.pitchBend = onBend;
    o.millis = testMillis;
    Engine e;
    e.init(o);
    Rhythm r;
    r.steps = 4;
    r.pulses = 1;
    r.division = Division::d1_4; // a note a bar: 768 ms here
    e.setRhythm(0, r);
    Expression x;
    x.enabled = true;
    x.mod[0] = m;
    e.setExpression(0, x);
    reset();
    bends.clear();
    e.start();
    run(e, 150);
    CHECK(bends.empty()); // still in the delay
    run(e, 150);          // 300 ms: halfway up
    CHECK(!bends.empty() && bends.back().first > 1900 && bends.back().first < 2200);
    run(e, 150); // 450: all the way (the square is still up)
    CHECK(bends.back().first == 4095);
    run(e, 768 - 450 + 100); // the next note, 100 ms on: in the delay again
    CHECK(bends.back().first == 0);
    e.stop();
}

// Freeze on some channels only: those hold, keeping their place in the
// rhythm; the others, and the clock, play on.
static void testFreezeSomeChannels()
{
    Engine e = makeEngine();
    e.setGlobalKey(Key{0, 2});
    Rhythm r;
    r.steps = 4;
    r.pulses = 4;
    const uint8_t a[] = { 60, 64, 67 };
    const uint8_t b[] = { 48, 50 };
    for (int ch = 0; ch < 2; ch++)
    {
        e.setRhythm(ch, r);
        Expression x = e.getExpression(ch);
        x.enabled = true;
        x.midiChannel = static_cast<uint8_t>(ch + 1);
        e.setExpression(ch, x);
    }
    e.setNotes(0, a, 3);
    e.setNotes(1, b, 2);
    e.setFreezeMask(0x01);
    reset();
    e.start();
    run(e, 10);
    static Engine scratch;
    e.freeze(scratch);
    CHECK(e.isFrozen() && e.isChannelFrozen(0) && !e.isChannelFrozen(1) && !e.isClockHeld());
    uint8_t steps = 0;
    e.getMorphStep(1, &steps);
    CHECK(steps == 0); // nothing to morph on a channel playing on
    reset();
    run(e, 48 * 4); // a bar: channel 2 plays its four, channel 1 nothing
    int on1 = 0, on2 = 0;
    for (auto& ev : events)
        if (ev.on)
            (ev.channel == 1 ? on1 : on2)++;
    CHECK(on1 == 0 && on2 == 4);
    e.unfreeze();
    // Back in time: the next note on the beat, the one after the held 60.
    reset();
    run(e, 48);
    // (10 + 192 micro-steps in: the beat is 38 on, with channel 2's note.)
    bool got64 = false, beat2 = false;
    for (auto& ev : events)
    {
        got64 |= ev.on && ev.channel == 1 && ev.note == 64 && ev.tick == 38;
        beat2 |= ev.on && ev.channel == 2 && ev.tick == 38;
    }
    CHECK(got64 && beat2);
    // Every channel playing held: the clock is.
    e.setFreezeMask(0xFF);
    e.freeze(scratch);
    CHECK(e.isClockHeld());
    e.unfreeze();
    e.stop();
}

// Further on: Notes ahead 3 goes through the next three, 1000 a note.
static void testFreezeReach()
{
    Output o;
    o.noteOn = onNote;
    o.noteOff = offNote;
    o.pitchBend = onBend;
    o.randomPercent = zeroPercent;
    o.randomBelow = zeroBelow;
    Engine g;
    g.init(o);
    g.setGlobalKey(Key{0, 2});
    Rhythm r;
    r.steps = 4;
    r.pulses = 4;
    g.setRhythm(0, r);
    const uint8_t notes[] = { 60, 64, 67, 72 };
    g.setNotes(0, notes, 4);
    g.setEnabled(0, true);
    g.setBendRange(2);
    CHECK(g.getMorphReach() == 3);
    reset();
    g.start();
    run(g, 10);
    static Engine scratch;
    g.freeze(scratch);
    uint8_t steps = 0;
    g.getMorphStep(0, &steps);
    CHECK(steps == 3);
    g.setMorph(2000);
    CHECK(sounding() == std::set<uint8_t>({ 67 }));
    g.setMorph(9000); // no further than the third
    CHECK(g.getMorph() == 3000 && sounding() == std::set<uint8_t>({ 72 }));
    g.setMorph(1900); // nearest the second: 67, and on from there
    g.unfreeze();
    reset();
    run(g, 48);
    bool got72 = false;
    for (auto& ev : events)
        got72 |= ev.on && ev.note == 72;
    CHECK(got72);
    g.stop();
    g.setMorphReach(9);
    CHECK(g.getMorphReach() == 4);
}

// Freeze's Jump: the notes change as the wheel passes halfway, no bends.
static void testFreezeJump()
{
    Output o;
    o.noteOn = onNote;
    o.noteOff = offNote;
    o.pitchBend = onBend;
    o.randomPercent = zeroPercent;
    o.randomBelow = zeroBelow;
    Engine g;
    g.init(o);
    g.setGlobalKey(Key{0, 2});
    Rhythm r;
    r.steps = 4;
    r.pulses = 4;
    g.setRhythm(0, r);
    const uint8_t notes[] = { 60, 64, 67 };
    g.setNotes(0, notes, 3);
    g.setEnabled(0, true);
    g.setMorphJump(true);
    reset();
    bends.clear();
    g.start();
    run(g, 10);
    static Engine scratch;
    g.freeze(scratch);
    g.setMorph(400);
    CHECK(sounding() == std::set<uint8_t>({ 60 }));
    g.setMorph(600);
    CHECK(sounding() == std::set<uint8_t>({ 64 }) && bends.empty());
    g.setMorph(1600);
    CHECK(sounding() == std::set<uint8_t>({ 67 }) && bends.empty());
    g.unfreeze();
    g.stop();
}

static void testFreezeChord()
{
    // Two chord entries: 60 64 67, then 62 65 69 (ties join a chord).
    Engine e = makeEngine();
    e.setGlobalKey(Key{0, 2});
    Rhythm r;
    r.steps = 4;
    r.pulses = 4;
    e.setRhythm(0, r);
    const uint8_t notes[] = { 60, 64, 67, 62, 65, 69 };
    e.setNotes(0, notes, 6, 0x36);
    e.setEnabled(0, true);
    reset();
    e.start();
    run(e, 10);
    CHECK(sounding() == std::set<uint8_t>({ 60, 64, 67 }));
    static Engine scratch;
    e.freeze(scratch);
    uint8_t next[8];
    CHECK(e.getNextNotesFor(0, next) == 3);
    e.setMorph(500); // two of three voices: 64->65 (a semitone) first, then 60->62
    CHECK(sounding() == std::set<uint8_t>({ 62, 65, 67 }));
    e.setMorph(1000);
    CHECK(sounding() == std::set<uint8_t>({ 62, 65, 69 }));
    e.setMorph(300); // back towards the held chord: one voice moved
    CHECK(sounding() == std::set<uint8_t>({ 60, 65, 67 }));
    e.unfreeze(); // nearer the held chord: back to it, and on as before
    CHECK(sounding() == std::set<uint8_t>({ 60, 64, 67 }));
    reset();
    run(e, 48);
    bool got62 = false;
    for (auto& ev : events)
        got62 |= ev.on && ev.note == 62;
    CHECK(got62);
    e.stop();
}

// Long gates and legato: a note can last up to 8 steps, or hold until the
// next pulse (overlapping it).
static void testLongGatesAndLegato()
{
    // One pulse in 8 steps (48 micro-steps each), gate 300%: three steps.
    Engine e = makeEngine();
    Rhythm r;
    r.steps = 8;
    r.pulses = 1;
    e.setRhythm(0, r);
    e.setEnabled(0, true);
    e.setGate(0, 120); // 100 + 2*10 = 120 -> 300%
    CHECK(gatePercentOf(120) == 300 && gatePercentOf(170) == 800 && gatePercentOf(50) == 50);
    reset();
    e.start();
    run(e, 48 * 8);
    e.stop();
    uint32_t on = 0, off = 0;
    for (auto& ev : events)
        if (ev.channel == 1)
            (ev.on ? on : off) = ev.tick;
    CHECK(on == 0 && off == 144);

    // Legato, 2 pulses in 4 steps (x.x.): each note holds through the rest
    // and the next starts before it ends.
    Engine g = makeSeqEngine(Key{0, 2}, {60, 64});
    Rhythm r2 = g.getRhythm(0);
    r2.pulses = 2;
    g.setRhythm(0, r2);
    g.setGate(0, kGateLegato);
    reset();
    g.start();
    run(g, 48 * 3);
    // 60 on at 0, still on through tick 48 (a rest); at 96: 64 on, then 60 off.
    std::vector<Event> seen = events;
    CHECK(seen.size() == 3);
    if (seen.size() == 3)
    {
        CHECK(seen[0].on && seen[0].note == 60 && seen[0].tick == 0);
        CHECK(seen[1].on && seen[1].note == 64 && seen[1].tick == 96);
        CHECK(!seen[2].on && seen[2].note == 60 && seen[2].tick == 96);
    }
    g.stop();
    CHECK(sounding().empty());

    // The same note again, legato: released, then struck (no double note-on).
    Engine h = makeSeqEngine(Key{0, 2}, {60});
    h.setGate(0, kGateLegato);
    reset();
    h.start();
    run(h, 48 * 2);
    h.stop();
    CHECK(events.size() >= 3 && events[0].on && !events[1].on && events[2].on && events[1].tick == 48 &&
          events[2].tick == 48);
}

static void testShiftInScaleSteps()
{
    Engine e = makeSeqEngine(Key{0, 2}, {60}); // C major
    e.setGlobalKey(Key{0, 2});
    Expression x = e.getExpression(0);
    x.shift.on = true;
    x.shift.length = 2;
    x.shift.units = ShiftUnits::scaleSteps;
    x.shift.step[0] = 2;  // C -> E
    x.shift.step[1] = -1; // C -> B
    e.setExpression(0, x);
    CHECK((playSeq(e, 2) == std::vector<uint8_t>{64, 59}));
}

static void testShiftCountsTowardsRepeatLength()
{
    Engine e = makeSeqEngine(Key{0, 1}, {60});
    Expression x = e.getExpression(0);
    x.shift.on = true;
    x.shift.length = 3; // 3 steps against a 4-step rhythm: 12 steps
    e.setExpression(0, x);
    e.start();
    CHECK(e.repeatLength(0) == 12u * kMicroStepsPerStep);
    e.stop();
}

// Spread: the outer notes move out an octave a level, the ones between in
// proportion, a middle note staying; order in the array doesn't matter.
static void testChordSpread()
{
    uint8_t triad[3] = { 64, 60, 67 }; // E C G
    spreadChord(triad, 3, 1);
    CHECK(triad[0] == 64 && triad[1] == 48 && triad[2] == 79);
    uint8_t seventh[4] = { 60, 64, 67, 71 };
    spreadChord(seventh, 4, 1); // outer an octave, inner stay
    CHECK(seventh[0] == 48 && seventh[1] == 64 && seventh[2] == 67 && seventh[3] == 83);
    uint8_t wide[4] = { 60, 64, 67, 71 };
    spreadChord(wide, 4, 2); // outer two, inner one
    CHECK(wide[0] == 36 && wide[1] == 52 && wide[2] == 79 && wide[3] == 95);
    uint8_t same[3] = { 60, 64, 67 };
    spreadChord(same, 3, 0);
    CHECK(same[0] == 60 && same[1] == 64 && same[2] == 67);
    uint8_t high[2] = { 120, 124 };
    spreadChord(high, 2, 3); // kept on the keyboard
    CHECK(high[0] == 84 && high[1] <= 127 && high[1] % 12 == 124 % 12);
    CHECK(std::string(chordSpreadName(0)) == "Close" && std::string(chordSpreadName(3)) == "Widest");
}

static int pcsOf(const uint8_t* n, int count)
{
    int mask = 0;
    for (int i = 0; i < count; i++)
        mask |= 1 << (n[i] % 12);
    return mask;
}
static int lowest(const uint8_t* n, int count)
{
    int lo = 127;
    for (int i = 0; i < count; i++)
        lo = n[i] < lo ? n[i] : lo;
    return lo;
}
static int upperMovement(const uint8_t* a, const uint8_t* b, int count)
{
    // Both sorted, without the lowest: how far the upper voices moved.
    std::vector<int> x(a, a + count), y(b, b + count);
    std::sort(x.begin(), x.end());
    std::sort(y.begin(), y.end());
    int total = 0;
    for (int i = 1; i < count; i++)
        total += std::abs(x[i] - y[i]);
    return total;
}

// Voice leading: the bass and the chord's notes stay, the upper voices go
// to the places nearest the last chord's.
static void testVoiceLeadChord()
{
    // C (C4 E4 G4) to F stacked in root position (F4 A4 C5): F stays the
    // bass; A and C find E and G's places: A4, C5 (as given; nothing nearer).
    const uint8_t c[3] = {60, 64, 67};
    uint8_t f[3] = {65, 69, 72};
    voiceLeadChord(c, 3, f, 3);
    CHECK(f[0] == 65 && f[1] == 69 && f[2] == 72);

    // G7 (G3 B3 D4 F4) to C7 in root position (C4 E4 G4 Bb4): the upper
    // voices move by step (B->C is the bass's; D->E? no: F->E, D->...): the
    // result keeps C as bass, the same notes, moves less than as given, and
    // every upper voice is above the bass.
    const uint8_t g7[4] = {55, 59, 62, 65};
    uint8_t c7[4] = {60, 64, 67, 70};
    const uint8_t given[4] = {60, 64, 67, 70};
    voiceLeadChord(g7, 4, c7, 4);
    CHECK(c7[0] == 60);
    CHECK(pcsOf(c7, 4) == pcsOf(given, 4));
    CHECK(upperMovement(g7, c7, 4) <= upperMovement(g7, given, 4));
    for (int i = 1; i < 4; i++)
        CHECK(c7[i] > 60);

    // A root-position walk round the circle of fifths, led each time: the
    // chords' notes are right, the bass is the given root, nothing drifts
    // more than an octave from where the chords were given, and the upper
    // voices move less in all than the blocks do.
    uint8_t prev[3] = {60, 64, 67};
    uint8_t prevBlock[3] = {60, 64, 67};
    int ledMoves = 0, blockMoves = 0;
    const int roots[] = {65, 59, 64, 57, 62, 55, 60, 65, 59, 64, 57, 62, 55, 60}; // F B E A D G C...
    for (int root : roots)
    {
        // Diatonic triads in C major: stacked thirds in the key.
        static const int major[7] = {0, 2, 4, 5, 7, 9, 11};
        int deg = 0;
        for (int d = 0; d < 7; d++)
            if (major[d] == root % 12)
                deg = d;
        uint8_t block[3];
        for (int t = 0; t < 3; t++)
        {
            const int d = deg + 2 * t;
            block[t] = static_cast<uint8_t>(root - major[deg] + major[d % 7] + 12 * (d / 7));
        }
        uint8_t led[3] = {block[0], block[1], block[2]};
        voiceLeadChord(prev, 3, led, 3);
        CHECK(pcsOf(led, 3) == pcsOf(block, 3));
        CHECK(lowest(led, 3) == block[0]);
        int sumLed = 0, sumBlock = 0;
        for (int t = 1; t < 3; t++)
        {
            sumLed += led[t];
            sumBlock += block[t];
        }
        CHECK(std::abs(sumLed - sumBlock) / 2 <= 12);
        ledMoves += upperMovement(prev, led, 3);
        blockMoves += upperMovement(prevBlock, block, 3);
        for (int t = 0; t < 3; t++)
        {
            prev[t] = led[t];
            prevBlock[t] = block[t];
        }
    }
    CHECK(ledMoves < blockMoves);

    // Triad to seventh (more voices than before) and back: still the chord's
    // notes, the bass kept, no two voices on one note.
    uint8_t seventh[4] = {62, 65, 69, 72}; // Dm7
    voiceLeadChord(c, 3, seventh, 4);
    CHECK(pcsOf(seventh, 4) == ((1 << 2) | (1 << 5) | (1 << 9) | (1 << 0)) && seventh[0] == 62);
    for (int i = 0; i < 4; i++)
        for (int j = i + 1; j < 4; j++)
            CHECK(seventh[i] != seventh[j]);
    uint8_t back[3] = {67, 71, 74}; // G
    voiceLeadChord(seventh, 4, back, 3);
    CHECK(pcsOf(back, 3) == ((1 << 7) | (1 << 11) | (1 << 2)) && back[0] == 67);

    // Nothing to lead from, or a single note: left alone.
    uint8_t alone[3] = {60, 64, 67};
    voiceLeadChord(c, 1, alone, 3);
    CHECK(alone[0] == 60 && alone[1] == 64 && alone[2] == 67);
}

// On a channel: a SEQ of C F G C playing triads moves its upper voices less
// with voice leading on, the same notes (by pitch class) and bass either way.
static void testVoiceLeadOnAChannel()
{
    auto chords = [](bool lead) {
        Engine e = makeSeqEngine(Key{0, 2}, {60, 65, 67, 60});
        Expression x = e.getExpression(0);
        x.chord = ChordType::triad;
        x.chordChance = 100;
        x.voiceLead = lead;
        e.setExpression(0, x);
        reset();
        e.start();
        run(e, 48 * 8);
        e.stop();
        std::vector<std::vector<uint8_t>> out;
        uint32_t at = 0xFFFFFFFF;
        for (auto& ev : events)
            if (ev.on && ev.channel == 1)
            {
                if (ev.tick != at)
                    out.push_back({});
                at = ev.tick;
                out.back().push_back(ev.note);
            }
        return out;
    };
    const auto block = chords(false), led = chords(true);
    CHECK(block.size() == 8 && led.size() == 8);
    if (block.size() != 8 || led.size() != 8)
        return;
    int blockMoves = 0, ledMoves = 0;
    for (size_t i = 0; i < 8; i++)
    {
        CHECK(block[i].size() == 3 && led[i].size() == 3);
        CHECK(pcsOf(block[i].data(), 3) == pcsOf(led[i].data(), 3));
        CHECK(lowest(block[i].data(), 3) == lowest(led[i].data(), 3));
        if (i > 0)
        {
            blockMoves += upperMovement(block[i - 1].data(), block[i].data(), 3);
            ledMoves += upperMovement(led[i - 1].data(), led[i].data(), 3);
        }
    }
    CHECK(ledMoves < blockMoves);
    // The first chord, with nothing before it, is as given.
    CHECK(block[0] == led[0]);
}

// Held notes at a key change: a C major chord (C E G), held legato, when a
// progression moves to Ab major (Ab Bb C Db Eb F G): release clashing lets
// E go at the change and keeps C and G; keep holds all three; release all
// lets all go; Freeze holds them whatever.
static void testHeldNotesAtAKeyChange()
{
    auto run = [](HeldNotes held, bool freeze) {
        Engine e = makeSeqEngine(Key{0, 2}, {60, 64, 67});
        Rhythm r = e.getRhythm(0);
        r.steps = 32; // one pulse, then 31 rests: held to the next (legato)
        r.pulses = 1;
        e.setRhythm(0, r);
        const uint16_t chord = (1u << 1) | (1u << 2); // the three as one entry
        const uint8_t notes[3] = {60, 64, 67};
        e.setNotes(0, notes, 3, chord);
        e.setGate(0, kGateLegato);
        e.setHeldNotes(held);
        Progression p;
        p.count = 2;
        p.slot[0] = {0, 2, 4}; // C major, a bar
        p.slot[1] = {8, 2, 4}; // Ab major
        e.startProgression(p);
        reset();
        e.start();
        uint32_t change = 0;
        Engine scratch;
        for (uint32_t t = 0; t < 48 * 30; t++)
        {
            const Key before = e.getActiveGlobalKey();
            e.onMicroStep();
            now++;
            if (!change && e.getActiveGlobalKey().root != before.root)
                change = now - 1;
            if (freeze && t == 48 * 2)
                e.freeze(scratch);
        }
        std::map<uint8_t, uint32_t> offAt;
        for (auto& ev : events)
            if (!ev.on && ev.channel == 1 && !offAt.count(ev.note))
                offAt[ev.note] = ev.tick;
        e.stop();
        return std::make_pair(change, offAt);
    };
    {
        auto [change, off] = run(HeldNotes::releaseClashing, false);
        CHECK(change > 0);
        CHECK(off.count(64) && off[64] == change);           // E clashes: off at the change
        CHECK(!off.count(60) || off[60] > change);           // C fits: rings on
        CHECK(!off.count(67) || off[67] > change);           // G fits
    }
    {
        auto [change, off] = run(HeldNotes::keep, false);
        CHECK(!off.count(64) || off[64] > change);
    }
    {
        auto [change, off] = run(HeldNotes::releaseAll, false);
        CHECK(off.count(60) && off[60] == change && off.count(64) && off[64] == change && off.count(67) &&
              off[67] == change);
    }
    {
        // Frozen before the change: the clock holds, nothing's let go.
        auto [change, off] = run(HeldNotes::releaseClashing, true);
        CHECK(!off.count(64));
    }
    CHECK(Engine().getHeldNotes() == HeldNotes::releaseClashing);
}

// Note order on the generated runs: Back descends a scale or arp, Pong
// bounces a one-way run, Rand plays scale notes in no order; Fwd as before.
static void testOrderOnScalesAndArps()
{
    auto play = [](NoteMode mode, NoteDirection dir, int n, uint8_t (*below)(uint8_t) = zeroBelow) {
        reset();
        Engine e = makeGeneratedEngine(mode, below);
        e.setGlobalKey(Key{0, 2}); // C major
        e.setDirection(0, dir);
        e.start();
        run(e, 48 * static_cast<uint32_t>(n));
        e.stop();
        return playedNotes();
    };
    CHECK((play(NoteMode::scaleUp, NoteDirection::forward, 8) == std::vector<uint8_t>{36, 38, 40, 41, 43, 45, 47, 36}));
    CHECK((play(NoteMode::scaleUp, NoteDirection::backward, 8) == std::vector<uint8_t>{36, 47, 45, 43, 41, 40, 38, 36}));
    CHECK((play(NoteMode::scaleUp, NoteDirection::pingPong, 10) ==
           std::vector<uint8_t>{36, 38, 40, 41, 43, 45, 47, 45, 43, 41}));
    // Up and down, the other way round: down first (from the bottom, it
    // turns at once), then up.
    const auto downUp = play(NoteMode::scaleUpDown, NoteDirection::backward, 9);
    CHECK((downUp == std::vector<uint8_t>{36, 38, 40, 41, 43, 45, 47, 45, 43}));
    // Random: scale notes, not a run.
    const auto rand = play(NoteMode::scaleUp, NoteDirection::random, 16, lcgBelow);
    bool allIn = true, ordered = true;
    for (size_t i = 0; i < rand.size(); i++)
    {
        allIn &= inScale(rand[i], 0, 2);
        if (i > 0 && rand[i] != (rand[i - 1] == 47 ? 36 : 0) && rand[i] <= rand[i - 1])
            ordered = false;
    }
    CHECK(allIn && !ordered);
    // Arps: Back descends the chord's tones.
    const auto arp = play(NoteMode::arpUp, NoteDirection::backward, 5);
    CHECK(arp.size() == 5 && arp[1] > arp[2] && arp[2] > arp[3]);
    const auto arpFwd = play(NoteMode::arpUp, NoteDirection::forward, 4);
    CHECK(arpFwd.size() == 4 && arpFwd[0] < arpFwd[1] && arpFwd[1] < arpFwd[2]);
}

// Scale patterns: in 3s (and 4s, 5s) groups climb a step at a time; 4ths
// and 5ths stack across the range; Order turns them round.
static void testScalePatterns()
{
    auto play = [](NoteMode mode, NoteDirection dir, int n, uint8_t range = 1) {
        reset();
        Engine e = makeGeneratedEngine(mode, zeroBelow);
        e.setGlobalKey(Key{0, 2}); // C major, from C (36)
        e.setDirection(0, dir);
        Expression x = e.getExpression(0);
        x.range = range;
        e.setExpression(0, x);
        e.start();
        run(e, 48 * static_cast<uint32_t>(n));
        e.stop();
        return playedNotes();
    };
    CHECK((play(NoteMode::scale3s, NoteDirection::forward, 9) ==
           std::vector<uint8_t>{36, 38, 40, 38, 40, 41, 40, 41, 43}));
    // Back: down in 3s from the top.
    CHECK((play(NoteMode::scale3s, NoteDirection::backward, 7) ==
           std::vector<uint8_t>{36, 47, 45, 43, 45, 43, 41}));
    CHECK((play(NoteMode::scale4s, NoteDirection::forward, 8) ==
           std::vector<uint8_t>{36, 38, 40, 41, 38, 40, 41, 43}));
    CHECK((play(NoteMode::scale5s, NoteDirection::forward, 6) == std::vector<uint8_t>{36, 38, 40, 41, 43, 38}));
    // The last group ends at the top, then it starts again.
    const auto threes = play(NoteMode::scale3s, NoteDirection::forward, 16);
    CHECK(threes.size() == 16 && threes[14] == 47 && threes[15] == 36);
    // 4ths and 5ths over two octaves: C F B E A, C G D A.
    CHECK((play(NoteMode::arp4ths, NoteDirection::forward, 6, 2) ==
           std::vector<uint8_t>{36, 41, 47, 52, 57, 36}));
    CHECK((play(NoteMode::arp5ths, NoteDirection::forward, 5, 2) == std::vector<uint8_t>{36, 43, 50, 57, 36}));
    CHECK((play(NoteMode::arp4ths, NoteDirection::pingPong, 8, 2) ==
           std::vector<uint8_t>{36, 41, 47, 52, 57, 52, 47, 41}));
    CHECK(std::string(noteModeName(NoteMode::scale4s)) == "Scale in 4s");
}

// Groove: Avoid makes a bass rest under the kick; Swing puts every second
// step late; Lay back every step; ghost pulses play softly on rests.
static void testGroove()
{
    auto ons = [](uint8_t channel) {
        std::vector<Event> out;
        for (auto& ev : events)
            if (ev.on && ev.channel == channel)
                out.push_back(ev);
        return out;
    };
    // Kick: four on the floor (channel 1, MIDI 1); bass: every 16th
    // (channel 2, MIDI 2), avoiding channel 1.
    {
        Engine e = makeSeqEngine(Key{0, 2}, {36});
        Rhythm kick = e.getRhythm(0);
        kick.steps = 16;
        kick.pulses = 4;
        e.setRhythm(0, kick);
        Rhythm bass = kick;
        bass.pulses = 16;
        e.setRhythm(1, bass);
        const uint8_t n[1] = {48};
        e.setNotes(1, n, 1);
        e.setEnabled(1, true);
        e.setMidiChannel(1, 2);
        Expression x = e.getExpression(1);
        x.avoid = 1;
        e.setExpression(1, x);
        reset();
        e.start();
        run(e, 48 * 16);
        e.stop();
        const auto k = ons(1), b = ons(2);
        CHECK(k.size() == 4 && b.size() == 12);
        for (auto& kb : k)
            for (auto& bb : b)
                CHECK(kb.tick != bb.tick);
    }
    // Swing 7: every second 16th half a step (24 micro-steps) late.
    {
        Engine e = makeSeqEngine(Key{0, 2}, {60});
        Expression x = e.getExpression(0);
        x.swing = 7;
        e.setExpression(0, x);
        reset();
        e.start();
        run(e, 48 * 4);
        e.stop();
        const auto on = ons(1);
        CHECK(on.size() == 4 && on[0].tick == 0 && on[1].tick == 48 + 24 && on[2].tick == 96 && on[3].tick == 144 + 24);
    }
    // Lay back 3: every step 3 micro-steps late.
    {
        Engine e = makeSeqEngine(Key{0, 2}, {60});
        Expression x = e.getExpression(0);
        x.layBack = 3;
        e.setExpression(0, x);
        reset();
        e.start();
        run(e, 48 * 4);
        e.stop();
        const auto on = ons(1);
        CHECK(on.size() == 4 && on[0].tick == 3 && on[1].tick == 51 && on[3].tick == 147);
    }
    // Ghosts: 4 pulses and 4 ghost pulses in 16: the main notes as before,
    // ghost notes only on rests, much softer.
    {
        Engine e = makeSeqEngine(Key{0, 2}, {38});
        Rhythm r = e.getRhythm(0);
        r.steps = 16;
        r.pulses = 4;
        e.setRhythm(0, r);
        e.setGate(0, 20);
        Expression x = e.getExpression(0);
        x.ghostPulses = 4;
        e.setExpression(0, x);
        reset();
        e.start();
        run(e, 48 * 16);
        e.stop();
        const auto on = ons(1);
        int loud = 0, soft = 0;
        for (auto& ev : on)
        {
            const uint32_t step = ev.tick / 48;
            if (ev.velocity >= 90)
            {
                loud++;
                CHECK(isPulse(16, 4, 0, static_cast<uint8_t>(step)));
            }
            else
            {
                soft++;
                CHECK(ev.velocity <= 30 && !isPulse(16, 4, 0, static_cast<uint8_t>(step)));
            }
        }
        CHECK(loud == 4 && soft == 4);
    }
}

// Grace notes: a Grace lane's step plays its notes on the beat, the pulse's
// note after them (kGraceMicroSteps each), softer; every other pulse (per
// pulse, length 2) here. Notes on and off balance, even stopped mid-grace.
static void testGraceNotes()
{
    auto ons = [] {
        std::vector<Event> out;
        for (auto& ev : events)
            if (ev.on)
                out.push_back(ev);
        return out;
    };
    auto balanced = [] {
        int open = 0;
        for (auto& ev : events)
            open += ev.on ? 1 : -1;
        return open == 0;
    };
    auto withGrace = [](Engine& e, std::vector<int8_t> steps, ShiftAdvance advance) {
        Expression x = e.getExpression(0);
        Lane& g = x.lanes[static_cast<int>(LaneKind::grace)];
        g.on = true;
        g.advance = advance;
        g.length = static_cast<uint8_t>(steps.size());
        for (size_t i = 0; i < steps.size(); i++)
            g.step[i] = steps[i];
        e.setExpression(0, x);
    };
    constexpr uint32_t G = kGraceMicroSteps;
    // From the step above, every other note.
    {
        Engine e = makeSeqEngine(Key{0, 2}, {60});
        withGrace(e, {static_cast<int8_t>(Grace::up1), kLaneNone}, ShiftAdvance::perPulse);
        reset();
        e.start();
        run(e, 48 * 4);
        e.stop();
        const auto on = ons();
        CHECK(on.size() == 6);
        if (on.size() == 6)
        {
            CHECK(on[0].note == 62 && on[0].tick == 0 && on[0].velocity == 75);
            CHECK(on[1].note == 60 && on[1].tick == G && on[1].velocity == 100);
            CHECK(on[2].note == 60 && on[2].tick == 48);
            CHECK(on[3].note == 62 && on[3].tick == 96);
            CHECK(on[4].note == 60 && on[4].tick == 96 + G);
            CHECK(on[5].note == 60 && on[5].tick == 144);
        }
        // The grace ends as its note starts.
        CHECK(events.size() > 2 && !events[1].on && events[1].note == 62 && events[1].tick == G);
        CHECK(balanced());
    }
    // A turn: above, the note, below, then the note.
    {
        Engine e = makeSeqEngine(Key{0, 2}, {60});
        withGrace(e, {static_cast<int8_t>(Grace::turn)}, ShiftAdvance::perPulse);
        reset();
        e.start();
        run(e, 48);
        e.stop();
        const auto on = ons();
        CHECK(on.size() == 4 && on[0].note == 62 && on[1].note == 60 && on[2].note == 59 && on[3].note == 60);
        CHECK(on.size() == 4 && on[1].tick == G && on[2].tick == 2 * G && on[3].tick == 3 * G);
        CHECK(balanced());
    }
    // Lead is a semitone below whatever the scale; Dn1 the step below.
    {
        Engine e = makeSeqEngine(Key{0, 2}, {62});
        withGrace(e, {static_cast<int8_t>(Grace::lead), static_cast<int8_t>(Grace::down1)}, ShiftAdvance::perPulse);
        reset();
        e.start();
        run(e, 96);
        e.stop();
        const auto on = ons();
        CHECK(on.size() == 4 && on[0].note == 61 && on[2].note == 60 && on[3].note == 62);
    }
    // Short steps: the graces shrink to fit half of one (1/32: 24, so 4
    // each for three).
    {
        Engine e = makeSeqEngine(Key{0, 2}, {60});
        Rhythm r = e.getRhythm(0);
        r.division = Division::d1_32;
        e.setRhythm(0, r);
        withGrace(e, {static_cast<int8_t>(Grace::up3)}, ShiftAdvance::perPulse);
        reset();
        e.start();
        run(e, 24);
        e.stop();
        const auto on = ons();
        CHECK(on.size() == 4 && on[0].note == 65 && on[1].note == 64 && on[2].note == 62 && on[3].note == 60);
        CHECK(on.size() == 4 && on[3].tick == 12);
    }
    // Stopped mid-grace: nothing left on, and the note never comes.
    {
        Engine e = makeSeqEngine(Key{0, 2}, {60});
        withGrace(e, {static_cast<int8_t>(Grace::up2)}, ShiftAdvance::perPulse);
        reset();
        e.start();
        run(e, G + 2);
        e.stop();
        run(e, 48);
        CHECK(ons().size() == 2 && balanced());
    }
    // Muted mid-grace: the same.
    {
        Engine e = makeSeqEngine(Key{0, 2}, {60});
        withGrace(e, {static_cast<int8_t>(Grace::up2)}, ShiftAdvance::perPulse);
        reset();
        e.start();
        run(e, 2);
        e.setMuted(0, true);
        run(e, 46);
        e.stop();
        CHECK(ons().size() == 1 && balanced());
    }
    // A chord: the graces lead into its top note.
    {
        Engine e = makeSeqEngine(Key{0, 2}, {60});
        {
            Expression x = e.getExpression(0);
            x.chord = ChordType::triad;
            e.setExpression(0, x);
        }
        withGrace(e, {static_cast<int8_t>(Grace::up1)}, ShiftAdvance::perPulse);
        reset();
        e.start();
        run(e, 48);
        e.stop();
        const auto on = ons();
        CHECK(on.size() == 4 && on[0].note == 69 && on[0].tick == 0 && on[1].tick == G);
        CHECK(balanced());
    }
}

// A progression queued while playing starts at the launch point (a bar
// line) and changes chord on beat 1 of the bars after, not beat 2.
static void testQueuedProgressionChangesOnTheBar()
{
    Engine e = makeSeqEngine(Key{0, 2}, {60});
    e.setLaunch(Launch::bar);
    Progression p;
    p.count = 2;
    p.slot[0] = {0, 2, 4}; // I, a bar
    p.slot[1] = {5, 2, 4}; // IV, a bar
    reset();
    e.start();
    run(e, 100); // part way into the first bar
    e.queueProgression(&p);
    std::vector<uint32_t> changes;
    Key last = e.getActiveGlobalKey();
    for (uint32_t t = 0; t < 768 * 4; t++)
    {
        e.onMicroStep();
        now++;
        const Key k = e.getActiveGlobalKey();
        if (k.root != last.root || k.scale != last.scale)
            changes.push_back(now - 1);
        last = k;
    }
    e.stop();
    // C major is already the key, so the first change is to IV at bar 3's
    // beat 1 (tick 1536), then back to I at bar 4's (2304), and so on.
    CHECK(changes.size() >= 2);
    for (uint32_t t : changes)
        CHECK(t % 768 == 0);
}

int main()
{
    testChordSpread();
    testScalePatterns();
    testDyads();
    testTransformNotes();
    testProgressionFit();
    testQueuedProgressionChangesOnTheBar();
    testGroove();
    testGraceNotes();
    testOrderOnScalesAndArps();
    testHeldNotesAtAKeyChange();
    testVoiceLeadChord();
    testVoiceLeadOnAChannel();
    testShiftPerStepDriftsAgainstTheRhythm();
    testShiftPerPulseSkipsRests();
    testShiftPerCycleHoldsForTheCycle();
    testChordLanePerPulse();
    testDivisionLanePerCycle();
    testModeLaneAndNone();
    testSamplerOutput();
    testSampleLane();
    testPulsesLane();
    testModeOverride();
    testFreezeJump();
    testChordOverride();
    testPulseBoost();
    testHeat();
    testRangeLift();
    testFreezeOctaves();
    testOverrideMasks();
    testProgression();
    testKeyChange();
    testOwnKeyIgnoresOverrides();
    testProgressionVoicing();
    testNotePoolAndLastNotes();
    testShiftedNoteShown();
    testStepsByHand();
    testFreezeGlide();
    testFreezeChord();
    testFreezeReach();
    testFreezeSomeChannels();
    testFinePitchFreeRate();
    testFinePitchDelay();
    testLongGatesAndLegato();
    testShiftInScaleSteps();
    testShiftCountsTowardsRepeatLength();
    testMuteAtLaunch();
    testSineIsBipolarAndBarLocked();
    testPhaseOffset();
    testModAmountScalesAnother();
    testModRateSpeedsAnotherUp();
    testTwoModulatorsOnOneCcAddUp();
    testAccentOnVelocity();
    testAccentOnPitchIsAnOctave();
    testAutoRotate();
    testEnvelopeDecays();
    testCcSquareLfo();
    testScaleUpWithTriads();
    testArps();
    testChordChance();
    testSeqChordEntries();
    testSeqOwnIgnoresGlobalKey();
    testSeqFollowMovesWithTheRoot();
    testSeqFollowSnapsToTheScale();
    testSeqOffsetAndTranspose();
    testTransposeGeneratedMode();
    testStagedChangesWaitForCommit();
    testImmediateExpressionPlaysNow();
    testCommitOneChannel();
    testLaunchBeat();
    testMuteIsNeverStaged();
    testStagedGlobalKey();
    testScaleUpInCMajor();
    testScaleUpDownAndOffsetKey();
    testRandomAndWalkStayInKeyAndRange();
    testGlobalKeyWaitsForBar();
    testNoteEditsApplyImmediately();
    testPatterns();
    testTimingAndGate();
    testFullGateReleasesBeforeNextNote();
    testBarQueuedChange();
    testStoppedChangeAppliesImmediately();
    testNoteSequenceAndMute();
    testProbabilityAndDisabled();
    testDivisions();
    if (failures == 0)
        std::printf("all euclid engine tests passed\n");
    return failures == 0 ? 0 : 1;
}
