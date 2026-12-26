#include "qd/project/Search.h"

#include <algorithm>
#include <cstdint>

#include "qd/graph/NodeGraph.h"
#include "qd/media/Media.h"

namespace qd {
namespace {

void put(std::string& out, char32_t c) {
    if (c < 0x80) out += char(c);
    else if (c < 0x800) out += char(0xC0 | c >> 6), out += char(0x80 | (c & 63));
    else if (c < 0x10000) out += char(0xE0 | c >> 12), out += char(0x80 | (c >> 6 & 63)), out += char(0x80 | (c & 63));
    else out += char(0xF0 | c >> 18), out += char(0x80 | (c >> 12 & 63)), out += char(0x80 | (c >> 6 & 63)), out += char(0x80 | (c & 63));
}

// Every string in a metadata object, as "key: value".
void gather(const Json& j, const std::string& key, std::vector<std::string>& out) {
    if (j.isString()) {
        if (!j.asString().empty()) out.push_back(key.empty() ? j.asString() : key + ": " + j.asString());
    } else if (j.isObject()) {
        for (const auto& [k, v] : j.asObject()) gather(v, k, out);
    } else if (j.isArray()) {
        for (const Json& v : j.asArray()) gather(v, key, out);
    }
}

}  // namespace

std::string plainWords(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    for (std::size_t i = 0; i < text.size();) {
        const auto b = static_cast<unsigned char>(text[i]);
        const std::size_t n = b < 0x80 ? 1 : b >> 5 == 6 ? 2 : b >> 4 == 14 ? 3 : b >> 3 == 30 ? 4 : 1;
        if (n == 1 || i + n > text.size()) {
            out += b >= 'A' && b <= 'Z' ? char(b + 32) : char(b);
            ++i;
            continue;
        }
        char32_t c = b & (0xFFu >> (n + 1));
        for (std::size_t k = 1; k < n; ++k) c = c << 6 | (static_cast<unsigned char>(text[i + k]) & 63u);
        i += n;
        if ((c >= 0x064B && c <= 0x0652) || c == 0x0670 || c == 0x0640) continue;  // vowel marks, and the line that stretches a word
        if (c == 0x0622 || c == 0x0623 || c == 0x0625 || c == 0x0671) c = 0x0627;
        else if (c == 0x0649) c = 0x064A;
        else if (c == 0x0629) c = 0x0647;
        else if ((c >= 0x00C0 && c <= 0x00DE && c != 0x00D7) || (c >= 0x0391 && c <= 0x03A9) || (c >= 0x0410 && c <= 0x042F)) c += 32;
        put(out, c);
    }
    return out;
}

const char* foundKindName(Found::Kind kind) {
    switch (kind) {
    case Found::Kind::Text: return "text";
    case Found::Kind::Marker: return "marker";
    case Found::Kind::File: return "file";
    case Found::Kind::Clip: return "clip";
    }
    return "file";
}

std::vector<Found> searchProject(Project& project, std::string_view words, std::size_t most) {
    std::vector<std::string> wanted;
    for (std::string all = plainWords(words); !all.empty();) {
        const std::size_t from = all.find_first_not_of(" \t\n");
        if (from == std::string::npos) break;
        const std::size_t to = std::min(all.find_first_of(" \t\n", from), all.size());
        wanted.push_back(all.substr(from, to - from));
        all.erase(0, to);
    }
    std::vector<Found> out;
    if (wanted.empty()) return out;
    const auto has = [&](const std::string& text) {
        const std::string plain = plainWords(text);
        return std::ranges::all_of(wanted, [&](const std::string& w) { return plain.find(w) != std::string::npos; });
    };
    const auto marked = [&](const std::vector<Marker>& markers, const Sequence& seq, const Clip* clip) {
        for (const Marker& m : markers) {
            if (!has(m.name + "\n" + m.comment)) continue;
            // A clip's markers stand in its source: shown where the clip shows that moment, when it does.
            const double at = clip ? clip->start.toDouble() + (m.time - clip->sourceIn).toDouble() / std::max(1e-6, clip->speed.toDouble()) : m.time.toDouble();
            if (clip && (at < clip->start.toDouble() - 1e-6 || at > clip->end().toDouble() + 1e-6)) continue;
            out.push_back({Found::Kind::Marker, 0, seq.id, clip ? clip->id : 0, at, m.name.empty() ? m.comment : m.name, m.name.empty() ? "" : m.comment, seq.name});
        }
    };
    for (const SequencePtr& s : project.sequences) {
        marked(s->markers, *s, nullptr);
        for (const auto* tracks : {&s->videoTracks, &s->audioTracks})
            for (const TrackPtr& track : *tracks)
                for (const ClipPtr& c : track->clips) {
                    bool said = false;
                    if (c->generator)
                        for (const auto& [id, node] : c->generator->nodes())
                            if (node->findParam("text") && has(node->getString("text"))) {
                                out.push_back({Found::Kind::Text, 0, s->id, c->id, c->start.toDouble(), node->getString("text"), "", s->name});
                                said = true;
                            }
                    if (tracks == &s->videoTracks || c->linkGroup == 0) {  // the sound of a picture is told of once
                        marked(c->markers, *s, c.get());
                        if (!said && has(c->name)) out.push_back({Found::Kind::Clip, 0, s->id, c->id, c->start.toDouble(), c->name, "", s->name});
                    }
                }
    }
    for (const MediaItem& item : project.panel.items) {
        std::vector<std::string> known;
        if (const auto info = project.media.isOffline(item.path) ? Result<MediaInfo>(makeError("offline")) : project.media.probe(item.path))
            if (const auto meta = Json::parse(info.value().metadataJson); !info.value().metadataJson.empty() && meta) gather(meta.value(), "", known);
        std::string all = item.name + "\n" + item.path;
        for (const std::string& k : known) all += "\n" + k;
        if (!has(all)) continue;
        std::string where;
        if (!has(item.name)) {
            const auto one = std::ranges::find_if(known, has);
            where = one != known.end() ? *one : has(item.path) ? item.path : "";
        }
        out.push_back({Found::Kind::File, item.id, 0, 0, 0, item.name, where, ""});
    }
    std::ranges::stable_sort(out, {}, [](const Found& f) { return std::pair(int(f.kind), f.sequence ? f.time : 0.0); });
    if (out.size() > most) out.resize(most);
    return out;
}

}  // namespace qd
