#!/usr/bin/env python3
"""Generate the E-mu Proteus/2 preset definition (Proteus2.syn) from Edisyn.

Edisyn (https://github.com/eclab/edisyn, Apache License 2.0, by Sean Luke)
has a tested Proteus 1/2/3 editor. This reads its EmuProteus.java for:
  - the order of its parameters list, which is each parameter's number in a
    parameter change (F0 18 04 id 03 pl ph vl vh F7: 14-bit, LSB first,
    values in two's complement);
  - the Proteus/2 instrument names and the numbers they're sent as
    (PROTEUS_2_MAPPING: not in order, so the definition maps them);
  - the choice lists (LFO shapes, modulation sources and destinations...).
The ranges are Edisyn's controls', written out below by hand (Edisyn makes
many of them in loops).

A Proteus can't send its current preset as one block, but (from the
Proteus 1/2/3 operation manual's MIDI specifications) it answers a
parameter value request (F0 18 04 dd 02 pl pm F7) for the preset playing
with the value (F0 18 04 dd 03 pl pm vl vm F7), so getting the preset
asks for each setting in turn.

Usage: edisyn_proteus2.py path/to/edisyn/synth/emuproteus/EmuProteus.java > Proteus2.syn
"""

import re
import sys


def string_array(src, name):
    m = re.search(name + r"\s*=\s*(?:new String\[\])?\s*\{(.*?)\};", src, re.S)
    if not m:
        raise SystemExit("can't find " + name)
    return re.findall(r'"([^"]*)"', re.sub(r"//[^\n]*", "", m.group(1)))


def int_array(src, name):
    m = re.search(name + r"\s*=\s*new int\[\]\s*\{(.*?)\};", src, re.S)
    return [int(x, 0) for x in re.findall(r"0x[0-9A-Fa-f]+|\d+", re.sub(r"//[^\n]*", "", m.group(1)))]


# The Proteus/2's presets as it ships, from the manual's "Proteus/2 Factory
# Presets" pages: 0-63 and 128-191 are ROM, 64-127 user presets (RAM,
# these until changed).
PRESETS = ['Solo Cello', 'Solo Viola', 'Solo Violin', 'Quartet', 'Solo Chamber', 'Arco Basses', 'Arco Celli', 'Arco Violas', 'Arco Violins', 'Marcato 1', 'Marcato 2', 'Legato Str', 'Concerto', 'Pizz Basses', 'Pizz Celli', 'Pizz Violas', 'Pizz Violins', 'Pizzicato 1', 'Pizzicato 2', 'Trem Strings', 'Tremulus', 'Strgs/Flutes', 'Resting Pad', 'Divertimento', 'Flute', 'Piccolo', 'Oboe', 'English Horn', 'Clarinet', 'Bass Clarinet', 'Bassoon', 'Contrbassoon', 'Chamber Winds', 'Section Winds', 'Epilogue', 'Wind Stack', 'French Horn 1', 'French Horn 2', 'Section Horns', 'Trumpet 1', 'Trumpet 2', 'Two Trumpets', 'Harmon Mute', 'Trombone 1', 'Trombone 2', 'Tuba', 'Back Brass', 'Bright Brass', 'Chamber Brass', 'BrassStrings', 'Timpani', 'Gong/Cymbal', 'Bass/Snare +', 'Temple Block', 'Xylophone', 'Glockenspiel', 'Celesta', 'Tubular Bells', 'Percussion 1', 'Percussion 2', 'Harp', 'Harpstrings', 'Harpsikord', 'Notre Dame', 'Winter Signs', 'Deep Pad', 'Portamento/F', 'Bell Ensemble', 'Cyberspace', 'PizzMoogBass', 'Marimbala', 'Grim Reaper', 'Tinker Bell', 'Carousel', 'Exotic Harp', 'Darn Saucers', 'Bronze Pad', 'Vibraphone', 'Astral Flute', 'Kool Bass', 'Sombre Winds', 'Space Cowboy', 'The Machine', 'Early Perc', 'Gently Now', 'Piccolodeeyo', 'Infinite One', 'ShimmerWays', 'Turbo Bass', 'Requiem', 'Wrong Room', 'Analog Pad', 'Chapel Organ', 'Electrovocal', 'Fat Boy Tuba', 'SawBass/Lead', 'Vienna Dream', 'Vertigo Pad', 'Tarkus Twin', 'RoomOfStrings', 'Magic Bells', 'Reginatron', 'Sub It!', 'Psychlotron', 'CloudChamber', 'Sepulcher', 'Lurch Pluck', 'Pizz/Piccolo', 'Vampirical', 'String Thing', 'Galapagos', 'Square One', 'Square Link', '<*>', 'Sardonicus', 'Master Tron', 'Lo Wind Inst', 'Sympathetic', 'Wind Chimes', 'Boat Haus', 'Glitter God', 'Story Bass', 'Nice Night', 'Prophet Lead', 'Prophet Link', "Whistl'n Joe", 'Link2Shimmer', 'Ascending', 'Harpsomatic', 'Phaedra', 'Cimbalon', 'Recorder', 'Koto', 'Dream Garden', 'Amplify Bass', 'Asian Reed', 'Soft Harp', 'Jazz Bass', 'Grandfather', 'Classic Gtr', 'Temple Bell', 'StrHarmonic', 'Cellophane', 'Gamba Musik', 'Quintoctave', 'Basses&Vios', 'Violin&Celli', 'ArcoViolins', 'Arco Duet', 'Str Section', 'Arco Strings', 'In The Pit', '<<InThePit<<', 'Rotary Chmbr', 'Krummhorns', 'C.Bsn/Dbl Bs', 'Soft Flute', 'Hi Wind Solo', 'Verb Clarinet', 'PiccoloPeace', 'Flute/Oboe', 'Clar./Flute', 'Clar/Bassoon', 'Double Reeds', 'Bassoon/Horn', 'Alto Flute', 'WindEnsemble', 'DblReeds/Hrn', 'Verb Horn', 'Xprsv Cornet', 'Bone&Trumpet', 'Bone&Tuba', 'Trombones', 'Sfz Brass', 'Horn Vel+Wh', 'Afroblocks', 'Timba Mallet', 'Timp w/Tone', 'Bass Drum', 'TimpLowBlock', 'Deep Drum', 'Triangle', 'Big Log', 'Gamelan', 'Clarinet/Bb', 'Clarinet/A', 'BassClar/Bb', 'EngHorn/F', 'FrenchHorn/F', 'Trumpet/Bb', 'Trumpet/D', 'Default']


def main():
    src = open(sys.argv[1]).read()
    params = string_array(src, r"final static String\[\] parameters")
    instruments = string_array(src, "PROTEUS_2_INSTRUMENTS")
    mapping = int_array(src, "PROTEUS_2_MAPPING")
    if len(instruments) != len(mapping):
        raise SystemExit("instrument names and numbers don't match")
    lists = {n: string_array(src, n) for n in (
        "LFO_SHAPES", "CROSSFADE_MODES", "CROSSFADE_DIRECTIONS", "VELOCITY_CURVES", "KEYBOARD_TUNINGS",
        "OUTPUTS", "FOOTSWITCH_DESTINATIONS", "REALTIME_SOURCES", "REALTIME_DESTINATIONS",
        "KEYVEL_SOURCES", "KEYVEL_DESTINATIONS")}

    out = []
    w = out.append
    w("# E-mu Proteus/2 preset editor for the EUCLID edition of the Polyend Tracker.")
    w("# Generated by euclid-synths/tools/edisyn_proteus2.py from Edisyn's EmuProteus.java")
    w("# (https://github.com/eclab/edisyn, Apache License 2.0, Copyright Sean Luke).")
    w("# Preset picks the preset on the channel the notes go out on (each channel")
    w("# keeps its own); the rest edit it with parameter changes, its basic")
    w("# channel set to it first, once. Edits aren't saved, and the Proteus keeps")
    w("# them for one channel at a time: Rec + Insert stores them in a user preset.")
    w("# Shift + Insert gets the preset a setting at a time (parameter value")
    w("# requests, from the Proteus manual).")
    w("# Device 1 is the Proteus's MIDI ID 0 (its usual), Device 2 is ID 1...")
    w('synth "E-mu Proteus/2"')
    w('hint "Preset picks the sound; Rec+Insert stores edits"')
    w("pause 20")
    w("device 1")
    w("port din")
    # The Proteus edits the preset on its basic channel (setup parameter 256,
    # from the manual's MIDI specifications), so that's made the channel the
    # notes go out on (parts follow MIDI channels, pt is the channel, 0-15).
    # Only when it changes: setting it again reloads the preset, losing the
    # edits.
    w("parts 16 0 channel=1")
    w("select F0 18 04 d+00 03 00 02 pt 00 F7")
    w("template p F0 18 04 d+00 03 pl ph vl vh F7")
    w("request each F0 18 04 d+00 02 pl ph F7")
    w("dump p F0 18 04 d+00 03 pl ph data F7")
    # Rec + Insert writes the page into a user preset (64-127) with Preset
    # Data (command 01: the preset number, parameters 0-127 as 14-bit words
    # with the name in 0-11, and the 7-bit sum of those bytes, from the
    # manual's MIDI specifications), then picks it (259) on the channel.
    w("name p 0 12")
    w("store p 259 64 127 128 F0 18 04 d+00 01 vl vh words cs F7")
    w('list offon "Off" "On"')
    w("list presets " + " ".join('"%d %s"' % (i, n) for i, n in enumerate(PRESETS)))
    w("list inst " + " ".join('"%s"' % s for s in instruments))
    w("map inst " + " ".join("0x%04X" % v for v in mapping))
    short = {"LFO_SHAPES": "lfo", "CROSSFADE_MODES": "xfade", "CROSSFADE_DIRECTIONS": "xdir",
             "VELOCITY_CURVES": "velcurve", "KEYBOARD_TUNINGS": "tuning", "OUTPUTS": "output",
             "FOOTSWITCH_DESTINATIONS": "footsw", "REALTIME_SOURCES": "rtsrc", "REALTIME_DESTINATIONS": "rtdst",
             "KEYVEL_SOURCES": "kvsrc", "KEYVEL_DESTINATIONS": "kvdst"}
    for n, l in lists.items():
        w("list %s " % short[n] + " ".join('"%s"' % s for s in l))

    def param(key, name, lo, hi, opts=""):
        if key not in params:
            raise SystemExit("no parameter " + key)
        w('param p %d "%s" %d %d%s' % (params.index(key), name, lo, hi, (" " + opts) if opts else ""))

    def listed(key, name, lst, opts=""):
        n = len(lists[[k for k, v in short.items() if v == lst][0]])
        param(key, name, 0, n - 1, ("list=%s %s" % (lst, opts)).strip())

    # The channel's preset: setup parameter 259, "current preset" (the
    # preset on the basic channel, so this channel's): 64-127 are the user
    # presets, the rest ROM (named as they ship). Every channel keeps its own, so sounds picked here stay put
    # when another channel is edited (unsaved edits don't: the Proteus keeps
    # them for one channel at a time). reload=1: the page then gets the new
    # preset's settings.
    w('group "Preset"')
    w('param p 259 "Preset" 0 191 list=presets reload=1')
    for layer, title in ((1, "Primary"), (2, "Secondary")):
        k = "i%d" % layer
        w('group "%s"' % title)
        # sound=1: a saved patch is named after its instruments.
        param(k + "instrument", "Instrument", 0, len(instruments) - 1,
              "list=inst map=inst init=%d sound=1" % (1 if layer == 1 else 0))
        param(k + "volume", "Volume", 0, 127, "init=127")
        param(k + "pan", "Pan", -7, 7, "init=0")
        param(k + "tuningcoarse", "Tune", -36, 36, "init=0")
        param(k + "tuningfine", "Fine tune", -64, 64, "init=0")
        param(k + "samplestartoffset", "Sound start", 0, 127)
        param(k + "delay", "Delay", 0, 127)
        param(k + "lowkey", "Low key", 0, 127)
        param(k + "highkey", "High key", 0, 127, "init=127")
        param(k + "attack", "Attack", 0, 99)
        param(k + "hold", "Hold", 0, 99)
        param(k + "decay", "Decay", 0, 99)
        param(k + "sustain", "Sustain", 0, 99, "init=99")
        param(k + "release", "Release", 0, 99)
        param(k + "envelopeon", "Own envelope", 0, 1, "list=offon")
        param(k + "solomode", "Solo", 0, 1, "list=offon")
        param(k + "chorus", "Chorus", 0, 15)
        param(k + "reversesound", "Reverse", 0, 1, "list=offon")

    w('group "Crossfade"')
    listed("crossfademode", "Mode", "xfade")
    listed("crossfadedirection", "Direction", "xdir")
    param("crossfadebalance", "Balance", 0, 127)
    param("crossfadeamount", "Amount", 0, 255)
    param("switchpoint", "Switch point", 0, 128, "init=60")

    w('group "LFOs"')
    for lfo in (1, 2):
        listed("lfo%dshape" % lfo, "LFO %d shape" % lfo, "lfo")
        param("lfo%dfrequency" % lfo, "LFO %d rate" % lfo, 0, 127)
        param("lfo%ddelay" % lfo, "LFO %d delay" % lfo, 0, 127)
        param("lfo%dvariation" % lfo, "LFO %d variation" % lfo, 0, 127)
        param("lfo%damount" % lfo, "LFO %d amount" % lfo, -128, 127, "init=0")

    w('group "Aux envelope"')
    param("i3amount", "Amount", -128, 127, "init=0")
    param("i3delay", "Delay", 0, 127)
    param("i3attack", "Attack", 0, 99)
    param("i3hold", "Hold", 0, 99)
    param("i3decay", "Decay", 0, 99)
    param("i3sustain", "Sustain", 0, 99)
    param("i3release", "Release", 0, 99)

    w('group "Key/velocity"')
    for i in range(1, 7):
        listed("keyvelsource%d" % i, "%d source" % i, "kvsrc")
        listed("keyveldest%d" % i, "%d destination" % i, "kvdst")
        param("keyvelamount%d" % i, "%d amount" % i, -128, 127, "init=0")

    w('group "Realtime"')
    for i in range(1, 9):
        listed("realtimesource%d" % i, "%d source" % i, "rtsrc")
        listed("realtimedest%d" % i, "%d destination" % i, "rtdst")

    w('group "Controls"')
    for i in range(1, 4):
        listed("footswitchdest%d" % i, "Footswitch %d" % i, "footsw")
    for i, c in enumerate("ABCD", 1):
        param("controlleramount%d" % i, "Controller %s" % c, -128, 127, "init=0")
    param("pressureamount", "Pressure", -128, 127, "init=0")
    param("pitchbendrange", "Bend range", 0, 13, "init=2")
    listed("velocitycurve", "Velocity curve", "velcurve")
    param("keyboardcenter", "Key centre", 0, 128, "init=60")
    listed("submix", "Output", "output")
    listed("keyboardtuning", "Tuning", "tuning")

    w('group "Links"')
    for i in range(1, 4):
        param("link%d" % i, "Link %d preset" % i, -1, 511, "init=-1")
    for i in range(0, 4):
        param("lowkey%d" % i, "Low key %d" % i, 0, 127)
        param("highkey%d" % i, "High key %d" % i, 0, 127, "init=127")

    print("\n".join(out))


if __name__ == "__main__":
    main()
