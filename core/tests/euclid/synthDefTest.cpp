// Host-side tests for synth definitions and the SysEx queue. Not part of the
// firmware build.
//   c++ -std=c++17 -I core/source core/tests/euclid/synthDefTest.cpp \
//       core/source/euclid/synthDef.cpp core/source/euclid/sysexQueue.cpp -o /tmp/synthDefTest

#include "euclid/synthDef.h"
#include "euclid/sysexQueue.h"

#include <cstdio>
#include <cstring>
#include <memory>
#include <vector>

using namespace euclid;
using namespace euclid::synth;

static int failures = 0;

#define CHECK(cond)                                                                                \
    do                                                                                             \
    {                                                                                              \
        if (!(cond))                                                                               \
        {                                                                                          \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                            \
            failures++;                                                                            \
        }                                                                                          \
    } while (0)

static std::unique_ptr<Definition> load(const char* text)
{
    auto d = std::make_unique<Definition>();
    if (!parse(text, std::strlen(text), *d))
        std::printf("parse failed at line %d: %s\n", d->errorLine, d->error);
    return d;
}

static std::vector<uint8_t> message(const Definition& d, uint16_t param, int value, uint8_t device)
{
    uint8_t buf[kMaxMessage];
    size_t n = buildMessage(d, param, value, device, 1, buf, sizeof(buf));
    return std::vector<uint8_t>(buf, buf + n);
}

static const char* kYamaha = R"(
# a TX81Z-style voice edit
synth "Yamaha TX81Z"
pause 30
port din
template vced F0 43 d+10 12 p v F7
template aced F0 43 d+10 13 p v F7
list waves "W1" "W2" "W3" "W4" "W5" "W6" "W7" "W8"
group "Op 4 EG"
param vced 0 "Attack" 0 31 init=31
param vced 1 "Decay 1" 0 31
group "Op 4 Osc"
param aced 3 "Wave" 0 7 list=waves
param vced 12 "Detune" 0 6 show=-3 init=3
)";

static void testYamaha()
{
    auto d = load(kYamaha);
    CHECK(std::strcmp(d->name, "Yamaha TX81Z") == 0);
    CHECK(d->pauseMs == 30 && d->ports == 1);
    CHECK(d->paramCount == 4 && d->groupCount == 2);
    CHECK(d->groups[1].first == 2 && d->groups[1].count == 2);
    CHECK(std::strcmp(d->str(d->groups[0].name), "Op 4 EG") == 0);
    CHECK(d->params[0].init == 31);

    CHECK((message(*d, 0, 31, 1) == std::vector<uint8_t>{0xF0, 0x43, 0x10, 0x12, 0x00, 0x1F, 0xF7}));
    // Device 3, the ACED group, clamped to the range.
    CHECK((message(*d, 2, 99, 3) == std::vector<uint8_t>{0xF0, 0x43, 0x12, 0x13, 0x03, 0x07, 0xF7}));

    char text[16];
    formatValue(*d, 2, 4, text, sizeof(text));
    CHECK(std::strcmp(text, "W5") == 0);
    formatValue(*d, 3, 0, text, sizeof(text));
    CHECK(std::strcmp(text, "-3") == 0);
}

static void testRolandChecksum()
{
    auto d = load(R"(
synth "Roland D-110"
template dt1 F0 41 d+10 16 12 [ a2 a1 a0 v ] F7
group "Common"
param dt1 0x040000 "Level" 0 127
param dt1 0x04007F "Last" 0 127
)");
    // 04 00 00 3F: sum 67, checksum 128 - 67 = 61.
    CHECK((message(*d, 0, 0x3F, 1) ==
           std::vector<uint8_t>{0xF0, 0x41, 0x10, 0x16, 0x12, 0x04, 0x00, 0x00, 0x3F, 0x3D, 0xF7}));
    // 04 00 7F 7F: sum 258, mod 128 = 2, checksum 126.
    CHECK((message(*d, 1, 0x7F, 1) ==
           std::vector<uint8_t>{0xF0, 0x41, 0x10, 0x16, 0x12, 0x04, 0x00, 0x7F, 0x7F, 0x7E, 0xF7}));
    CHECK(rolandChecksum(nullptr, 0) == 0);
}

static void testEmu14Bit()
{
    auto d = load(R"(
synth "E-mu Proteus/2"
template prm F0 18 04 d+00 03 pl ph vl vh F7
group "Layer 1"
param prm 300 "Tune" -64 63 send=64
)");
    // Param 300 = 44 + 2*128; value 10 + 64 = 74.
    CHECK((message(*d, 0, 10, 1) == std::vector<uint8_t>{0xF0, 0x18, 0x04, 0x00, 0x03, 44, 2, 74, 0, 0xF7}));
}

// sound=1: the params naming a patch's sounds (for patch file names).
static void testSoundParams()
{
    auto d = load(R"(
synth "E-mu Proteus/2"
template prm F0 18 04 d+00 03 pl ph vl vh F7
list inst "No Instrument" "Piano" "Strings"
group "Layer 1"
param prm 23 "Instrument" 0 2 list=inst sound=1
param prm 24 "Volume" 0 127
)");
    CHECK(d->params[0].sound && !d->params[1].sound);
    char text[24];
    formatValue(*d, 0, 2, text, sizeof(text));
    CHECK(std::string(text) == "Strings");
}

// device follow: the channel's MIDI channel (0); a number 1-16; nothing else.
static void testDeviceFollow()
{
    const char* body = "\ntemplate cc d+B0 p v\ngroup \"G\"\nparam cc 7 \"Volume\" 0 127\n";
    auto parsed = [&](const char* device, Definition& d) {
        std::string text = std::string("synth \"S\"\ndevice ") + device + body;
        return parse(text.data(), text.size(), d);
    };
    auto d = std::make_unique<Definition>();
    CHECK(parsed("follow", *d) && d->device == 0);
    CHECK(parsed("8", *d) && d->device == 8);
    CHECK(!parsed("0", *d) && !parsed("17", *d) && !parsed("x", *d));
}

// select (with pt, the part's number less 1): a Proteus's basic channel,
// set to the notes' MIDI channel before its edits; edits are one message.
static void testSelect()
{
    auto d = load(R"(
synth "E-mu Proteus/2"
parts 16 0 channel=1
select F0 18 04 d+00 03 00 02 pt 00 F7
template p F0 18 04 d+00 03 pl ph vl vh F7
group "Layer 1"
param p 23 "Instrument" 0 400
)");
    CHECK(d->hasSelect);
    uint8_t buf[kMaxMessage];
    size_t n = buildSelect(*d, 1, 5, buf, sizeof(buf)); // MIDI channel 5
    CHECK((std::vector<uint8_t>(buf, buf + n) ==
           std::vector<uint8_t>{ 0xF0, 0x18, 0x04, 0x00, 0x03, 0x00, 0x02, 0x04, 0x00, 0xF7 }));
    n = buildMessage(*d, 0, 316, 1, 5, buf, sizeof(buf));
    CHECK((std::vector<uint8_t>(buf, buf + n) ==
           std::vector<uint8_t>{ 0xF0, 0x18, 0x04, 0x00, 0x03, 23, 0x00, 0x3C, 0x02, 0xF7 }));
    auto bad = std::make_unique<Definition>();
    const char* text = "synth \"S\"\ntemplate t F0 01 v F7\ndump t F0 01 pt data F7\ngroup \"G\"\nparam t 0 \"A\" 0 1\n";
    CHECK(!parse(text, std::strlen(text), *bad)); // pt isn't for dumps
    const char* twice = "synth \"S\"\nselect F0 01 F7\nselect F0 02 F7\ntemplate t F0 01 v F7\ngroup \"G\"\nparam t 0 \"A\" 0 1\n";
    CHECK(!parse(twice, std::strlen(twice), *bad));
}

static void testStore()
{
    // A 4-word preset: name in 0-1, Volume (2), Pan (3, signed), and the
    // preset picker (259).
    auto d = load(R"(
synth "E-mu Proteus/2"
template p F0 18 04 d+00 03 pl ph vl vh F7
name p 0 2
store p 259 0 63 4 F0 18 04 d+00 01 vl vh words cs F7
group "G"
param p 259 "Preset" 0 191 reload=1
param p 2 "Volume" 0 127
param p 3 "Pan" -7 7
)");
    CHECK(d->hasStore && storeParam(*d) == 0);
    const int16_t values[] = { 70, 100, -3 };
    uint8_t buf[64];
    size_t n = buildStore(*d, values, 1, 12, "A", buf, sizeof(buf));
    // 'A' and a space, 100, -3 (0x3FFD), then the sum of those 8 bytes.
    const unsigned sum = (0x41 + 0x20 + 100 + 0x7D + 0x7F) & 0x7F;
    CHECK((std::vector<uint8_t>(buf, buf + n) ==
           std::vector<uint8_t>{ 0xF0, 0x18, 0x04, 0x00, 0x01, 12, 0, 0x41, 0, 0x20, 0, 100, 0, 0x7D, 0x7F,
                                 static_cast<uint8_t>(sum), 0xF7 }));
    CHECK(buildStore(*d, values, 1, 64, "A", buf, sizeof(buf)) == 0); // not a user preset
    CHECK(buildStore(*d, values, 1, 1, "A", buf, 10) == 0);           // doesn't fit
    auto bad = std::make_unique<Definition>();
    const char* text = "synth \"S\"\ntemplate t F0 01 v F7\nstore t 9 0 1 2 F0 01 p words F7\n";
    CHECK(!parse(text, std::strlen(text), *bad)); // no p in a store
    const char* words = "synth \"S\"\ntemplate t F0 01 words F7\n";
    CHECK(!parse(words, std::strlen(words), *bad)); // words only in a store
}

static void testErrors()
{
    Definition* d = new Definition();
    const char* bad1 = "synth \"X\"\ngroup \"G\"\nparam nope 0 \"A\" 0 1\n";
    CHECK(!parse(bad1, std::strlen(bad1), *d));
    CHECK(d->errorLine == 3);
    const char* bad2 = "template t F0 [ v F7\ngroup \"G\"\nparam t 0 \"A\" 0 1\n";
    CHECK(!parse(bad2, std::strlen(bad2), *d));
    CHECK(d->errorLine == 1);
    const char* bad3 = "template t F0 v F7\nparam t 0 \"A\" 0 1\n";
    CHECK(!parse(bad3, std::strlen(bad3), *d)); // param before a group
    const char* bad4 = "template t F0 v F7\ngroup \"G\"\nparam t 0 \"A\" 0 10 init=11\n";
    CHECK(!parse(bad4, std::strlen(bad4), *d));
    delete d;
}

// The queue

struct Sent
{
    std::vector<uint8_t> bytes;
    uint8_t ports;
};
static std::vector<Sent> sent;
static void record(const uint8_t* data, uint32_t length, uint8_t ports)
{
    sent.push_back({std::vector<uint8_t>(data, data + length), ports});
}

static void testQueue()
{
    sent.clear();
    SysexQueue q;
    const uint8_t a1[] = {0xF0, 1, 0xF7};
    const uint8_t a2[] = {0xF0, 2, 0xF7};
    const uint8_t b[] = {0xF0, 9, 0xF7};
    CHECK(q.push(1, a1, 3, 1, 30));
    CHECK(q.push(2, b, 3, 1, 30));
    CHECK(q.push(1, a2, 3, 1, 30)); // replaces a1, keeps its place
    CHECK(q.waiting() == 2);

    q.pump(0, record);
    CHECK(sent.size() == 1 && sent[0].bytes[1] == 2);
    q.pump(10000, record); // 10 ms: still within the 30 ms pause
    CHECK(sent.size() == 1);
    q.pump(30000, record);
    CHECK(sent.size() == 2 && sent[1].bytes[1] == 9);
    q.pump(90000, record);
    CHECK(sent.size() == 2 && q.waiting() == 0);

    // Full, and too long.
    for (int i = 0; i < SysexQueue::kCapacity; i++)
        q.push(static_cast<uint32_t>(100 + i), b, 3, 1, 0);
    CHECK(!q.push(999, b, 3, 1, 0));
    uint8_t big[SysexQueue::kMaxLength + 1] = {};
    CHECK(!q.push(1000, big, sizeof(big), 1, 0));
}

// A TX81Z-style dump: a request, then replies with a header, data and a
// Yamaha checksum (the same sum as Roland's).
static void testYamahaDump()
{
    auto d = load("synth \"4op\"\n"
                  "template vced F0 43 d+10 12 p v F7\n"
                  "template aced F0 43 d+10 13 p v F7\n"
                  "request F0 43 d+20 7E 4C 4D 20 20 38 39 37 36 41 45 F7\n"
                  "dump vced F0 43 d+00 03 00 5D [ data ] F7\n"
                  "dump aced F0 43 d+00 7E 00 21 [ 4C 4D 20 20 38 39 37 36 41 45 data ] F7\n"
                  "name vced 77 10\n"
                  "group \"G\"\n"
                  "param vced 52 \"Algorithm\" 0 7\n"
                  "param vced 62 \"Transpose\" 0 48 show=-24\n"
                  "param aced 20 \"Reverb\" 0 7\n"
                  "param vced 0 \"Offset\" -5 5 send=5\n");
    CHECK(d->requestCount == 1 && d->dumpCount == 2 && d->nameTempl == 0);

    uint8_t req[kMaxMessage];
    size_t n = buildRequest(*d, 0, 3, 1, req, sizeof(req));
    CHECK(n == 15 && req[2] == 0x22 && req[3] == 0x7E && req[4] == 'L' && req[14] == 0xF7);

    // VCED from device 3: 93 values, the name "BRASS" at 77.
    std::vector<uint8_t> vced = { 0xF0, 0x43, 0x02, 0x03, 0x00, 0x5D };
    std::vector<uint8_t> data(93, 0);
    data[0] = 8; // Offset: 8 - send 5 = 3
    data[52] = 5;
    data[62] = 30;
    const char* name = "BRASS     ";
    for (int i = 0; i < 10; i++)
        data[77 + i] = static_cast<uint8_t>(name[i]);
    vced.insert(vced.end(), data.begin(), data.end());
    vced.push_back(rolandChecksum(data.data(), data.size()));
    vced.push_back(0xF7);

    DumpData dd;
    CHECK(matchDump(*d, vced.data(), vced.size(), 3, dd) && dd.dump == 0 && dd.length == 93);
    int16_t values[4] = { -1, -1, -1, -1 };
    CHECK(applyDump(*d, dd, 1, values) == 3);
    CHECK(values[0] == 5 && values[1] == 30 && values[2] == -1 && values[3] == 3);
    char text[24];
    CHECK(dumpName(*d, dd, 1, text, sizeof(text)) && std::strcmp(text, "BRASS") == 0);

    // Wrong device, or a bad checksum: not ours.
    CHECK(!matchDump(*d, vced.data(), vced.size(), 1, dd));
    vced[vced.size() - 2] ^= 1;
    CHECK(!matchDump(*d, vced.data(), vced.size(), 3, dd));

    // ACED: the checksum covers the header too.
    std::vector<uint8_t> acedData = { 'L', 'M', ' ', ' ', '8', '9', '7', '6', 'A', 'E' };
    for (int i = 0; i < 23; i++)
        acedData.push_back(i == 20 ? 6 : 0);
    std::vector<uint8_t> aced = { 0xF0, 0x43, 0x02, 0x7E, 0x00, 0x21 };
    aced.insert(aced.end(), acedData.begin(), acedData.end());
    aced.push_back(rolandChecksum(acedData.data(), acedData.size()));
    aced.push_back(0xF7);
    CHECK(matchDump(*d, aced.data(), aced.size(), 3, dd) && dd.dump == 1 && dd.length == 23);
    CHECK(applyDump(*d, dd, 1, values) == 1 && values[2] == 6);
    CHECK(!dumpName(*d, dd, 1, text, sizeof(text)));
}

// A Roland DT1 reply: the address says where the data starts.
static void testRolandDump()
{
    auto d = load("synth \"R\"\n"
                  "template dt1 F0 41 d+10 16 12 [ a2 a1 a0 v ] F7\n"
                  "request F0 41 d+10 16 11 [ 04 00 00 00 00 7F ] F7\n"
                  "dump dt1 F0 41 d+10 16 12 [ a2 a1 a0 data ] F7\n"
                  "group \"G\"\n"
                  "param dt1 0x040000 \"First\" 0 127\n"
                  "param dt1 0x040102 \"Over a byte\" 0 127\n"
                  "param dt1 0x050000 \"Elsewhere\" 0 127\n");
    uint8_t req[kMaxMessage];
    size_t n = buildRequest(*d, 0, 1, 1, req, sizeof(req));
    CHECK(n == 13 && req[2] == 0x10 && req[11] == rolandChecksum(req + 5, 6));

    // 200 bytes from 04 00 00: index 130 is 04 01 02 (address bytes are 7 bits).
    std::vector<uint8_t> body = { 0x04, 0x00, 0x00 };
    for (int i = 0; i < 200; i++)
        body.push_back(static_cast<uint8_t>(i % 128));
    std::vector<uint8_t> msg = { 0xF0, 0x41, 0x10, 0x16, 0x12 };
    msg.insert(msg.end(), body.begin(), body.end());
    msg.push_back(rolandChecksum(body.data(), body.size()));
    msg.push_back(0xF7);

    DumpData dd;
    CHECK(matchDump(*d, msg.data(), msg.size(), 1, dd) && dd.length == 200 && dd.address == 0x040000);
    int16_t values[3] = { -1, -1, -1 };
    CHECK(applyDump(*d, dd, 1, values) == 2);
    CHECK(values[0] == 0 && values[1] == 130 % 128 && values[2] == -1);
}

static void testDumpErrors()
{
    auto bad = [](const char* text) {
        Definition d;
        return !parse(text, std::strlen(text), d);
    };
    const char* head = "template t F0 01 p v F7\ngroup \"G\"\nparam t 0 \"A\" 0 1\n";
    char buf[256];
    std::snprintf(buf, sizeof(buf), "%srequest F0 01 v F7\n", head);
    CHECK(bad(buf));
    std::snprintf(buf, sizeof(buf), "%sdump t F0 01 F7\n", head);
    CHECK(bad(buf));
    std::snprintf(buf, sizeof(buf), "%sdump nope F0 data F7\n", head);
    CHECK(bad(buf));
    std::snprintf(buf, sizeof(buf), "%sdump t F0 data data F7\n", head);
    CHECK(bad(buf));
    std::snprintf(buf, sizeof(buf), "%sname t 5\n", head);
    CHECK(bad(buf));
    std::snprintf(buf, sizeof(buf), "%sdump t F0 01 data F7\nname t 0 4\n", head);
    CHECK(!bad(buf));
}

// Parts: the D-110's temporary tones, 246 bytes apart from 04 00 00.
static void testParts()
{
    auto d = load("synth \"D\"\n"
                  "parts 8 246\n"
                  "template dt1 F0 41 d+10 16 12 [ a2 a1 a0 v ] F7\n"
                  "request addr=0x040000 F0 41 d+10 16 11 [ a2 a1 a0 00 01 76 ] F7\n"
                  "dump dt1 F0 41 d+10 16 12 [ a2 a1 a0 data ] F7\n"
                  "name dt1 0x040000 10\n"
                  "group \"G\"\n"
                  "param dt1 0x04000A \"Structure\" 0 12\n"
                  "param dt1 0x04013C \"P4 coarse\" 0 96\n");
    CHECK(d->partCount == 8 && d->partStride == 246);

    // Part 2 starts at 04 01 76 (246 = 1 * 128 + 118).
    uint8_t m[kMaxMessage];
    size_t n = buildRequest(*d, 0, 1, 2, m, sizeof(m));
    CHECK(n == 13 && m[5] == 0x04 && m[6] == 0x01 && m[7] == 0x76 && m[11] == rolandChecksum(m + 5, 6));
    n = buildMessage(*d, 0, 5, 1, 2, m, sizeof(m));
    CHECK(n == 11 && m[5] == 0x04 && m[6] == 0x02 && m[7] == 0x00 && m[8] == 5); // 246 + 10 = 256
    n = buildMessage(*d, 1, 7, 1, 8, m, sizeof(m));                             // 7 * 246 + 188 = 1910
    CHECK(n == 11 && m[6] == 1910 / 128 && m[7] == 1910 % 128);
    n = buildMessage(*d, 0, 5, 1, 1, m, sizeof(m));
    CHECK(m[6] == 0x00 && m[7] == 0x0A);

    // Part 3's dump, read for part 3.
    std::vector<uint8_t> body = { 0x04, 0x03, 0x6C }; // 2 * 246 = 492 = 3 * 128 + 108
    const char* name = "FANTASIA  ";
    for (int i = 0; i < 246; i++)
        body.push_back(i < 10 ? static_cast<uint8_t>(name[i]) : (i == 10 ? 4 : (i == 188 ? 60 : 0)));
    std::vector<uint8_t> msg = { 0xF0, 0x41, 0x10, 0x16, 0x12 };
    msg.insert(msg.end(), body.begin(), body.end());
    msg.push_back(rolandChecksum(body.data(), body.size()));
    msg.push_back(0xF7);
    DumpData dd;
    CHECK(matchDump(*d, msg.data(), msg.size(), 1, dd) && dd.length == 246);
    int16_t values[2] = { -1, -1 };
    CHECK(applyDump(*d, dd, 3, values) == 2 && values[0] == 4 && values[1] == 60);
    char text[24];
    CHECK(dumpName(*d, dd, 3, text, sizeof(text)) && std::strcmp(text, "FANTASIA") == 0);
    // Read as part 1 it isn't that part's data.
    values[0] = values[1] = -1;
    CHECK(applyDump(*d, dd, 1, values) == 0);
}

// A param with its own stride: the D-110's part settings, 16 bytes a part
// from 03 00 00, next to tones 246 apart from 04 00 00.
static void testPartStride()
{
    auto d = load("synth \"D\"\n"
                  "parts 8 246\n"
                  "template dt1 F0 41 d+10 16 12 [ a2 a1 a0 v ] F7\n"
                  "request addr=0x030000 stride=16 F0 41 d+10 16 11 [ a2 a1 a0 00 00 0C ] F7\n"
                  "dump dt1 F0 41 d+10 16 12 [ a2 a1 a0 data ] F7\n"
                  "group \"Part\"\n"
                  "param dt1 0x030001 \"Tone\" 0 63 stride=16 reload=1\n"
                  "param dt1 0x04000A \"Structure\" 0 12\n");
    CHECK(d->params[0].stride == 16 && d->params[0].reload && !d->params[1].reload);
    uint8_t m[kMaxMessage];
    CHECK(buildMessage(*d, 0, 9, 1, 3, m, sizeof(m)) == 11 && m[5] == 0x03 && m[6] == 0x00 && m[7] == 0x21);
    CHECK(buildRequest(*d, 0, 1, 8, m, sizeof(m)) == 13 && m[7] == 0x70);

    // Part 3's settings come back; the tone param ignores them.
    std::vector<uint8_t> body = { 0x03, 0x00, 0x20, 1, 42, 24, 50, 12, 0, 0, 0, 80, 7, 0, 127 };
    std::vector<uint8_t> msg = { 0xF0, 0x41, 0x10, 0x16, 0x12 };
    msg.insert(msg.end(), body.begin(), body.end());
    msg.push_back(rolandChecksum(body.data(), body.size()));
    msg.push_back(0xF7);
    DumpData dd;
    int16_t values[2] = { -1, -1 };
    CHECK(matchDump(*d, msg.data(), msg.size(), 1, dd));
    CHECK(applyDump(*d, dd, 3, values) == 1 && values[0] == 42 && values[1] == -1);
}

// The TX81Z's voice select, as Edisyn does it: three messages in one.
static void testMultiMessage()
{
    auto d = load("synth \"T\"\n"
                  "template voice F0 43 d+10 10 7F 7F vh vl F7 | F0 43 d+10 13 44 7F F7 | d+C0 7F\n"
                  "group \"G\"\n"
                  "param voice 0 \"Voice\" 0 159 reload=1\n");
    uint8_t m[kMaxMessage];
    size_t n = buildMessage(*d, 0, 140, 2, 1, m, sizeof(m)); // D13: 4 * 32 + 12
    CHECK(n == 18);
    const uint8_t want[] = { 0xF0, 0x43, 0x11, 0x10, 0x7F, 0x7F, 0x01, 0x0C, 0xF7,
                             0xF0, 0x43, 0x11, 0x13, 0x44, 0x7F, 0xF7, 0xC1, 0x7F };
    CHECK(std::memcmp(m, want, sizeof(want)) == 0);
    CHECK(messageLength(m, n) == 9 && messageLength(m + 9, n - 9) == 7 && messageLength(m + 16, 2) == 2);
    CHECK(messageLength(m, 5) == 0 && messageLength(m + 16, 1) == 0);
    Definition bad;
    const char* t = "template t F0 [ | ] F7\ngroup \"G\"\nparam t 0 \"A\" 0 1\n";
    CHECK(!parse(t, std::strlen(t), bad));
}

// Patches: values written into a dump, and a dump moved between parts.
static void testPatchRewrite()
{
    auto d = load("synth \"D\"\n"
                  "parts 8 246 channel=2\n"
                  "template dt1 F0 41 d+10 16 12 [ a2 a1 a0 v ] F7\n"
                  "dump dt1 F0 41 d+10 16 12 [ a2 a1 a0 data ] F7\n"
                  "group \"G\"\n"
                  "param dt1 0x030001 \"Tone\" 0 63 stride=16 reload=1\n"
                  "param dt1 0x04000A \"Structure\" 0 12\n"
                  "param dt1 0x04000B \"Offset\" -5 5 send=5\n");
    auto dt1 = [](std::vector<uint8_t> body) {
        std::vector<uint8_t> m = { 0xF0, 0x41, 0x10, 0x16, 0x12 };
        m.insert(m.end(), body.begin(), body.end());
        m.push_back(rolandChecksum(body.data(), body.size()));
        m.push_back(0xF7);
        return m;
    };
    std::vector<uint8_t> body = { 0x04, 0x00, 0x00 };
    for (int i = 0; i < 20; i++)
        body.push_back(static_cast<uint8_t>(i < 10 ? 'A' + i : 0));
    std::vector<uint8_t> tone = dt1(body);

    // Values in: Structure 7, Offset -2 (sent as 3). The name stays.
    int16_t values[3] = { 9, 7, -2 };
    CHECK(fillDump(*d, values, 1, 1, tone.data(), tone.size()));
    DumpData dd;
    CHECK(matchDump(*d, tone.data(), tone.size(), 1, dd)); // the checksum is mended
    CHECK(dd.data[10] == 7 && dd.data[11] == 3 && dd.data[0] == 'A');
    CHECK(!dumpHasSelection(*d, dd, 1));

    // Part 1 at device 1 to part 3 at device 2: 2 * 246 = 492 = 03 6C.
    CHECK(moveDump(*d, tone.data(), tone.size(), 1, 1, 2, 3));
    CHECK(tone[2] == 0x11 && tone[5] == 0x04 && tone[6] == 0x03 && tone[7] == 0x6C);
    int16_t back[3] = { -1, -1, -1 };
    CHECK(matchDump(*d, tone.data(), tone.size(), 2, dd) && applyDump(*d, dd, 3, back) == 2);
    CHECK(back[1] == 7 && back[2] == -2);

    // A part's settings move by their own stride (16).
    std::vector<uint8_t> settings = dt1({ 0x03, 0x00, 0x00, 1, 42, 24 });
    CHECK(matchDump(*d, settings.data(), settings.size(), 1, dd) && dumpHasSelection(*d, dd, 1));
    CHECK(moveDump(*d, settings.data(), settings.size(), 1, 1, 1, 4));
    CHECK(settings[5] == 0x03 && settings[6] == 0x00 && settings[7] == 0x30);
    CHECK(matchDump(*d, settings.data(), settings.size(), 1, dd) && applyDump(*d, dd, 4, back) == 1 && back[0] == 42);

    // Not from that device: left alone.
    CHECK(!moveDump(*d, settings.data(), settings.size(), 5, 1, 1, 1));
}

// A value map: the Proteus/2 numbers its instruments out of order.
static void testValueMap()
{
    auto d = load("synth \"P\"\n"
                  "template p F0 18 04 d+00 03 pl ph vl vh F7\n"
                  "list inst \"None\" \"Basses\" \"Celli\"\n"
                  "map pmap 0x0000 0x0101 0x0205\n"
                  "group \"G\"\n"
                  "param p 23 \"Instrument\" 0 2 list=inst map=pmap\n"
                  "param p 28 \"Pan\" -7 7\n");
    uint8_t m[kMaxMessage];
    CHECK(buildMessage(*d, 0, 2, 1, 1, m, sizeof(m)) == 10 && m[5] == 23 && m[6] == 0 && m[7] == 0x05 && m[8] == 0x04);
    CHECK(buildMessage(*d, 0, 1, 1, 1, m, sizeof(m)) == 10 && m[7] == 0x01 && m[8] == 0x02);
    // Negative values go as 14-bit two's complement.
    CHECK(buildMessage(*d, 1, -3, 1, 1, m, sizeof(m)) == 10 && m[7] == 0x7D && m[8] == 0x7F);
    char t[16];
    formatValue(*d, 0, 2, t, sizeof(t));
    CHECK(std::strcmp(t, "Celli") == 0);
    Definition bad;
    const char* b = "template p F0 v F7\ngroup \"G\"\nparam p 0 \"A\" 0 1 map=nope\n";
    CHECK(!parse(b, std::strlen(b), bad));
}

// The JV-1080: 4-byte addresses, two-nibble values, one dump for both.
static void testJv1080Shapes()
{
    auto d = load("synth \"JV\"\n"
                  "template dt1 F0 41 d+10 6A 12 [ a3 a2 a1 a0 v ] F7\n"
                  "template dt1n F0 41 d+10 6A 12 [ a3 a2 a1 a0 n1 n0 ] F7\n"
                  "request F0 41 d+10 6A 11 [ 03 00 10 00 00 00 01 01 ] F7\n"
                  "dump dt1+dt1n F0 41 d+10 6A 12 [ a3 a2 a1 a0 data ] F7\n"
                  "group \"T1\"\n"
                  "param dt1 0x03001000 \"Tone switch\" 0 1\n"
                  "param dt1n 0x03001003 \"Wave number\" 0 254 nibbles=2 show=1\n"
                  "param dt1 0x03001100 \"Reverb send\" 0 127\n");
    uint8_t m[kMaxMessage];
    size_t n = buildMessage(*d, 1, 200, 1, 1, m, sizeof(m)); // 200 = C 8
    CHECK(n == 13 && m[5] == 0x03 && m[6] == 0x00 && m[7] == 0x10 && m[8] == 0x03 && m[9] == 0x0C && m[10] == 0x08);
    CHECK(m[11] == rolandChecksum(m + 5, 6));
    n = buildRequest(*d, 0, 1, 1, m, sizeof(m));
    CHECK(n == 15 && m[13] == rolandChecksum(m + 5, 8));

    // A 129-byte tone: offset 0x80 is address 03 00 11 00.
    std::vector<uint8_t> body = { 0x03, 0x00, 0x10, 0x00 };
    for (int i = 0; i < 129; i++)
        body.push_back(static_cast<uint8_t>(i == 0 ? 1 : (i == 3 ? 0x0C : (i == 4 ? 0x08 : (i == 128 ? 99 : 0)))));
    std::vector<uint8_t> msg = { 0xF0, 0x41, 0x10, 0x6A, 0x12 };
    msg.insert(msg.end(), body.begin(), body.end());
    msg.push_back(rolandChecksum(body.data(), body.size()));
    msg.push_back(0xF7);
    DumpData dd;
    int16_t values[3] = { -1, -1, -1 };
    CHECK(matchDump(*d, msg.data(), msg.size(), 1, dd) && dd.length == 129 && dd.address == 0x03001000);
    CHECK(applyDump(*d, dd, 1, values) == 3 && values[0] == 1 && values[1] == 200 && values[2] == 99);
    values[1] = 17; // write back: 0x11 = nibbles 1, 1
    CHECK(fillDump(*d, values, 1, 1, msg.data(), msg.size()));
    CHECK(matchDump(*d, msg.data(), msg.size(), 1, dd) && dd.data[3] == 1 && dd.data[4] == 1);
}

// then=: a param that also sends another (in range only).
static void testThen()
{
    auto d = load("synth \"J\"\n"
                  "template t F0 v F7\n"
                  "group \"G\"\n"
                  "param t 2 \"Group\" 0 2 then=2\n"
                  "param t 3 \"ID\" 0 127 then=1\n"
                  "param t 4 \"Number\" 0 127\n");
    CHECK(d->params[0].then == 2 && d->params[1].then == 1 && d->params[2].then == 0);
    Definition bad;
    const char* b = "template t F0 v F7\ngroup \"G\"\nparam t 0 \"A\" 0 1 then=1\n";
    CHECK(!parse(b, std::strlen(b), bad));
}

// v+k, n1+k, n0+k: one message carrying three params (a JV-1080 part's
// patch group, ID and number).
static void testOtherValues()
{
    auto d = load("synth \"J\"\n"
                  "template t F0 41 10 6A 12 [ a3 a2 a1 a0 v ] F7\n"
                  "template tp F0 41 10 6A 12 [ a3 a2 a1 a0 v v+1 n1+2 n0+2 ] F7\n"
                  "template tn F0 41 10 6A 12 [ a3 a2 a1 a0 n1 n0 ] F7\n"
                  "group \"G\"\n"
                  "param tp 0x01001002 \"Group\" 0 2\n"
                  "param t 0x01001003 \"ID\" 0 127 init=1 then=-1\n"
                  "param tn 0x01001004 \"Number\" 0 254 nibbles=2 then=-2\n");
    const int16_t values[3] = { 0, 4, 0x1C };
    uint8_t m[kMaxMessage];
    const size_t n = buildMessage(*d, 0, 0, 1, 1, m, sizeof(m), values);
    CHECK(n == 15 && m[5] == 0x01 && m[8] == 0x02 && m[9] == 0 && m[10] == 4 && m[11] == 0x01 && m[12] == 0x0C);
    // The checksum covers all of it.
    unsigned sum = 0;
    for (int i = 5; i <= 12; i++)
        sum += m[i];
    CHECK(m[13] == ((128 - sum % 128) & 0x7F));
    // Without values, the others' init= values.
    CHECK(buildMessage(*d, 0, 0, 1, 1, m, sizeof(m)) == 15 && m[10] == 1 && m[11] == 0 && m[12] == 0);
    Definition bad;
    const char* b = "template t F0 v+0 F7\ngroup \"G\"\nparam t 0 \"A\" 0 1\n";
    CHECK(!parse(b, std::strlen(b), bad));
}

// hint, and a name that moves with the part (name ... stride=).
static void testHintAndPartName()
{
    auto d = load("synth \"J\"\n"
                  "hint \"Part group: pick each part's patch\"\n"
                  "template t F0 41 10 6A 12 [ a3 a2 a1 a0 v ] F7\n"
                  "parts 16 0\n"
                  "dump t F0 41 10 6A 12 [ a3 a2 a1 a0 data ] F7\n"
                  "name t 0x02000000 4 stride=16384\n"
                  "group \"G\"\n"
                  "param t 0x02000010 \"Level\" 0 127 stride=16384\n");
    CHECK(std::strcmp(d->hint, "Part group: pick each part's patch") == 0);
    // Part 3's patch, from 02 02 00 00: its name and level.
    uint8_t m[40] = { 0xF0, 0x41, 0x10, 0x6A, 0x12, 0x02, 0x02, 0x00, 0x00 };
    size_t n = 9;
    const char* nm = "Bass";
    for (int i = 0; i < 0x11; i++)
        m[n++] = i < 4 ? static_cast<uint8_t>(nm[i]) : (i == 0x10 ? 99 : 0);
    unsigned sum = 0;
    for (size_t i = 5; i < n; i++)
        sum += m[i];
    m[n++] = static_cast<uint8_t>((128 - sum % 128) & 0x7F);
    m[n++] = 0xF7;
    DumpData dump;
    CHECK(matchDump(*d, m, n, 1, dump));
    char name[16] = "";
    CHECK(dumpName(*d, dump, 3, name, sizeof(name)) && std::strcmp(name, "Bass") == 0);
    CHECK(!dumpName(*d, dump, 1, name, sizeof(name)));
    int16_t values[1] = { -1 };
    CHECK(applyDump(*d, dump, 3, values) == 1 && values[0] == 99);
    Definition bad;
    const char* b = "template t F0 v F7\nname t 0 4 stride=x\ngroup \"G\"\nparam t 0 \"A\" 0 1\n";
    CHECK(!parse(b, std::strlen(b), bad));
}

// Packed (DSI) dumps and at=: bytes in 7-in-8 packets, params placed by at=.
static void testPackedDump()
{
    auto d = load("synth \"T\"\n"
                  "template n d+B0 63 ph | d+B0 62 pl | d+B0 06 vh | d+B0 26 vl\n"
                  "dump n packed F0 01 26 03 data F7\n"
                  "name n 8 4\n"
                  "group \"G\"\n"
                  "param n 15 \"Cutoff\" 0 254 at=1\n"
                  "param n 0 \"Freq\" 0 120 at=0\n");
    // Bytes 0..11: 60, 200, 0.., "Name" at 8. Packed: 8 then 5 (4 bytes + top).
    const uint8_t plain[12] = { 60, 200, 0, 0, 0, 0, 0, 0, 'N', 'a', 'm', 'e' };
    uint8_t m[32] = { 0xF0, 0x01, 0x26, 0x03 };
    size_t n = 4;
    for (size_t at = 0; at < 12; at += 7)
    {
        uint8_t top = 0;
        for (size_t i = 0; i < 7 && at + i < 12; i++)
            top = static_cast<uint8_t>(top | ((plain[at + i] >> 7) << i));
        m[n++] = top;
        for (size_t i = 0; i < 7 && at + i < 12; i++)
            m[n++] = plain[at + i] & 0x7F;
    }
    m[n++] = 0xF7;
    auto* dump = new DumpData();
    CHECK(matchDump(*d, m, n, 1, *dump) && dump->length == 12);
    int16_t values[2] = { -1, -1 };
    CHECK(applyDump(*d, *dump, 1, values) == 2 && values[0] == 200 && values[1] == 60);
    char name[8] = "";
    CHECK(dumpName(*d, *dump, 1, name, sizeof(name)) && std::strcmp(name, "Name") == 0);
    // Written back: packed again, every byte 7-bit.
    values[0] = 130;
    CHECK(fillDump(*d, values, 1, 1, m, n));
    bool sevenBit = true;
    for (size_t i = 1; i + 1 < n; i++)
        sevenBit = sevenBit && (m[i] & 0x80) == 0;
    CHECK(sevenBit);
    auto* again = new DumpData();
    CHECK(matchDump(*d, m, n, 1, *again));
    int16_t back[2] = { -1, -1 };
    CHECK(applyDump(*d, *again, 1, back) == 2 && back[0] == 130 && back[1] == 60);
    delete dump;
    delete again;
}

// request each and a dump by number: one setting a reply (an E-mu Proteus).
static void testEachRequest()
{
    auto d = load("synth \"P\"\n"
                  "template p F0 18 04 d+00 03 pl ph vl vh F7\n"
                  "request each F0 18 04 d+00 02 pl ph F7\n"
                  "dump p F0 18 04 d+00 03 pl ph data F7\n"
                  "group \"G\"\n"
                  "param p 28 \"Pan\" -7 7\n"
                  "param p 200 \"Far\" 0 255\n");
    CHECK(d->hasEach && d->requestCount == 0);
    uint8_t m[kMaxMessage];
    CHECK(buildEachRequest(*d, 1, 2, 1, m, sizeof(m)) == 8 && m[3] == 0x01 && m[5] == 0x48 && m[6] == 0x01);
    const uint8_t pan[] = { 0xF0, 0x18, 0x04, 0x00, 0x03, 28, 0, 0x7D, 0x7F, 0xF7 }; // -3
    auto* dump = new DumpData();
    int16_t values[2] = { 0, 0 };
    CHECK(matchDump(*d, pan, sizeof(pan), 1, *dump) && applyDump(*d, *dump, 1, values) == 1 && values[0] == -3);
    const uint8_t far[] = { 0xF0, 0x18, 0x04, 0x00, 0x03, 0x48, 0x01, 0x7F, 0x01, 0xF7 }; // 255
    CHECK(matchDump(*d, far, sizeof(far), 1, *dump) && applyDump(*d, *dump, 1, values) == 1 && values[1] == 255);
    char name[8];
    CHECK(!dumpName(*d, *dump, 1, name, sizeof(name)));
    delete dump;
    Definition bad;
    const char* b = "template p F0 v F7\nrequest F0 02 p F7\ngroup \"G\"\nparam p 0 \"A\" 0 1\n";
    CHECK(!parse(b, std::strlen(b), bad));
}

// hex dumps: each byte as two ASCII hex digits (a TX802 performance).
static void testHexDump()
{
    auto d = load("synth \"Y\"\n"
                  "template p F0 43 d+10 1A p v F7\n"
                  "parts 8 0\n"
                  "dump p hex F0 43 d+00 7E 01 68 [ 4C 4D data ] F7\n"
                  "group \"G\"\n"
                  "param p 2 \"Volume\" 0 255 stride=1\n");
    // Bytes 0-3: 00 00 F1 00 as "0000F100", after "LM".
    uint8_t m[24] = { 0xF0, 0x43, 0x00, 0x7E, 0x01, 0x68, 'L', 'M', '0', '0', '0', '0', 'F', '1', '0', '0' };
    size_t n = 16;
    unsigned sum = 0;
    for (size_t i = 6; i < n; i++)
        sum += m[i];
    m[n++] = static_cast<uint8_t>((128 - sum % 128) & 0x7F);
    m[n++] = 0xF7;
    auto* dump = new DumpData();
    CHECK(matchDump(*d, m, n, 1, *dump) && dump->length == 4);
    int16_t v[1] = { -1 };
    CHECK(applyDump(*d, *dump, 1, v) == 1 && v[0] == 241); // part 1: byte 2
    v[0] = -1;
    CHECK(applyDump(*d, *dump, 2, v) == 1 && v[0] == 0); // part 2: byte 3
    // Written back as hex digits, and still a good dump.
    v[0] = 0x3C;
    CHECK(fillDump(*d, v, 2, 1, m, n) && m[14] == '3' && m[15] == 'C' && m[12] == 'F' && m[13] == '1');
    CHECK(matchDump(*d, m, n, 1, *dump));
    delete dump;
}

int main()
{
    testYamaha();
    testRolandChecksum();
    testEmu14Bit();
    testSoundParams();
    testDeviceFollow();
    testSelect();
    testStore();
    testErrors();
    testQueue();
    testYamahaDump();
    testRolandDump();
    testDumpErrors();
    testParts();
    testPartStride();
    testMultiMessage();
    testPatchRewrite();
    testValueMap();
    testJv1080Shapes();
    testThen();
    testOtherValues();
    testHintAndPartName();
    testPackedDump();
    testEachRequest();
    testHexDump();
    if (failures == 0)
        std::printf("all synth definition tests passed\n");
    return failures == 0 ? 0 : 1;
}
