// Roles (from EUCLID Pocket): what each channel is for, on its Role row:
// Bed, Bass, Melody or Drums (euclid::ChannelRole, saved in the set).
//   Insert on the Role row sets the channel up for it (staged like any edit:
//     Rec applies it, Shift + Insert at once).
//   Hold a channel key and press Shift: every channel with its role goes
//     out, or back if they all are, at the launch point. Hold keys of two
//     roles (a bed's and a melody's: the groove alone) for both.

#include "euclidParams/euclidParams.h"

#include "euclid/euclidEngine.h"

#include <stdio.h>
#include <string.h>

namespace
{
// GM drum notes by a channel's name, for a Drums channel's note.
uint8_t drumNoteFor(const char* name)
{
    struct Drum
    {
        const char* name;
        uint8_t note;
    };
    static const Drum kDrums[] = { { "Kick", 36 },  { "Snare", 38 }, { "Clap", 39 },   { "Hat", 42 },
                                   { "Open", 46 },  { "Tom", 45 },   { "Rim", 37 },    { "Shaker", 70 },
                                   { "Cymbal", 49 }, { "Perc", 56 } };
    if (name != nullptr)
        for (const Drum& d : kDrums)
            if (strcmp(d.name, name) == 0)
                return d.note;
    return 36;
}
} // namespace

// Insert on the Role row: the channel set up as its role. Its rhythm, mode,
// chords, feel and modulators are replaced; its MIDI channel, output and
// name stay.
void cEuclidParams::setUpRole(uint8_t ch)
{
    const euclid::ChannelRole role = euclidEngine.getRole(ch);
    if (role == euclid::ChannelRole::none)
    {
        showMessage("Pick a role, then Insert sets it up");
        return;
    }
    euclid::Expression x = euclidEngine.getExpression(ch);
    euclid::Rhythm r = euclidEngine.getRhythm(ch);
    const euclid::Key key = euclidEngine.getGlobalKey();
    x.enabled = true;
    x.chordChance = 100;
    x.chordSpread = 0;
    x.voiceLead = false;
    x.transpose = 0;
    x.probability = 100;
    for (euclid::Mod& m : x.mod)
        m = euclid::Mod();
    r.rotation = 0;
    r.forceOn = 0;
    r.forceOff = 0;
    switch (role)
    {
        case euclid::ChannelRole::bed: // slow, held, voice-led sevenths
            r.mode = euclid::NoteMode::walk;
            r.division = euclid::Division::d1_4;
            r.steps = 8;
            r.pulses = 2;
            x.chord = euclid::ChordType::seventh;
            x.voiceLead = true;
            x.chordSpread = 1;
            x.gate = euclid::kGateLegato;
            x.octave = 4;
            x.range = 1;
            x.velocity = 80;
            break;
        case euclid::ChannelRole::bass: // roots and fifths, low, in eighths
        {
            r.mode = euclid::NoteMode::seq;
            r.division = euclid::Division::d1_8;
            r.steps = 16;
            r.pulses = 5;
            const uint8_t root = static_cast<uint8_t>(36 + key.root);
            const uint8_t notes[4] = { root, root, static_cast<uint8_t>(root + 7), root };
            euclidEngine.setRhythm(ch, r);
            euclidEngine.setNotes(ch, notes, 4);
            r = euclidEngine.getRhythm(ch);
            x.chord = euclid::ChordType::single;
            x.gate = 60;
            x.velocity = 100;
            break;
        }
        case euclid::ChannelRole::melody: // a walking line up high, accented
        {
            r.mode = euclid::NoteMode::walk;
            r.division = euclid::Division::d1_16;
            r.steps = 16;
            r.pulses = 7;
            x.chord = euclid::ChordType::single;
            x.gate = 50;
            x.octave = 5;
            x.range = 2;
            x.velocity = 95;
            x.probability = 85;
            euclid::Mod& accent = x.mod[0];
            accent.dest = euclid::ModDest::velocity;
            accent.shape = euclid::ModShape::euclidAccent;
            accent.amount = 35;
            accent.steps = 16;
            accent.pulses = 4;
            break;
        }
        default: // drums: one note (by its name: Kick, Snare, Hat...), four on the floor
        {
            r.mode = euclid::NoteMode::seq;
            r.division = euclid::Division::d1_16;
            r.steps = 16;
            r.pulses = 4;
            const uint8_t note = drumNoteFor(euclidEngine.getNameShown(ch));
            euclidEngine.setRhythm(ch, r);
            euclidEngine.setNotes(ch, &note, 1);
            r = euclidEngine.getRhythm(ch);
            x.chord = euclid::ChordType::single;
            x.gate = 20;
            x.velocity = 110;
            break;
        }
    }
    euclidEngine.setRhythm(ch, r);
    euclidEngine.setExpression(ch, x);
    char text[48];
    snprintf(text, sizeof(text), "Channel %d set up as %s%s", ch + 1, euclid::channelRoleName(role),
             euclidEngine.hasStagedChange(ch) ? ": Rec to apply" : "");
    showMessage(text);
}

// Shift with channel keys held: the channels with their roles out, or back
// in if they all are, at the launch point.
void cEuclidParams::muteRoles(uint8_t keys)
{
    uint8_t roles = 0; // bit per role
    for (uint8_t ch = 0; ch < euclid::kChannels; ch++)
        if ((keys >> ch) & 1u)
        {
            const euclid::ChannelRole r = euclidEngine.getRole(ch);
            if (r != euclid::ChannelRole::none)
                roles = static_cast<uint8_t>(roles | (1u << static_cast<uint8_t>(r)));
        }
    if (roles == 0)
    {
        showMessage("No role: set one on the channel's Role row");
        return;
    }
    uint8_t mask = 0;
    bool allMuted = true;
    for (uint8_t ch = 0; ch < euclid::kChannels; ch++)
        if ((roles >> static_cast<uint8_t>(euclidEngine.getRole(ch))) & 1u)
        {
            mask = static_cast<uint8_t>(mask | (1u << ch));
            allMuted = allMuted && euclidEngine.getExpression(ch).muted;
        }
    for (uint8_t ch = 0; ch < euclid::kChannels; ch++)
        if ((mask >> ch) & 1u)
            euclidEngine.setMutedAtLaunch(ch, !allMuted);

    char text[48];
    size_t n = 0;
    text[0] = 0;
    for (uint8_t r = 1; r < static_cast<uint8_t>(euclid::ChannelRole::count); r++)
        if ((roles >> r) & 1u)
            n += static_cast<size_t>(snprintf(text + n, sizeof(text) - n, "%s%s", n > 0 ? " + " : "",
                                              euclid::channelRoleName(static_cast<euclid::ChannelRole>(r))));
    snprintf(text + n, sizeof(text) - n, " %s%s", allMuted ? "back in" : "out",
             euclidEngine.isRunning() ? " at the launch point" : "");
    showMessage(text);
    refreshChannels();
}
