// A hand that goes faster than a file can be read: what is decoded for it, and that what stays on the screen, plays and is
// exported is the picture it would have been. Counted in frames, which are the same on every computer.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "qd/image/ImageOps.h"
#include "qd/media/Media.h"
#include "qd/perf/Stages.h"
#include "qd/playback/Playback.h"
#include "qd/project/Project.h"
#include "qd/render/Renderer.h"

using namespace qd;
using perf::Work;
void qdTestRegister(const char* name, std::function<void()> fn);
void qdTestCheck(bool ok, const char* expr, const char* file, int line);
#define QTEST(name) static void name(); static int reg_##name = (qdTestRegister(#name, name), 0); static void name()
#define QCHECK(c) qdTestCheck((c), #c, __FILE__, __LINE__)

namespace {
constexpr int kFrames = 300;

// 12 s at 25 frames a second, a key frame in every `gop`; no two frames near each other are alike, and something moves, so
// that the encoder has a use for frames nothing else is made from.
std::string film(int w, int h, int gop) {
    static std::map<std::string, std::string> made;
    const std::string name = std::to_string(h) + "p_gop" + std::to_string(gop) + ".mp4";
    if (const auto it = made.find(name); it != made.end()) return it->second;
    const auto dir = std::filesystem::temp_directory_path() / "qd_quick_hand";
    std::filesystem::create_directories(dir);
    EncodeSettings es;
    es.width = w, es.height = h, es.frameRate = FrameRate{Rational(25)}, es.crf = 20, es.gop = gop;
    const std::string path = (dir / name).string();
    auto writer = createMediaWriter(path, es);
    if (!writer) return {};
    for (int i = 0; i < kFrames; ++i) {
        const float v = 0.1f + 0.7f * float((i * 7) % 50) / 50;
        Image img = ops::solid(w, h, Color(v, 0.3f, 0.8f - v, 1));
        ops::drawRect(img, Vec2(float(i % 100) * float(w) / 200, float(h) / 4), Vec2(float(w) / 4, float(h) / 3), Color(0.9f, v, 0.2f, 1));
        if (!writer.value()->writeVideo(img)) return {};
    }
    return made[name] = writer.value()->finish() ? path : std::string();
}

std::vector<uint8_t> bytes(const Image& img) {
    std::vector<uint8_t> px(std::size_t(img.width()) * std::size_t(img.height()) * 4);
    img.toRGBA8(px.data(), img.width() * 4);
    return px;
}

struct Counting {
    Counting() { perf::enableStageTiming(true); perf::resetStageTimes(); }
    ~Counting() { perf::enableStageTiming(false); }
    int64_t operator()(Work w) const { return perf::workDone(w); }
};

Time at(int frame) { return Rational(frame, 25); }

// ---- a file whose frames come unevenly, as a telephone's or a screen recorder's do
using Bytes = std::vector<uint8_t>;
uint32_t number(const Bytes& b, std::size_t i) { return uint32_t(b[i]) << 24 | uint32_t(b[i + 1]) << 16 | uint32_t(b[i + 2]) << 8 | b[i + 3]; }
void setNumber(Bytes& b, std::size_t i, uint32_t v) {
    for (int k = 0; k < 4; ++k) b[i + std::size_t(k)] = uint8_t(v >> (24 - 8 * k));
}
// Where the box named by the last of `path` starts, each inside the one before it; 0 when it is not there.
std::size_t box(const Bytes& b, std::size_t from, std::size_t to, const std::vector<std::string>& path, std::vector<std::size_t>* around = nullptr) {
    for (std::size_t i = from; i + 8 <= to;) {
        std::size_t size = number(b, i);
        if (size == 1 && i + 16 <= to) size = number(b, i + 12);
        if (size < 8 || i + size > to) return 0;
        if (std::string(b.begin() + std::ptrdiff_t(i) + 4, b.begin() + std::ptrdiff_t(i) + 8) == path.front()) {
            if (around) around->push_back(i);
            return path.size() == 1 ? i : box(b, i + 8, i + size, {path.begin() + 1, path.end()}, around);
        }
        i += size;
    }
    return 0;
}

// The same coded pictures as film(320, 180, 12) with other times: 120 frames at the rate, then nothing new for 1.64 s, 120
// more, and the last 60 twice as fast. `times` receives when each begins. Only the table of durations (stts) is another.
std::string unevenFilm(std::vector<double>* times) {
    const std::filesystem::path from = film(320, 180, 12), to = from.parent_path() / "uneven.mp4";
    std::ifstream in(from, std::ios::binary);
    Bytes b((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    std::vector<std::size_t> around;
    const std::size_t stts = box(b, 0, b.size(), {"moov", "trak", "mdia", "minf", "stbl", "stts"}, &around), mdat = box(b, 0, b.size(), {"mdat"});
    if (!stts || stts < mdat || number(b, stts + 12) != 1 || number(b, stts + 16) != uint32_t(kFrames)) return {};  // one duration for all, behind the pictures
    const uint32_t length = number(b, stts + 20), wait = length * 41;
    if (const std::size_t list = box(b, 0, b.size(), {"moov", "trak", "edts", "elst"})) setNumber(b, list + 16, number(b, list + 16) * 2);  // the longer film, all of it
    Bytes table;
    for (const uint32_t v : {119u, length, 1u, length + wait, 120u, length, 60u, length / 2}) {
        table.resize(table.size() + 4);
        setNumber(table, table.size() - 4, v);
    }
    setNumber(b, stts + 12, 4);
    b.erase(b.begin() + std::ptrdiff_t(stts) + 16, b.begin() + std::ptrdiff_t(stts) + 24);
    b.insert(b.begin() + std::ptrdiff_t(stts) + 16, table.begin(), table.end());
    for (const std::size_t i : around) setNumber(b, i, number(b, i) + 24);
    std::ofstream(to, std::ios::binary).write(reinterpret_cast<const char*>(b.data()), std::streamsize(b.size()));
    times->clear();
    for (int i = 0; i < kFrames; ++i) times->push_back(i < 120 ? i / 25.0 : i < 240 ? (i + 41) / 25.0 : (240 + 41) / 25.0 + (i - 240) / 50.0);
    return to.string();
}
}  // namespace

// Frames that come unevenly: what is shown at a time is the last frame that has begun by then, for as long as it takes the
// next to begin - read in order, jumped to, and out of what is still at hand.
QTEST(quick_hand_a_frame_is_shown_until_the_next_one_begins) {
    std::vector<double> times;
    const std::string file = unevenFilm(&times);
    QCHECK(!file.empty());
    if (file.empty()) return;
    auto even = openMediaReader(film(320, 180, 12)), uneven = openMediaReader(file);
    QCHECK(even && uneven);
    if (!even || !uneven) return;
    std::vector<std::vector<uint8_t>> pictures;
    for (int i = 0; i < kFrames; ++i) pictures.push_back(bytes(*even.value()->videoFrame(at(i)).value()));
    const auto shows = [&](MediaReader& reader, int ms) {
        const auto f = reader.videoFrame(Rational(ms, 1000));
        const auto due = std::ranges::upper_bound(times, ms / 1000.0 + 1e-6) - times.begin() - 1;
        return f && f.value() && bytes(*f.value()) == pictures[std::size_t(due)];
    };
    int wrong = 0;
    for (int ms = 3; ms < 12600; ms += 13) wrong += !shows(*uneven.value(), ms);  // in order
    QCHECK(wrong == 0);
    for (const int ms : {6200, 4761, 6439, 6441, 4799, 4801, 6000, 5999, 11200, 11261, 11279, 4900, 0, 6439}) wrong += !shows(*uneven.value(), ms);  // there and back
    QCHECK(wrong == 0);
    for (const int ms : {4799, 4801, 5500, 6399, 6438, 6441, 11241, 11259, 12400}) wrong += !shows(*openMediaReader(file).value(), ms);  // straight there
    QCHECK(wrong == 0);
    // In the wait the frame is at hand, however far into it the time is.
    QCHECK(shows(*uneven.value(), 4790));
    const Counting done;
    for (const int ms : {4900, 5400, 6430, 5000}) wrong += !shows(*uneven.value(), ms);
    QCHECK(wrong == 0 && done(Work::Decoded) == 0 && done(Work::Sought) == 0);
}

// Wherever a file is entered, the frame is to the bit the one that reading it from the start gives, though the frames that
// nothing else is made from were left out on the way.
QTEST(quick_hand_a_jump_leaves_out_what_no_frame_needs) {
    for (const int gop : {250, 12}) {
        const std::string file = film(320, 180, gop);
        auto straight = openMediaReader(file);
        QCHECK(bool(straight));
        if (!straight) return;
        std::vector<std::vector<uint8_t>> right;
        for (int i = 0; i < kFrames; ++i) {
            const auto f = straight.value()->videoFrame(at(i));
            QCHECK(f && f.value());
            right.push_back(f && f.value() ? bytes(*f.value()) : std::vector<uint8_t>());
        }
        int wrong = 0;
        for (const int i : {240, 131, 299, 13, 12, 11, 249, 250, 251, 70, 200, 0}) {
            auto fresh = openMediaReader(file);
            const auto f = fresh.value()->videoFrame(at(i));
            if (!f || !f.value() || bytes(*f.value()) != right[std::size_t(i)]) ++wrong;
        }
        auto one = openMediaReader(file);
        for (const int i : {240, 131, 299, 13, 100, 60, 180, 179, 230, 5, 290}) {
            const auto f = one.value()->videoFrame(at(i));
            if (!f || !f.value() || bytes(*f.value()) != right[std::size_t(i)]) ++wrong;
        }
        QCHECK(wrong == 0);
    }
    auto reader = openMediaReader(film(320, 180, 250));
    const Counting done;
    QCHECK(bool(reader.value()->videoFrame(at(240))));
    std::printf("  frame 240 of a stretch without key frames: %d decoded\n", int(done(Work::Decoded)));
    QCHECK(done(Work::Decoded) < 215);  // 241 when every one is
}

// On to a frame ahead: from where the reader stands when that is the shorter way, and from the key frame between when that is.
QTEST(quick_hand_takes_the_shorter_way) {
    {
        auto reader = openMediaReader(film(320, 180, 250));
        QCHECK(bool(reader.value()->videoFrame(at(100))));
        const Counting done;
        QCHECK(bool(reader.value()->videoFrame(at(200))));  // four seconds on, and the key frame is a hundred frames back
        QCHECK(done(Work::Sought) == 0 && done(Work::Decoded) <= 100);
    }
    {
        auto reader = openMediaReader(film(320, 180, 12));
        QCHECK(bool(reader.value()->videoFrame(at(100))));
        const Counting done;
        QCHECK(bool(reader.value()->videoFrame(at(146))));  // less than two seconds on, and the key frame is two frames before it
        QCHECK(done(Work::Sought) == 1 && done(Work::Decoded) <= 6);
    }
}

// A frame nobody waits for any more is left at once, and what was read towards it is not lost to the next.
QTEST(quick_hand_leaves_what_is_not_wanted) {
    const std::string file = film(320, 180, 250);
    auto straight = openMediaReader(file), reader = openMediaReader(file);
    const auto want = straight.value()->videoFrame(at(220));
    const Counting done;
    {
        FrameWish wish;
        int asked = 0;
        wish.stillWanted = [&asked] { return ++asked < 30; };
        const auto f = reader.value()->videoFrame(at(200));
        QCHECK(!f && wish.givenUp);
    }
    QCHECK(done(Work::GivenUp) == 1 && done(Work::Sought) == 1 && done(Work::Decoded) < 40);
    const auto f = reader.value()->videoFrame(at(220));
    QCHECK(f && bytes(*f.value()) == bytes(*want.value()));
    QCHECK(done(Work::Sought) == 1);  // it went on from there
    {
        FrameWish wish;  // left before anything of the new place has come out
        int asked = 0;
        wish.stillWanted = [&asked] { return ++asked < 3; };
        QCHECK(!reader.value()->videoFrame(at(10)) && wish.givenUp);
    }
    const auto back = reader.value()->videoFrame(at(10)), plain = straight.value()->videoFrame(at(10));
    QCHECK(back && plain && bytes(*back.value()) == bytes(*plain.value()));
}

// Something to look at while the frame is on its way costs one key frame, once; and it is never taken for the frame.
QTEST(quick_hand_a_glimpse_is_one_key_frame) {
    const std::string file = film(1280, 720, 250);
    auto reader = openMediaReader(file);
    const auto first = openMediaReader(file).value()->videoFrame(at(0));
    {
        const Counting done;
        for (int i = 0; i < 3; ++i) {
            FrameWish wish;
            wish.glimpse = true;
            int told = 0;
            wish.onApproximate = [&told] { ++told; };
            const auto f = reader.value()->videoFrame(at(200 + i));
            QCHECK(f && wish.approximate && !wish.exact() && told == 1 && std::abs(wish.offBy + (200 + i) / 25.0) < 1e-3);
            QCHECK(f && bytes(*f.value()) == bytes(*first.value()));
        }
        QCHECK(done(Work::Glimpsed) == 1 && done(Work::Decoded) == 0);
        FrameWish closer;
        closer.glimpse = true, closer.within = 1;  // what is on the screen is nearer than that
        QCHECK(!reader.value()->videoFrame(at(203)) && closer.givenUp);
        QCHECK(done(Work::Glimpsed) == 1 && done(Work::Decoded) == 0);
    }
    {
        FrameWish wish;  // where the frame itself is quickly there, that is what comes
        wish.glimpse = true;
        const auto f = reader.value()->videoFrame(at(2)), right = openMediaReader(file).value()->videoFrame(at(2));
        QCHECK(f && right && wish.exact() && bytes(*f.value()) == bytes(*right.value()));
    }
    auto p = std::make_shared<Project>();
    auto s = p->addSequence("s", 640, 360, FrameRate{Rational(25)});
    Editor e(p);
    auto v = e.addTrack(*s, TrackType::Video);
    QCHECK(bool(e.addMediaClip(*s, v.value()->id, file, Rational(0))));
    Renderer r(*p), fresh(*p);
    RenderSettings rs;
    rs.backend = RenderBackend::Cpu;
    std::vector<uint8_t> glimpse;
    {
        FrameWish wish;
        wish.glimpse = true;
        const auto f = r.renderFrame(*s, at(240), rs);
        QCHECK(f && wish.approximate);
        if (f) glimpse = bytes(*f.value());
    }
    {
        FrameWish wish;
        wish.stillWanted = [] { return false; };
        QCHECK(!r.renderFrame(*s, at(120), rs));  // an error, and not a frame without its clip
    }
    const auto now = r.renderFrame(*s, at(240), rs), right = fresh.renderFrame(*s, at(240), rs);
    QCHECK(now && right && bytes(*now.value()) == bytes(*right.value()) && bytes(*now.value()) != glimpse);
    const auto left = r.renderFrame(*s, at(120), rs), there = fresh.renderFrame(*s, at(120), rs);
    QCHECK(left && there && bytes(*left.value()) == bytes(*there.value()));
}

// A quick drag over a file of long stretches: something is shown on the way, most of what it passes is not decoded, and the
// picture that stays is the frame under the playhead.
QTEST(quick_hand_a_drag_shows_and_settles) {
    const std::string file = film(1280, 720, 250);
    auto p = std::make_shared<Project>();
    auto s = p->addSequence("s", 640, 360, FrameRate{Rational(25)});
    Editor e(p);
    auto v = e.addTrack(*s, TrackType::Video);
    QCHECK(bool(e.addMediaClip(*s, v.value()->id, file, Rational(0))));
    PlaybackEngine::Options o;
    o.quality = 1, o.backend = RenderBackend::Cpu, o.renderWorkers = 2;
    PlaybackEngine pb(p, s, o);
    QCHECK(pb.waitForFrame(0, 20000));
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    pb.seek(at(240));
    QCHECK(pb.waitForFrame(240, 20000));
    for (int i = 0; i < 400 && pb.stats().glimpses == 0; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(5));
    QCHECK(pb.stats().glimpses == 1);
    int64_t shown = -1;
    (void)pb.frame(&shown);
    QCHECK(shown == 240);  // a glimpse that comes late does not take the place of the frame
    for (int f = 235; f > 0; f -= 6) {
        pb.scrub(at(f));
        std::this_thread::sleep_for(std::chrono::milliseconds(4));
        (void)pb.frame();
    }
    pb.scrub(at(77));
    QCHECK(pb.waitForFrame(77, 20000));
    const auto stays = pb.frame(&shown);
    Renderer fresh(*p);
    RenderSettings rs;
    rs.backend = RenderBackend::Cpu, rs.forDisplay = true;
    const auto right = fresh.renderFrame(*s, at(77), rs);
    QCHECK(shown == 77 && stays && right && bytes(*stays) == bytes(*right.value()));
    std::printf("  %d frames given up on the way\n", int(pb.stats().framesGivenUp));
}

// The clip under the playhead is what a glimpse is of: a frame of the clip before, however near in time, does not stand in
// its way.
QTEST(quick_hand_a_glimpse_is_of_the_clip_under_the_playhead) {
    const std::string file = film(1280, 720, 250);
    auto p = std::make_shared<Project>();
    auto s = p->addSequence("s", 640, 360, FrameRate{Rational(25)});
    Editor e(p);
    auto v = e.addTrack(*s, TrackType::Video);
    auto one = e.addMediaClip(*s, v.value()->id, file, Rational(0)), two = e.addMediaClip(*s, v.value()->id, file, Rational(20));
    QCHECK(one && two);
    if (!one || !two) return;
    one.value()->duration = Rational(4);
    two.value()->start = Rational(4), two.value()->sourceIn = Rational(6), two.value()->duration = Rational(5);
    s->touch();
    PlaybackEngine::Options o;
    o.quality = 1, o.backend = RenderBackend::Cpu, o.renderWorkers = 1;  // one worker: the glimpse is over before the frame is begun
    PlaybackEngine pb(p, s, o);
    pb.seek(at(98));
    QCHECK(pb.waitForFrame(98, 20000));
    int64_t shown = -1;
    (void)pb.frame(&shown);
    const auto before = pb.stats().glimpses;
    pb.seek(at(104));  // six frames on, a hundred and fifty into the file, whose key frame is at its start
    for (int i = 0; i < 4000 && pb.stats().glimpses == before; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(2));
    QCHECK(pb.stats().glimpses == before + 1);
    (void)pb.frame(&shown);
    QCHECK(shown >= 100 && shown <= 104);
    QCHECK(pb.waitForFrame(104, 20000));
}
