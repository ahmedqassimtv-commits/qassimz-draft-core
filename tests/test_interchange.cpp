// Interchange tests: XML parser, FCP7 XML (Premiere), FCPXML, EDL, OTIO, .prproj.
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <vector>

#include <zlib.h>

#include "qd/audio/AudioEffects.h"
#include "qd/graph/Node.h"
#include "qd/graph/NodeGraph.h"
#include "qd/interop/Interchange.h"
#include "qd/interop/Xml.h"

using namespace qd;
namespace fs = std::filesystem;
namespace ic = qd::interchange;

void qdTestRegister(const char* name, std::function<void()> fn);
void qdTestCheck(bool ok, const char* expr, const char* file, int line);
#define ITEST(name) static void name(); static int reg_##name = (qdTestRegister(#name, name), 0); static void name()
#define ICHECK(c) qdTestCheck((c), #c, __FILE__, __LINE__)

namespace {

fs::path dir() {
    auto d = fs::temp_directory_path() / "qd_interchange";
    fs::create_directories(d);
    return d;
}

ClipPtr media(const std::string& path, Rational start, Rational dur, Rational in) {
    auto c = std::make_shared<Clip>();
    c->kind = Clip::Kind::Media;
    c->mediaPath = path;
    c->name = fs::path(path).filename().string();
    c->start = start;
    c->duration = dur;
    c->sourceIn = in;
    return c;
}

// V1: A [0,4) + B [4,9) with a 1 s dissolve; V2: title [1,3) and a scaled clip [5,7); A1: music [0,9)
std::shared_ptr<Project> sample() {
    auto p = std::make_shared<Project>();
    auto seq = p->addSequence("Main Edit", 1920, 1080, FrameRate{Rational(25)});
    auto v1 = std::make_shared<Track>(), v2 = std::make_shared<Track>(), a1 = std::make_shared<Track>();
    v1->name = "V1"; v2->name = "V2"; a1->name = "A1";
    a1->type = TrackType::Audio;
    auto a = media("/media/clipA.mp4", Rational(0), Rational(4), Rational(2));
    a->useAudio = false;
    auto blur = NodeRegistry::instance().create("filter.blur");
    blur->setFloat("radius", 12);
    a->effects.push_back(blur);
    auto b = media("/media/clipB.mp4", Rational(4), Rational(5), Rational(2, 5));
    b->useAudio = false;
    b->transitionIn = Transition{"transition.dissolve", Rational(1)};
    b->motion.opacity.set(0.8f);
    v1->clips = {a, b};
    auto text = NodeRegistry::instance().create("fx.generate.text");
    text->setString("text", "عنوان عربي");
    auto g = std::make_shared<NodeGraph>();
    g->setOutput(g->add(text));
    auto title = std::make_shared<Clip>();
    title->kind = Clip::Kind::Generator;
    title->name = "Title";
    title->start = Rational(1);
    title->duration = Rational(2);
    title->generator = g;
    auto pip = media("/media/clipA.mp4", Rational(5), Rational(2), Rational(0));
    pip->useAudio = false;
    pip->motion.scale.set({0.5f, 0.5f});
    pip->motion.position.set({480, -270});
    v2->clips = {title, pip};
    auto music = media("/media/music.m4a", Rational(0), Rational(9), Rational(0));
    music->useVideo = false;
    music->volumeDb.set(-6);
    a1->clips = {music};
    seq->videoTracks = {v1, v2};
    seq->audioTracks = {a1};
    return p;
}

const Clip* clipAt(const Sequence& s, TrackType t, size_t track, Rational time) {
    const auto& list = t == TrackType::Video ? s.videoTracks : s.audioTracks;
    if (track >= list.size()) return nullptr;
    for (const auto& c : list[track]->clips)
        if (c->contains(time)) return c.get();
    return nullptr;
}

} // namespace

ITEST(xml_parser_handles_real_world_syntax) {
    auto d = xml::parse("\xEF\xBB\xBF<?xml version=\"1.0\"?>\n<!DOCTYPE xmeml>\n<!-- c --><a x='1' y=\"&amp;&#1576;\"><b>t&lt;1&gt;</b>"
                        "<c/><b><![CDATA[<raw>]]></b></a>");
    ICHECK(d.ok());
    if (!d) return;
    const auto* a = d.value().root.get();
    ICHECK(a->name == "a" && a->attrOr("x") == "1" && a->attrOr("y") == "&\xD8\xA8");
    ICHECK(a->childrenNamed("b").size() == 2 && a->childText("b") == "t<1>" && a->childrenNamed("b")[1]->text == "<raw>");
    ICHECK(!xml::parse("<a><b></a>").ok());
    ICHECK(!xml::parse("<a x=1/>").ok());
    // writer round trip
    auto again = xml::parse(xml::write(*a));
    ICHECK(again.ok() && again.value().root->attrOr("y") == "&\xD8\xA8");
}

ITEST(roundtrip_through_every_export_format) {
    auto p = sample();
    const Sequence& src = *p->sequences[0];
    for (ic::Format f : {ic::Format::FCP7Xml, ic::Format::FCPXML, ic::Format::OTIO, ic::Format::EDL}) {
        const char* ext = f == ic::Format::FCP7Xml ? ".xml" : f == ic::Format::FCPXML ? ".fcpxml" : f == ic::Format::OTIO ? ".otio" : ".edl";
        const auto path = (dir() / (std::string("main") + ext)).string();
        ICHECK(ic::exportSequence(*p, src, path).ok());
        ic::ImportReport rep;
        auto r = ic::importFile(path, &rep);
        ICHECK(r.ok());
        if (!r) { std::printf("  %s: %s\n", ext, r.error().message.c_str()); continue; }
        const Sequence& s = *r.value()->sequences[0];
        ICHECK(s.frameRate.fps == Rational(25));
        // V1 cut + dissolve survive everywhere
        const Clip* a = clipAt(s, TrackType::Video, 0, Rational(1));
        const Clip* b = clipAt(s, TrackType::Video, 0, Rational(6));
        ICHECK(a && b);
        if (!a || !b) { std::printf("  %s: V1 clips missing\n", ext); continue; }
        ICHECK(a->start == Rational(0) && a->duration == Rational(4) && a->sourceIn == Rational(2));
        ICHECK(fs::path(a->mediaPath).filename() == "clipA.mp4");
        ICHECK(b->start == Rational(4) && b->duration == Rational(5) && b->sourceIn == Rational(2, 5));
        ICHECK(b->transitionIn && b->transitionIn->duration == Rational(1));
        // music on A1
        const Clip* m = clipAt(s, TrackType::Audio, 0, Rational(8));
        ICHECK(m && m->duration == Rational(9) && fs::path(m->mediaPath).filename() == "music.m4a");
        if (f == ic::Format::EDL) {
            ICHECK(s.width == 1920);
            continue;  // CMX 3600: one video track, no effects
        }
        ICHECK(s.width == 1920 && s.height == 1080);
        ICHECK(!a->effects.empty() && a->effects[0]->typeName() == "filter.blur" &&
               std::abs(a->effects[0]->getFloat("radius", Rational(0)) - 12) < 1e-3f);
        ICHECK(std::abs(b->motion.opacity.staticValue() - 0.8f) < 1e-3f);
        ICHECK(m && std::abs(m->volumeDb.staticValue() + 6) < 0.05f);
        const Clip* pip = clipAt(s, TrackType::Video, 1, Rational(6));
        ICHECK(pip && std::abs(pip->motion.scale.staticValue().x - 0.5f) < 1e-3f &&
               std::abs(pip->motion.position.staticValue().x - 480) < 0.5f && std::abs(pip->motion.position.staticValue().y + 270) < 0.5f);
        const Clip* title = clipAt(s, TrackType::Video, 1, Rational(2));
        ICHECK(title && title->kind == Clip::Kind::Generator && title->generator);
        if (title && title->generator)
            for (const auto& [id, n] : title->generator->nodes()) ICHECK(n->getString("text") == "عنوان عربي");
        if (!rep.warnings.empty()) for (auto& w : rep.warnings) std::printf("  %s warning: %s\n", ext, w.c_str());
    }
}

ITEST(imports_premiere_style_fcp7_xml) {
    // As Premiere writes it: file defined once then referenced, -1 start/end around a centred transition
    // (in/out then include the media under the transition),
    // NTSC rate, Basic Motion/Opacity/Audio Levels, an effect we know and one we don't.
    const char* x = R"(<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE xmeml>
<xmeml version="4"><project><name>P</name><children><sequence id="sequence-1"><name>Edit 29.97</name>
<rate><timebase>30</timebase><ntsc>TRUE</ntsc></rate>
<media><video><format><samplecharacteristics><width>3840</width><height>2160</height></samplecharacteristics></format>
<track>
 <clipitem id="c1"><name>A</name><start>0</start><end>-1</end><in>30</in><out>165</out>
  <file id="file-1"><name>A.mov</name><pathurl>file://localhost/Volumes/Media/A%20shot.mov</pathurl></file>
  <filter><effect><name>Gaussian Blur</name><effectid>GaussianBlur</effectid>
   <parameter><parameterid>blurriness</parameterid><name>Blurriness</name><value>20</value>
    <keyframe><when>0</when><value>0</value></keyframe><keyframe><when>30</when><value>20</value></keyframe></parameter></effect></filter>
  <filter><effect><name>Some Plugin FX</name></effect></filter>
  <filter><effect><name>Basic Motion</name><effectid>basic</effectid>
   <parameter><parameterid>scale</parameterid><value>150</value></parameter></effect></filter>
 </clipitem>
 <transitionitem><start>105</start><end>135</end><alignment>center</alignment><effect><name>Cross Dissolve</name></effect></transitionitem>
 <clipitem id="c2"><name>A again</name><start>-1</start><end>300</end><in>15</in><out>210</out><file id="file-1"/></clipitem>
</track></video>
<audio><track><clipitem id="c3"><name>A</name><start>0</start><end>120</end><in>30</in><out>150</out><file id="file-1"/>
 <filter><effect><name>Audio Levels</name><effectid>audiolevels</effectid><parameter><parameterid>level</parameterid><value>0.5</value></parameter></effect></filter>
</clipitem></track></audio></media></sequence></children></project></xmeml>)";
    ic::ImportReport rep;
    auto r = ic::importFcp7Xml(x, "", rep);
    ICHECK(r.ok());
    if (!r) { std::printf("  %s\n", r.error().message.c_str()); return; }
    const Sequence& s = *r.value()->sequences[0];
    ICHECK(s.name == "Edit 29.97" && s.width == 3840 && s.frameRate.fps == Rational(30000, 1001));
    ICHECK(s.videoTracks.size() == 1 && s.videoTracks[0]->clips.size() == 2);
    const Rational fd(1001, 30000);
    const Clip& a = *s.videoTracks[0]->clips[0];
    const Clip& b = *s.videoTracks[0]->clips[1];
    ICHECK(a.mediaPath == "/Volumes/Media/A shot.mov" && b.mediaPath == a.mediaPath);
    ICHECK(a.start == Rational(0) && a.duration == Rational(120) * fd && a.sourceIn == Rational(30) * fd);
    ICHECK(b.start == Rational(120) * fd && b.end() == Rational(300) * fd && b.sourceIn == Rational(30) * fd);
    ICHECK(b.transitionIn && b.transitionIn->type == "transition.dissolve" && b.transitionIn->duration == Rational(30) * fd);
    ICHECK(a.effects.size() == 1 && a.effects[0]->typeName() == "filter.blur");
    if (!a.effects.empty()) ICHECK(a.effects[0]->param("radius").f.keyframes().size() == 2);
    ICHECK(std::abs(a.motion.scale.staticValue().x - 1.5f) < 1e-4f);
    ICHECK(rep.effectsUnmapped == 1 && !rep.warnings.empty());
    ICHECK(s.audioTracks.size() == 1 && std::abs(s.audioTracks[0]->clips[0]->volumeDb.staticValue() + 6.02f) < 0.05f);
    ICHECK(rep.missingMedia.size() == 1);
}

ITEST(imports_fcpxml_with_connected_clips_and_titles) {
    const char* x = R"(<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE fcpxml>
<fcpxml version="1.11"><resources>
 <format id="r1" frameDuration="1001/24000s" width="1920" height="1080"/>
 <asset id="r2" name="Interview" start="3600s" duration="600s" hasVideo="1" hasAudio="1" format="r1">
  <media-rep kind="original-media" src="file:///Users/me/Interview.mov"/></asset>
 <asset id="r3" name="Broll" start="0s" duration="60s" hasVideo="1" format="r1"><media-rep kind="original-media" src="file:///Users/me/Broll.mov"/></asset>
 <effect id="r4" name="Basic Title" uid="x"/>
</resources>
<library><event name="E"><project name="Doc Cut"><sequence format="r1" tcStart="3600s" duration="20s">
<spine>
 <asset-clip ref="r2" offset="3600s" start="3610s" duration="10s" name="Interview">
  <asset-clip ref="r3" lane="1" offset="3612s" start="5s" duration="3s" name="Broll"><adjust-transform scale="0.5 0.5" position="10 0"/></asset-clip>
  <title ref="r4" lane="2" offset="3611s" duration="2s" name="Lower third"><text><text-style ref="ts1">مرحبا</text-style></text>
   <text-style-def id="ts1"><text-style font="Noto Naskh Arabic" fontSize="80" fontColor="1 0 0 1"/></text-style-def></title>
 </asset-clip>
 <transition name="Cross Dissolve" offset="3609.5s" duration="1s"/>
 <gap offset="3610s" start="3600s" duration="5s"/>
 <asset-clip ref="r3" offset="3615s" start="0s" duration="5s" name="Broll end"/>
</spine></sequence></project></event></library></fcpxml>)";
    ic::ImportReport rep;
    auto r = ic::importFcpxml(x, "", rep);
    ICHECK(r.ok());
    if (!r) { std::printf("  %s\n", r.error().message.c_str()); return; }
    const Sequence& s = *r.value()->sequences[0];
    ICHECK(s.name == "Doc Cut" && s.frameRate.fps == Rational(24000, 1001));
    const Clip* iv = clipAt(s, TrackType::Video, 0, Rational(1));
    ICHECK(iv && iv->mediaPath == "/Users/me/Interview.mov" && iv->sourceIn == Rational(10) && iv->duration == Rational(10));
    const Clip* br = clipAt(s, TrackType::Video, 1, Rational(13, 1) / Rational(5));  // 2.6 s
    ICHECK(br && br->sourceIn == Rational(5) && std::abs(br->motion.scale.staticValue().x - 0.5f) < 1e-4f &&
           std::abs(br->motion.position.staticValue().x - 108) < 0.5f);
    const Clip* title = clipAt(s, TrackType::Video, 2, Rational(3, 2));
    ICHECK(title && title->kind == Clip::Kind::Generator);
    if (title && title->generator)
        for (const auto& [id, n] : title->generator->nodes()) ICHECK(n->getString("text") == "مرحبا" && n->getString("font") == "Noto Naskh Arabic");
    const Clip* end = clipAt(s, TrackType::Video, 0, Rational(16));
    ICHECK(end && end->start == Rational(15));
}

ITEST(imports_cmx3600_edl_with_dissolve_and_drop_frame) {
    const char* e = "TITLE: Promo\nFCM: DROP FRAME\n\n"
                    "001  TAPE01   V     C        00:00:10;00 00:00:15;00 01:00:00;00 01:00:05;00\n"
                    "* FROM CLIP NAME: shot1.mov\n"
                    "002  TAPE01   V     C        00:00:15;00 00:00:15;00 01:00:05;00 01:00:05;00\n"
                    "002  TAPE02   V     D    030 00:01:00;00 00:01:04;00 01:00:05;00 01:00:09;00\n"
                    "* FROM CLIP NAME: shot1.mov\n* TO CLIP NAME: shot2.mov\n"
                    "003  TAPE03   AA    C        00:00:00;00 00:00:09;00 01:00:00;00 01:00:09;00\n"
                    "* SOURCE FILE: /audio/vo.wav\n";
    ic::ImportReport rep;
    auto r = ic::importEdl(e, FrameRate{Rational(25)}, rep);
    ICHECK(r.ok());
    if (!r) return;
    const Sequence& s = *r.value()->sequences[0];
    ICHECK(s.frameRate.fps == Rational(30000, 1001));
    ICHECK(s.videoTracks.size() == 1 && s.videoTracks[0]->clips.size() == 2);
    const Clip& b = *s.videoTracks[0]->clips[1];
    ICHECK(b.transitionIn && b.transitionIn->duration == Rational(30) * Rational(1001, 30000));
    ICHECK(s.audioTracks.size() == 1 && s.audioTracks[0]->clips[0]->mediaPath == "/audio/vo.wav");
    // Drop-frame timecode: 00:01:00;02 is frame 1800 (frames ;00 and ;01 of minute 1 don't exist).
    const Clip& a = *s.videoTracks[0]->clips[0];
    ICHECK(a.start == Rational(0) && a.sourceIn == Rational(300) * Rational(1001, 30000));
    ICHECK(b.sourceIn == Rational(1798) * Rational(1001, 30000));
}

ITEST(otio_reads_files_from_other_tools) {
    // Minimal OTIO as written by the OpenTimelineIO library (Clip.1 + media_reference, Gap, Transition).
    const char* j = R"({"OTIO_SCHEMA":"Timeline.1","name":"From Resolve","global_start_time":null,
 "tracks":{"OTIO_SCHEMA":"Stack.1","children":[{"OTIO_SCHEMA":"Track.1","kind":"Video","name":"V1","children":[
  {"OTIO_SCHEMA":"Gap.1","source_range":{"OTIO_SCHEMA":"TimeRange.1","start_time":{"OTIO_SCHEMA":"RationalTime.1","rate":24,"value":0},"duration":{"OTIO_SCHEMA":"RationalTime.1","rate":24,"value":24}}},
  {"OTIO_SCHEMA":"Clip.1","name":"c1","media_reference":{"OTIO_SCHEMA":"ExternalReference.1","target_url":"file:///mnt/c1.mov"},
   "source_range":{"OTIO_SCHEMA":"TimeRange.1","start_time":{"OTIO_SCHEMA":"RationalTime.1","rate":24,"value":48},"duration":{"OTIO_SCHEMA":"RationalTime.1","rate":24,"value":72}}},
  {"OTIO_SCHEMA":"Transition.1","transition_type":"SMPTE_Dissolve","in_offset":{"OTIO_SCHEMA":"RationalTime.1","rate":24,"value":6},"out_offset":{"OTIO_SCHEMA":"RationalTime.1","rate":24,"value":6}},
  {"OTIO_SCHEMA":"Clip.1","name":"c2","media_reference":{"OTIO_SCHEMA":"ExternalReference.1","target_url":"file:///mnt/c2.mov"},
   "source_range":{"OTIO_SCHEMA":"TimeRange.1","start_time":{"OTIO_SCHEMA":"RationalTime.1","rate":24,"value":0},"duration":{"OTIO_SCHEMA":"RationalTime.1","rate":24,"value":48}}}
 ]}]}})";
    ic::ImportReport rep;
    auto r = ic::importOtio(j, rep);
    ICHECK(r.ok());
    if (!r) return;
    const Sequence& s = *r.value()->sequences[0];
    ICHECK(s.frameRate.fps == Rational(24) && s.videoTracks[0]->clips.size() == 2);
    const Clip& c1 = *s.videoTracks[0]->clips[0];
    const Clip& c2 = *s.videoTracks[0]->clips[1];
    ICHECK(c1.start == Rational(1) && c1.sourceIn == Rational(2) && c1.duration == Rational(3) && c1.mediaPath == "/mnt/c1.mov");
    ICHECK(c2.start == Rational(4) && c2.transitionIn && c2.transitionIn->duration == Rational(1, 2));
}

ITEST(premiere_project_best_effort) {
    // Synthetic .prproj following the object/reference layout of real projects, gzip-compressed.
    const char* x = R"(<?xml version="1.0" encoding="UTF-8" ?>
<PremiereData Version="3">
 <Sequence ObjectUID="seq-1" ClassID="x" Version="11"><Name>Premiere Seq</Name>
  <TrackGroups Version="1"><TrackGroup Version="1" Index="0"><First>228cda18-3625-4d2d-951e-348879e4ed93</First><Second ObjectRef="10"/></TrackGroup>
   <TrackGroup Version="1" Index="1"><First>80b8e3d5-6dca-4195-aefb-cb5f407ab009</First><Second ObjectRef="20"/></TrackGroup></TrackGroups></Sequence>
 <VideoTrackGroup ObjectID="10"><TrackGroup Version="1"><FrameRect>0,0,1280,720</FrameRect><FrameRate>10160640000</FrameRate>
  <Tracks Version="1"><Track Index="0" ObjectURef="vt-1"/></Tracks></TrackGroup></VideoTrackGroup>
 <AudioTrackGroup ObjectID="20"><TrackGroup Version="1"><Tracks Version="1"><Track Index="0" ObjectURef="at-1"/></Tracks></TrackGroup></AudioTrackGroup>
 <VideoClipTrack ObjectUID="vt-1"><ClipTrack Version="1"><ClipItems Version="1"><TrackItems Version="1"><TrackItem Index="0" ObjectRef="30"/></TrackItems></ClipItems></ClipTrack></VideoClipTrack>
 <AudioClipTrack ObjectUID="at-1"><ClipTrack Version="1"><ClipItems Version="1"><TrackItems Version="1"><TrackItem Index="0" ObjectRef="31"/></TrackItems></ClipItems></ClipTrack></AudioClipTrack>
 <VideoClipTrackItem ObjectID="30"><ClipTrackItem Version="1">
   <ComponentOwner Version="1"><Components ObjectRef="50"/></ComponentOwner>
   <TrackItem Version="1"><Start>0</Start><End>762048000000</End></TrackItem><SubClip ObjectRef="40"/></ClipTrackItem></VideoClipTrackItem>
 <AudioClipTrackItem ObjectID="31"><ClipTrackItem Version="1"><TrackItem Version="1"><Start>0</Start><End>508032000000</End></TrackItem><SubClip ObjectRef="41"/></ClipTrackItem></AudioClipTrackItem>
 <SubClip ObjectID="40"><Name>Shot 1</Name><Clip ObjectRef="42"/></SubClip>
 <SubClip ObjectID="41"><Name>Shot 1</Name><Clip ObjectRef="43"/></SubClip>
 <VideoClip ObjectID="42"><Clip Version="1"><InPoint>254016000000</InPoint><Source ObjectRef="44"/></Clip></VideoClip>
 <AudioClip ObjectID="43"><Clip Version="1"><InPoint>0</InPoint><Source ObjectRef="45"/></Clip></AudioClip>
 <VideoMediaSource ObjectID="44"><MediaSource Version="1"><Media ObjectURef="m-1"/></MediaSource></VideoMediaSource>
 <AudioMediaSource ObjectID="45"><MediaSource Version="1"><Media ObjectURef="m-1"/></MediaSource></AudioMediaSource>
 <Media ObjectUID="m-1"><FilePath>D:\Footage\shot1.mp4</FilePath><ActualMediaFilePath>D:\Footage\shot1.mp4</ActualMediaFilePath></Media>
 <VideoComponentChain ObjectID="50"><ComponentChain Version="1"><Components Version="1"><Component Index="0" ObjectRef="60"/><Component Index="1" ObjectRef="61"/></Components></ComponentChain></VideoComponentChain>
 <VideoFilterComponent ObjectID="60"><Component Version="1"><DisplayName>Gaussian Blur</DisplayName><MatchName>AE.ADBE Gaussian Blur 2</MatchName></Component></VideoFilterComponent>
 <VideoFilterComponent ObjectID="61"><Component Version="1"><DisplayName>Opacity</DisplayName><MatchName>AE.ADBE Opacity</MatchName></Component></VideoFilterComponent>
</PremiereData>)";
    const auto path = (dir() / "synthetic.prproj").string();
    gzFile gz = gzopen(path.c_str(), "wb");
    gzwrite(gz, x, unsigned(std::strlen(x)));
    gzclose(gz);
    ic::ImportReport rep;
    auto r = ic::importFile(path, &rep);
    ICHECK(r.ok());
    if (!r) { std::printf("  %s\n", r.error().message.c_str()); return; }
    const Sequence& s = *r.value()->sequences[0];
    ICHECK(s.name == "Premiere Seq" && s.width == 1280 && s.height == 720 && s.frameRate.fps == Rational(25));
    ICHECK(s.videoTracks.size() == 1 && s.videoTracks[0]->clips.size() == 1);
    const Clip& c = *s.videoTracks[0]->clips[0];
    ICHECK(c.mediaPath == "D:\\Footage\\shot1.mp4" && c.duration == Rational(3) && c.sourceIn == Rational(1));
    ICHECK(c.effects.size() == 1 && c.effects[0]->typeName() == "filter.blur");
    ICHECK(s.audioTracks.size() == 1 && s.audioTracks[0]->clips[0]->duration == Rational(2));
}

namespace {
TrackPtr ensureTrack(Sequence& seq, TrackType type) {
    auto& list = type == TrackType::Video ? seq.videoTracks : seq.audioTracks;
    if (list.empty()) {
        auto t = std::make_shared<Track>();
        t->type = type;
        t->name = type == TrackType::Video ? "V1" : "A1";
        list.push_back(t);
    }
    return list[0];
}
} // namespace

ITEST(premiere_project_round_trip_through_qcore) {
    // A sequence at 29.97 with an exact non-frame-aligned source in point, a marker, a video and an audio clip.
    Project project;
    auto seq = project.addSequence("ترويج", 1920, 1080, FrameRate{Rational(30000, 1001)});
    auto v = std::make_shared<Clip>();
    v->name = "Shot A";
    v->mediaPath = "D:/Footage/a.mov";
    v->start = Rational(1001, 30000) * 10;
    v->duration = Rational(1001, 30000) * 90;
    v->sourceIn = Rational(7, 2);
    ensureTrack(*seq, TrackType::Video)->clips.push_back(v);
    auto a = std::make_shared<Clip>(*v);
    a->id = generateId();
    a->useVideo = false;
    ensureTrack(*seq, TrackType::Audio)->clips.push_back(a);
    Marker mk;
    mk.time = Rational(2);
    mk.name = "Logo";
    mk.comment = "نهاية المقدمة";
    seq->markers.push_back(mk);
    const auto path = (dir() / "roundtrip.prproj").string();
    ICHECK(ic::exportSequence(project, *seq, path).ok());

    ic::ImportReport rep;
    auto r = ic::importFile(path, &rep);
    ICHECK(r.ok());
    if (!r) { std::printf("  %s\n", r.error().message.c_str()); return; }
    const Sequence& s = *r.value()->sequences[0];
    ICHECK(s.name == "ترويج" && s.frameRate.fps == Rational(30000, 1001));
    ICHECK(!s.videoTracks.empty() && s.videoTracks[0]->clips.size() == 1);
    if (s.videoTracks.empty() || s.videoTracks[0]->clips.empty()) return;
    const Clip& c = *s.videoTracks[0]->clips[0];
    // Exact: integer ticks carry 1001/30000 and 7/2 without rounding.
    ICHECK(c.start == v->start && c.duration == v->duration && c.sourceIn == v->sourceIn);
    ICHECK(c.mediaPath == "D:/Footage/a.mov");
    ICHECK(!s.audioTracks.empty() && !s.audioTracks[0]->clips.empty());
    // qcore's fresh .prproj writer does not write markers yet: export leaves them out, import reads them.
    ICHECK(s.markers.empty());
}

ITEST(premiere_project_damaged_container_is_refused) {
    Project project;
    auto seq = project.addSequence("S", 1280, 720, FrameRate{Rational(25)});
    auto c = std::make_shared<Clip>();
    c->mediaPath = "/m/x.mp4";
    c->duration = Rational(2);
    ensureTrack(*seq, TrackType::Video)->clips.push_back(c);
    const auto good = (dir() / "good.prproj").string();
    ICHECK(ic::exportSequence(project, *seq, good).ok());
    std::ifstream in(good, std::ios::binary);
    std::vector<char> bytes{std::istreambuf_iterator<char>(in), {}};
    ICHECK(bytes.size() > 40);
    if (bytes.size() <= 40) return;
    bytes[bytes.size() - 6] ^= 0x5A;  // inside the CRC-32 trailer
    const auto bad = (dir() / "bad-crc.prproj").string();
    std::ofstream(bad, std::ios::binary).write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    auto r = ic::importFile(bad);
    ICHECK(!r.ok());
    if (!r.ok()) ICHECK(r.error().message.find("Premiere project refused") != std::string::npos);
    // Not gzip at all.
    const auto plain = (dir() / "plain.prproj").string();
    std::ofstream(plain) << "<PremiereData Version=\"3\"></PremiereData>";
    ICHECK(!ic::importFile(plain).ok());
}
