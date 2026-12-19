// Interchange tests: XML parser, FCP7 XML (Premiere), FCPXML, EDL, OTIO, .prproj.
#include <algorithm>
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
#include "qd/media/Media.h"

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
    Marker mk;
    mk.time = Rational(3);
    mk.duration = Rational(2, 5);  // 10 frames at 25 fps
    mk.name = "Cut \"here\" <now>";
    mk.comment = "بداية المشهد & كده";
    p->sequences[0]->markers.push_back(mk);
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
        // Sequence markers travel in FCP7 XML and OTIO; FCPXML keeps markers on clips and EDL has none.
        if (f == ic::Format::FCP7Xml || f == ic::Format::OTIO) {
            const bool same = s.markers.size() == 1 && s.markers[0].name == mk.name &&
                              s.markers[0].comment == mk.comment && s.markers[0].time == mk.time &&
                              s.markers[0].duration == mk.duration;
            ICHECK(same);
            if (!same && !s.markers.empty())
                std::printf("  %s marker: '%s' '%s' %s +%s\n", ext, s.markers[0].name.c_str(), s.markers[0].comment.c_str(),
                            std::to_string(s.markers[0].time.toDouble()).c_str(), std::to_string(s.markers[0].duration.toDouble()).c_str());
        } else {
            ICHECK(s.markers.empty());
        }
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
    // A drive-letter path comes back in the backslash form Premiere writes (the same file on Windows).
    ICHECK(c.mediaPath == "D:\\Footage\\a.mov");
    ICHECK(!s.audioTracks.empty() && !s.audioTracks[0]->clips.empty());
    // The marker comes back the way Premiere keeps it (a Marker object with its DVAMarker JSON).
    ICHECK(s.markers.size() == 1);
    if (s.markers.size() == 1)
        ICHECK(s.markers[0].name == "Logo" && s.markers[0].comment == "نهاية المقدمة" && s.markers[0].time == Rational(2));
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

// ============================================================================================
// What Premiere 2025 writes and reads (fixtures made by Premiere itself, tests/media/premiere)
// ============================================================================================
namespace {

std::string premiereFixture(const char* name) { return std::string(QD_SOURCE_DIR "/tests/media/premiere/") + name; }

// A real file on disk: 64x36 at 25 fps, one second, with `channels` audio channels.
std::string avFile(const std::string& name, int channels) {
    const auto p = dir() / name;
    if (fs::exists(p)) return p.string();
    EncodeSettings es;
    es.width = 64;
    es.height = 36;
    es.frameRate = FrameRate{Rational(25)};
    es.videoCodec = "mpeg4";
    es.hardware = HardwareMode::Off;
    es.withAudio = true;
    es.audioFormat = AudioFormat{48000, channels};
    auto wr = createMediaWriter(p.string(), es);
    if (!wr) return {};
    for (int i = 0; i < 25; ++i) {
        if (!wr.value()->writeVideo(ops::solid(64, 36, Color(0.2f, 0.4f, float(i) / 25.0f, 1)))) return {};
        if (!wr.value()->writeAudio(AudioBuffer(1920, channels))) return {};
    }
    if (!wr.value()->finish()) return {};
    return p.string();
}

// One shot as an editor places it: its picture on V1 and its sound on A1, linked.
std::shared_ptr<Project> linkedShot(const std::string& path) {
    auto p = std::make_shared<Project>();
    auto seq = p->addSequence("Linked", 64, 36, FrameRate{Rational(25)});
    auto v = media(path, Rational(0), Rational(1), Rational(0));
    v->useAudio = false;
    v->linkGroup = generateId();
    auto a = std::make_shared<Clip>(*v);
    a->id = generateId();
    a->useVideo = false;
    a->useAudio = true;
    ensureTrack(*seq, TrackType::Video)->clips.push_back(v);
    ensureTrack(*seq, TrackType::Audio)->clips.push_back(a);
    return p;
}

std::vector<const xml::Element*> xmemlAudioTracks(const xml::Element& root) {
    const xml::Element* audio = root.path("sequence/media/audio");
    return audio ? audio->childrenNamed("track") : std::vector<const xml::Element*>{};
}

std::string gunzipFile(const std::string& path) {
    std::string out;
    gzFile gz = gzopen(path.c_str(), "rb");
    if (!gz) return out;
    char buf[65536];
    for (int n; (n = gzread(gz, buf, sizeof buf)) > 0;) out.append(buf, static_cast<size_t>(n));
    gzclose(gz);
    return out;
}

size_t countOf(const std::string& hay, const std::string& needle) {
    size_t n = 0;
    for (size_t at = hay.find(needle); at != std::string::npos; at = hay.find(needle, at + needle.size())) ++n;
    return n;
}

} // namespace

ITEST(premiere_stereo_xml_reads_as_one_linked_audio_clip) {
    // Premiere writes a stereo clip's sound as two exploded tracks (L, R) holding the same clip; that is one clip.
    ic::ImportReport rep;
    auto r = ic::importFile(premiereFixture("premiere-2025-stereo.xml"), &rep);
    ICHECK(r.ok());
    if (!r) { std::printf("  %s\n", r.error().message.c_str()); return; }
    const Sequence& s = *r.value()->sequences[0];
    size_t video = 0, audio = 0;
    for (const auto& t : s.videoTracks) video += t->clips.size();
    for (const auto& t : s.audioTracks) audio += t->clips.size();
    ICHECK(video == 1 && audio == 1);
    if (video != 1 || audio != 1) return;
    const Clip* v = nullptr;
    const Clip* a = nullptr;
    for (const auto& t : s.videoTracks) if (!t->clips.empty()) v = t->clips[0].get();
    for (const auto& t : s.audioTracks) if (!t->clips.empty()) a = t->clips[0].get();
    ICHECK(v && a && v->linkGroup != 0 && v->linkGroup == a->linkGroup);
}

ITEST(premiere_project_fixture_reads_without_nameless_effects) {
    ic::ImportReport rep;
    auto r = ic::importFile(premiereFixture("premiere-2025-from-xml.prproj"), &rep);
    ICHECK(r.ok());
    if (!r) { std::printf("  %s\n", r.error().message.c_str()); return; }
    const Sequence& s = *r.value()->sequences[0];
    size_t clips = 0;
    for (const auto* tracks : {&s.videoTracks, &s.audioTracks})
        for (const auto& t : *tracks) clips += t->clips.size();
    ICHECK(clips == 4);
    // One check whatever the number of warnings, so the count is the same on every machine.
    bool nameless = false;
    for (const auto& w : rep.warnings)
        if (w.find("''") != std::string::npos) { nameless = true; std::printf("  warning: %s\n", w.c_str()); }
    ICHECK(!nameless);
}

ITEST(fcp7_export_writes_stereo_as_premiere_track_pair_with_links) {
    const std::string path = avFile("qd_ix_stereo.mp4", 2);
    ICHECK(!path.empty());
    if (path.empty()) return;
    auto p = linkedShot(path);
    const Sequence& seq = *p->sequences[0];
    const std::string text = ic::exportFcp7Xml(seq);
    auto doc = xml::parse(text);
    ICHECK(doc.ok());
    if (!doc) return;
    const auto tracks = xmemlAudioTracks(*doc.value().root);
    ICHECK(tracks.size() == 2);
    if (tracks.size() != 2) return;
    for (size_t i = 0; i < 2; ++i) {
        ICHECK(tracks[i]->attrOr("premiereTrackType") == "Stereo");
        ICHECK(tracks[i]->attrOr("currentExplodedTrackIndex") == std::to_string(i));
        ICHECK(tracks[i]->attrOr("totalExplodedTrackCount") == "2");
        const xml::Element* ci = tracks[i]->child("clipitem");
        ICHECK(ci != nullptr);
        if (!ci) continue;
        ICHECK(ci->path("sourcetrack/trackindex") && ci->path("sourcetrack/trackindex")->text == std::to_string(i + 1));
        ICHECK(ci->childrenNamed("link").size() == 3);  // the video item and both halves of the sound
    }
    const xml::Element* vci = doc.value().root->path("sequence/media/video/track/clipitem");
    ICHECK(vci && vci->childrenNamed("link").size() == 3);
    const xml::Element* ch = doc.value().root->path("sequence/media/video/track/clipitem/file/media/audio/channelcount");
    ICHECK(ch && ch->text == "2");

    // Read back: one audio clip, linked to the picture.
    ic::ImportReport rep;
    auto r = ic::importFcp7Xml(text, dir().string(), rep);
    ICHECK(r.ok());
    if (!r) return;
    const Sequence& s = *r.value()->sequences[0];
    size_t audio = 0;
    for (const auto& t : s.audioTracks) audio += t->clips.size();
    ICHECK(audio == 1);
    ICHECK(!s.videoTracks.empty() && s.videoTracks[0]->clips.size() == 1);
    if (audio != 1 || s.videoTracks.empty() || s.videoTracks[0]->clips.empty()) return;
    const Clip* a = nullptr;
    for (const auto& t : s.audioTracks) if (!t->clips.empty()) a = t->clips[0].get();
    const Clip& v = *s.videoTracks[0]->clips[0];
    ICHECK(a && v.linkGroup != 0 && a->linkGroup == v.linkGroup);
    ICHECK(std::ranges::none_of(rep.warnings, [](const std::string& w) { return w.find("source channel") != std::string::npos; }));
}

ITEST(fcp7_export_writes_a_mono_file_as_one_track_of_mono_clips) {
    const std::string path = avFile("qd_ix_mono.mp4", 1);
    ICHECK(!path.empty());
    if (path.empty()) return;
    auto p = linkedShot(path);
    auto doc = xml::parse(ic::exportFcp7Xml(*p->sequences[0]));
    ICHECK(doc.ok());
    if (!doc) return;
    const auto tracks = xmemlAudioTracks(*doc.value().root);
    ICHECK(tracks.size() == 1);
    if (tracks.size() != 1) return;
    // Premiere's own form (its export of a mono file on a sequence track): a stereo track of one exploded track,
    // holding a mono clip. A track marked "Mono" is dropped by Premiere 2025 on import.
    ICHECK(tracks[0]->attrOr("premiereTrackType") == "Stereo");
    ICHECK(tracks[0]->attrOr("totalExplodedTrackCount") == "1" && tracks[0]->attrOr("currentExplodedTrackIndex") == "0");
    ICHECK(tracks[0]->child("clipitem") && tracks[0]->child("clipitem")->attrOr("premiereChannelType") == "mono");
    const xml::Element* ch = doc.value().root->path("sequence/media/video/track/clipitem/file/media/audio/channelcount");
    ICHECK(ch && ch->text == "1");
}

ITEST(prproj_export_carries_real_stream_size_and_one_link) {
    const std::string media = avFile("qd_ix_stereo.mp4", 2);
    ICHECK(!media.empty());
    if (media.empty()) return;
    auto p = linkedShot(media);
    // A 1920x1080 sequence over a 64x36 file: the stream must carry the file's own size.
    p->sequences[0]->width = 1920;
    p->sequences[0]->height = 1080;
    const auto path = (dir() / "linked.prproj").string();
    ICHECK(ic::exportSequence(*p, *p->sequences[0], path).ok());
    const std::string x = gunzipFile(path);
    ICHECK(!x.empty());
    ICHECK(countOf(x, "<VideoStream ObjectID=") == 1);
    ICHECK(countOf(x, "<AudioStream ObjectID=") == 1);
    ICHECK(x.find("<FrameRect>0,0,64,36</FrameRect>\n\t</VideoStream>") != std::string::npos);
    ICHECK(countOf(x, "<Link ObjectID=") == 1);
    // Both channels of the stereo sound are mapped, in the master clip and in the clip on A1 (Premiere shows a
    // placeholder panner without them).
    ICHECK(countOf(x, "<SecondaryContent ObjectID=") == 4);
    // And it reads back as the same shot.
    auto r = ic::importFile(path);
    ICHECK(r.ok());
    if (!r) return;
    const Sequence& s = *r.value()->sequences[0];
    ICHECK(!s.videoTracks.empty() && s.videoTracks[0]->clips.size() == 1);
    ICHECK(!s.audioTracks.empty() && s.audioTracks[0]->clips.size() == 1);
    // ... still linked.
    ICHECK(!s.videoTracks.empty() && !s.videoTracks[0]->clips.empty() && !s.audioTracks.empty() &&
           !s.audioTracks[0]->clips.empty() && s.videoTracks[0]->clips[0]->linkGroup != 0 &&
           s.videoTracks[0]->clips[0]->linkGroup == s.audioTracks[0]->clips[0]->linkGroup);
}

ITEST(premiere_marker_reads_from_premiere_project) {
    // Premiere's own sequence marker: "Logo" at frame 10, 5 frames long, comment "end of intro" (25 fps).
    ic::ImportReport rep;
    auto r = ic::importFile(premiereFixture("premiere-2025-marker.prproj"), &rep);
    ICHECK(r.ok());
    if (!r) { std::printf("  %s\n", r.error().message.c_str()); return; }
    const Sequence& s = *r.value()->sequences[0];
    ICHECK(s.markers.size() == 1);
    if (s.markers.size() != 1) return;
    const Marker& m = s.markers[0];
    ICHECK(m.name == "Logo" && m.comment == "end of intro");
    ICHECK(m.time == Rational(10, 25) && m.duration == Rational(5, 25));
}

ITEST(premiere_link_reads_from_premiere_project) {
    // Premiere's own stereo project: the clip's video on V1 and its sound on A1, linked.
    ic::ImportReport rep;
    auto r = ic::importFile(premiereFixture("premiere-2025-stereo.prproj"), &rep);
    ICHECK(r.ok());
    if (!r) { std::printf("  %s\n", r.error().message.c_str()); return; }
    const Sequence* linked = nullptr;
    for (const auto& seq : r.value()->sequences)
        for (const auto& t : seq->videoTracks)
            for (const auto& c : t->clips)
                if (c->linkGroup != 0) linked = seq.get();
    ICHECK(linked != nullptr);
    if (!linked) return;
    const Clip* v = linked->videoTracks.empty() || linked->videoTracks[0]->clips.empty() ? nullptr : linked->videoTracks[0]->clips[0].get();
    const Clip* a = linked->audioTracks.empty() || linked->audioTracks[0]->clips.empty() ? nullptr : linked->audioTracks[0]->clips[0].get();
    ICHECK(v && a && v->linkGroup != 0 && v->linkGroup == a->linkGroup);
    // The engine carries the link, so the report does not call Link "not carried over".
    ICHECK(std::ranges::none_of(rep.warnings, [](const std::string& w) { return w.find("PremiereData/Link ") != std::string::npos; }));
}

ITEST(premiere_transitions_and_blur_read_from_premiere_project) {
    // Premiere's own project: Cross Dissolve at A's head, centred on the A/B cut and at B's tail; Gaussian Blur on
    // A (Blurriness 0) and B (12).
    ic::ImportReport rep;
    auto r = ic::importFile(premiereFixture("premiere-2025-transitions.prproj"), &rep);
    ICHECK(r.ok());
    if (!r) { std::printf("  %s\n", r.error().message.c_str()); return; }
    const Sequence& s = *r.value()->sequences[0];
    const Clip* a = clipAt(s, TrackType::Video, 0, Rational(1, 2));
    const Clip* b = clipAt(s, TrackType::Video, 0, Rational(2));
    ICHECK(a && b);
    if (!a || !b) return;
    // Ours start at the cut: the head one stays 0.4 s; the centred one (0.4 s to 1.6 s) keeps its 1.2 s from the cut.
    ICHECK(a->transitionIn && a->transitionIn->type == "transition.dissolve" && a->transitionIn->duration == Rational(2, 5));
    ICHECK(b->transitionIn && b->transitionIn->type == "transition.dissolve" && b->transitionIn->duration == Rational(6, 5));
    ICHECK(rep.transitions == 2);
    ICHECK(std::ranges::any_of(rep.warnings, [](const std::string& w) { return w.find("fade out") != std::string::npos; }));
    ICHECK(a->effects.size() == 1 && b->effects.size() == 1);
    if (a->effects.size() == 1 && b->effects.size() == 1) {
        ICHECK(a->effects[0]->typeName() == "filter.blur" && a->effects[0]->getFloat("radius", Rational(0)) == 0.0f);
        ICHECK(b->effects[0]->typeName() == "filter.blur" && b->effects[0]->getFloat("radius", Rational(0)) == 12.0f);
    }
}

ITEST(prproj_export_carries_cross_dissolve_and_blur) {
    auto p = std::make_shared<Project>();
    auto seq = p->addSequence("Fx", 1920, 1080, FrameRate{Rational(25)});
    auto a = media("C:/Footage/a.mp4", Rational(0), Rational(2), Rational(0));
    auto b = media("C:/Footage/b.mp4", Rational(2), Rational(2), Rational(0));
    b->transitionIn = Transition{"transition.dissolve", Rational(1, 2)};
    auto blur = NodeRegistry::instance().create("filter.blur");
    blur->setFloat("radius", 7);
    b->effects.push_back(blur);
    auto wipe = media("C:/Footage/c.mp4", Rational(4), Rational(1), Rational(0));
    wipe->transitionIn = Transition{"transition.barn_doors", Rational(1, 2)};  // no Premiere form known: left out
    ensureTrack(*seq, TrackType::Video)->clips = {a, b, wipe};
    const auto path = (dir() / "fx.prproj").string();
    ICHECK(ic::exportSequence(*p, *seq, path).ok());
    const std::string x = gunzipFile(path);
    ICHECK(countOf(x, "<VideoTransitionTrackItem ObjectID=") == 1);
    ICHECK(countOf(x, "<CurrentValue>7</CurrentValue>") == 1);
    ICHECK(countOf(x, "<FilePath>C:\\Footage\\b.mp4</FilePath>") == 1);
    auto r = ic::importFile(path);
    ICHECK(r.ok());
    if (!r) return;
    const Sequence& s = *r.value()->sequences[0];
    const Clip* bb = clipAt(s, TrackType::Video, 0, Rational(3));
    ICHECK(bb && bb->transitionIn && bb->transitionIn->duration == Rational(1, 2) && bb->effects.size() == 1 &&
           bb->effects[0]->getFloat("radius", Rational(0)) == 7.0f);
}

ITEST(prproj_export_refuses_to_flatten_a_keyframed_effect) {
    auto p = std::make_shared<Project>();
    auto seq = p->addSequence("Anim", 1920, 1080, FrameRate{Rational(25)});
    auto a = media("C:/Footage/a.mp4", Rational(0), Rational(2), Rational(0));
    auto blur = NodeRegistry::instance().create("filter.blur");
    blur->param("radius").f.setKeyframe(Rational(0), 0.0f);
    blur->param("radius").f.setKeyframe(Rational(1), 20.0f);
    a->effects.push_back(blur);
    ensureTrack(*seq, TrackType::Video)->clips = {a};
    const auto path = (dir() / "anim.prproj").string();
    std::remove(path.c_str());

    auto refused = ic::exportSequence(*p, *seq, path);
    ICHECK(!refused.ok());
    if (!refused.ok()) {
        ICHECK(refused.error().message.find("keyframed effect parameter") != std::string::npos);
        ICHECK(refused.error().message.find("Blurriness") != std::string::npos);
    }
    ICHECK(!fs::exists(path));  // a refused export writes nothing

    // A caller that accepts the loss gets the file, and is told what it lost.
    ic::PrprojExportOptions opts;
    opts.allowLossy = true;
    std::vector<std::string> losses;
    opts.losses = &losses;
    ICHECK(ic::exportSequence(*p, *seq, path, ic::Format::Auto, opts).ok());
    ICHECK(fs::exists(path));
    bool named = false;
    for (const std::string& l : losses) named = named || l.find("keyframed effect parameter") != std::string::npos;
    ICHECK(named);
}

ITEST(prproj_export_refuses_speed_title_and_mix) {
    auto refusedFor = [&](auto&& setup, const char* expected) {
        auto p = std::make_shared<Project>();
        auto seq = p->addSequence("S", 1920, 1080, FrameRate{Rational(25)});
        auto a = media("C:/Footage/a.mp4", Rational(0), Rational(2), Rational(0));
        ensureTrack(*seq, TrackType::Video)->clips = {a};
        setup(*seq);
        const auto path = (dir() / "refused.prproj").string();
        std::remove(path.c_str());
        auto r = ic::exportSequence(*p, *seq, path);
        ICHECK(!r.ok());
        if (!r.ok()) ICHECK(r.error().message.find(expected) != std::string::npos);
        ICHECK(!fs::exists(path));
    };

    refusedFor([](Sequence& s) { s.videoTracks[0]->clips[0]->speed = Rational(2); }, "speed change");
    refusedFor([](Sequence& s) { s.videoTracks[0]->clips[0]->reverse = true; }, "speed change");
    refusedFor(
        [](Sequence& s) {
            auto title = std::make_shared<Clip>();
            title->kind = Clip::Kind::Generator;
            title->name = "Title";
            title->duration = Rational(1);
            s.videoTracks[0]->clips.push_back(title);
        },
        "generator/title clip");
    refusedFor(
        [](Sequence& s) {
            auto sound = std::make_shared<Clip>(*s.videoTracks[0]->clips[0]);
            sound->id = generateId();
            sound->useVideo = false;
            sound->useAudio = true;
            sound->volumeDb.set(-6.0f);
            auto t = std::make_shared<Track>();
            t->type = TrackType::Audio;
            t->clips.push_back(sound);
            s.audioTracks.push_back(t);
        },
        "clip level");
    refusedFor(
        [](Sequence& s) {
            auto t = std::make_shared<Track>();
            t->type = TrackType::Audio;
            t->volumeDb = -3.0f;
            s.audioTracks.push_back(t);
        },
        "track level");
}

// The gate refuses content, not projects: a plain edit still exports, and says nothing was lost.
ITEST(prproj_export_still_writes_a_plain_edit) {
    auto p = std::make_shared<Project>();
    auto seq = p->addSequence("Plain", 1920, 1080, FrameRate{Rational(25)});
    auto a = media("C:/Footage/a.mp4", Rational(0), Rational(2), Rational(0));
    ensureTrack(*seq, TrackType::Video)->clips = {a};
    const auto path = (dir() / "plain-ok.prproj").string();
    ic::PrprojExportOptions opts;
    std::vector<std::string> losses;
    opts.losses = &losses;
    ICHECK(ic::exportSequence(*p, *seq, path, ic::Format::Auto, opts).ok());
    ICHECK(fs::exists(path));
}

// A clip's motion and opacity are Premiere's intrinsic Motion (component 1) and Opacity (component 2) components, not
// effects. The writer puts them in the shape Premiere 2025 writes (measured on a project it saved: position and anchor
// as fractions of the frame with 0.5 at the centre, scale and opacity as percentages), and the reader takes them back
// out of a project. This is the round trip through the public entry points: export a sequence, read the file back.
ITEST(prproj_export_carries_motion_and_opacity) {
    auto p = std::make_shared<Project>();
    auto seq = p->addSequence("Motion", 1920, 1080, FrameRate{Rational(25)});
    auto a = media("C:/Footage/a.mp4", Rational(0), Rational(2), Rational(0));
    a->motion.position.set({-324.0f, 0.0f});  // 324 px left of centre = 0.33125 of the frame
    a->motion.scale.set({0.67f, 0.67f});
    a->motion.rotation.set(12.5f);
    a->motion.anchor.set({100.0f, -50.0f});
    a->motion.opacity.set(0.5f);
    ensureTrack(*seq, TrackType::Video)->clips = {a};
    const auto path = (dir() / "motion.prproj").string();
    std::remove(path.c_str());
    ic::PrprojExportOptions opts;
    std::vector<std::string> losses;
    opts.losses = &losses;
    ICHECK(ic::exportSequence(*p, *seq, path, ic::Format::Auto, opts).ok());
    // Motion and opacity are written now, so nothing about them is reported as lost.
    for (const std::string& line : losses) ICHECK(line.find("motion") == std::string::npos);

    ic::ImportReport rep;
    auto r = ic::importFile(path, &rep);
    ICHECK(r.ok());
    if (!r || r.value()->sequences.empty() || r.value()->sequences[0]->videoTracks.empty() ||
        r.value()->sequences[0]->videoTracks[0]->clips.empty())
        return;
    const Clip& back = *r.value()->sequences[0]->videoTracks[0]->clips[0];
    // Printed so a mismatch says what came back, not only which line failed.
    std::printf("  motion back: pos %.4f,%.4f scale %.4f,%.4f rot %.4f anchor %.4f,%.4f opacity %.4f\n",
                double(back.motion.position.staticValue().x), double(back.motion.position.staticValue().y),
                double(back.motion.scale.staticValue().x), double(back.motion.scale.staticValue().y),
                double(back.motion.rotation.staticValue()), double(back.motion.anchor.staticValue().x),
                double(back.motion.anchor.staticValue().y), double(back.motion.opacity.staticValue()));
    auto near = [](float got, float want) { return std::abs(got - want) < 0.01f; };
    ICHECK(near(back.motion.position.staticValue().x, -324.0f));
    ICHECK(near(back.motion.position.staticValue().y, 0.0f));
    ICHECK(near(back.motion.scale.staticValue().x, 0.67f));
    ICHECK(near(back.motion.scale.staticValue().y, 0.67f));
    ICHECK(near(back.motion.rotation.staticValue(), 12.5f));
    ICHECK(near(back.motion.anchor.staticValue().x, 100.0f));
    ICHECK(near(back.motion.anchor.staticValue().y, -50.0f));
    ICHECK(near(back.motion.opacity.staticValue(), 0.5f));
}

// A clip at Premiere's defaults carries the two markers instead of the components, and they name the right component
// ids (Motion 1, Opacity 2). Getting those the wrong way round is what this writer did before.
ITEST(prproj_export_marks_default_motion_and_opacity) {
    auto p = std::make_shared<Project>();
    auto seq = p->addSequence("Default", 1920, 1080, FrameRate{Rational(25)});
    auto a = media("C:/Footage/a.mp4", Rational(0), Rational(2), Rational(0));
    ensureTrack(*seq, TrackType::Video)->clips = {a};
    const auto path = (dir() / "default-motion.prproj").string();
    std::remove(path.c_str());
    ICHECK(ic::exportSequence(*p, *seq, path).ok());
    // The file is gzip-compressed XML; read it back the way the importer does and look at the chain.
    std::ifstream in(path, std::ios::binary);
    std::vector<unsigned char> bytes{std::istreambuf_iterator<char>(in), {}};
    std::string xml;
    if (!bytes.empty()) {
        z_stream zs{};
        if (inflateInit2(&zs, 16 + MAX_WBITS) == Z_OK) {
            zs.next_in = bytes.data();
            zs.avail_in = static_cast<uInt>(bytes.size());
            char buf[8192];
            int rc = Z_OK;
            while (rc == Z_OK) {
                zs.next_out = reinterpret_cast<Bytef*>(buf);
                zs.avail_out = sizeof buf;
                rc = inflate(&zs, Z_NO_FLUSH);
                xml.append(buf, sizeof buf - zs.avail_out);
            }
            inflateEnd(&zs);
        }
    }
    ICHECK(!xml.empty());
    ICHECK(xml.find("<DefaultMotion>true</DefaultMotion>") != std::string::npos);
    ICHECK(xml.find("<DefaultOpacity>true</DefaultOpacity>") != std::string::npos);
    ICHECK(xml.find("<DefaultMotionComponentID>1</DefaultMotionComponentID>") != std::string::npos);
    ICHECK(xml.find("<DefaultOpacityComponentID>2</DefaultOpacityComponentID>") != std::string::npos);
    ICHECK(xml.find("AE.ADBE Motion") == std::string::npos);  // no Motion component for a clip at its defaults
}

// Keyframed motion cannot be written as keyframes yet: the first value is written and the loss is reported, so the
// export still goes ahead (a notice, not a refusal) and the caller can say what happened.
ITEST(prproj_export_reports_keyframed_motion) {
    auto p = std::make_shared<Project>();
    auto seq = p->addSequence("Animated", 1920, 1080, FrameRate{Rational(25)});
    auto a = media("C:/Footage/a.mp4", Rational(0), Rational(2), Rational(0));
    a->motion.position.setKeyframe(Rational(0), {-100.0f, 0.0f});
    a->motion.position.setKeyframe(Rational(1), {100.0f, 0.0f});
    ensureTrack(*seq, TrackType::Video)->clips = {a};
    const auto path = (dir() / "animated-motion.prproj").string();
    std::remove(path.c_str());
    ic::PrprojExportOptions opts;
    std::vector<std::string> losses;
    opts.losses = &losses;
    ICHECK(ic::exportSequence(*p, *seq, path, ic::Format::Auto, opts).ok());
    bool reported = false;
    for (const std::string& line : losses) reported = reported || line.find("keyframed motion") != std::string::npos;
    ICHECK(reported);
    // The first value is what the file holds.
    ic::ImportReport rep;
    auto r = ic::importFile(path, &rep);
    ICHECK(r.ok());
    if (r && !r.value()->sequences.empty() && !r.value()->sequences[0]->videoTracks.empty() &&
        !r.value()->sequences[0]->videoTracks[0]->clips.empty())
        ICHECK(std::abs(r.value()->sequences[0]->videoTracks[0]->clips[0]->motion.position.staticValue().x + 100.0f) < 0.01f);
}

ITEST(windows_media_paths_stay_absolute_on_export) {
    // A drive-letter path is absolute on every system: no working directory may be put in front of it.
    auto p = std::make_shared<Project>();
    auto seq = p->addSequence("Paths", 1920, 1080, FrameRate{Rational(25)});
    auto c = media("C:/Footage/clip one.mp4", Rational(0), Rational(1), Rational(0));
    c->useAudio = false;
    ensureTrack(*seq, TrackType::Video)->clips = {c};
    const std::string xml = ic::exportFcp7Xml(*seq);
    ICHECK(xml.find("file://localhost/C:/Footage/clip%20one.mp4") != std::string::npos);
    const std::string otio = ic::exportOtio(*seq);
    ICHECK(otio.find("file:///C:/Footage/clip%20one.mp4") != std::string::npos);
}

ITEST(premiere_xml_with_mono_track_and_still_reads_whole) {
    // Premiere's own XML export: stereo shot (linked V1/A1), a still on V1, a mono WAV on A2 (a stereo track with
    // one exploded track), a marker at frame 10.
    ic::ImportReport rep;
    auto r = ic::importFile(premiereFixture("premiere-2025-cases.xml"), &rep);
    ICHECK(r.ok());
    if (!r) { std::printf("  %s\n", r.error().message.c_str()); return; }
    const Sequence& s = *r.value()->sequences[0];
    ICHECK(s.videoTracks.size() >= 1 && s.videoTracks[0]->clips.size() == 2);
    size_t audio = 0;
    for (const auto& t : s.audioTracks) audio += t->clips.size();
    ICHECK(audio == 2);  // the shot's sound once, the WAV once
    const Clip* wav = nullptr;
    for (const auto& t : s.audioTracks)
        for (const auto& c : t->clips)
            if (c->name == "voice_mono.wav") wav = c.get();
    ICHECK(wav && wav->duration == Rational(2));
    ICHECK(s.markers.size() == 1 && s.markers[0].time == Rational(10, 25));
}
