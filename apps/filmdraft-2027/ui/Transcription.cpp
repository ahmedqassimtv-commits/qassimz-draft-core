// FilmDraft Pro 2027 - speech into text: captions made from the sound of the sequence, or a file of them (.srt) from a
// sequence or one item of the Project panel, and captions brought in from such a file. The listening is done on this
// computer by a model that is fetched once, only after a yes.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <thread>

#include "Editor.h"
#include "Style.h"

namespace fd {
using qd::Json;
namespace {
const std::vector<FileType> kSubRip{{"SubRip captions", "*.srt"}};
constexpr const char* kLanguages[] = {"Automatic", "Arabic", "English"};
constexpr const char* kCodes[] = {"auto", "ar", "en"};

std::filesystem::path pathOf(const std::string& s) { return std::filesystem::path(std::u8string(s.begin(), s.end())); }

struct Model {
    std::string id, name;
    double megabytes = 0;
    bool ready = false;
};
std::vector<Model> models() {
    // What a person chooses between: speed or care. The catalogue holds more sizes than anyone needs to compare.
    static const std::pair<const char*, const char*> kOffered[] = {{"base-q5_1", "Fast"}, {"small-q5_1", "Balanced"}, {"large-v3-turbo-q5_0", "Accurate"}};
    std::vector<Model> out;
    const auto all = Json::parse(qd_transcribe_models_json());
    if (!all || !all.value().at("models").isArray()) return out;
    for (const auto& [id, name] : kOffered)
        for (const Json& m : all.value().at("models").asArray())
            if (m.at("id").asString() == id) out.push_back({id, name, double(m.at("sizeBytes").asU64()) / 1048576.0, m.at("installed").asBool()});
    return out;
}
// Kept from left to right inside Arabic words, or the number and its unit change places.
std::string sizeOf(double megabytes) { return "\u2066" + std::to_string(int(std::lround(megabytes))) + " MB\u2069"; }
}  // namespace

std::string Editor::captionStyle(int characters, int lines) const {
    Json s = Json::object();
    s["fontSize"] = m_seqH * 0.045;
    s["maxCharsPerLine"] = characters;
    s["maxLines"] = lines;
    return s.dump(0);
}

bool Editor::openTranscribe(int item) {
    if (models().empty()) {
        m_host.ask("Create Captions", "This copy of the program was made without speech recognition.", 1);
        return false;
    }
    Dialog d;
    d.kind = "transcribe";
    d.w = 420;
    d.h = 304;
    d.text["path"] = item >= 0 ? m_media[std::size_t(item)].path : std::string();
    d.text["name"] = item >= 0 ? m_media[std::size_t(item)].name : m_seqName;
    const std::string language = prefString("Transcription", "Language", "");
    d.choice["language"] = language == "Arabic" ? 1 : language == "English" ? 2 : 0;
    d.choice["model"] = 1;
    d.choice["lines"] = 1;
    d.choice["to"] = item >= 0;
    d.text["characters"] = std::to_string(std::clamp(std::atoi(prefString("Transcription", "Caption line length", "42").c_str()), 16, 80));
    m_dialog = d;
    m_host.invalidate();
    return true;
}

void Editor::paintTranscribe(const Rect& card) {
    Dialog& d = *m_dialog;
    const float x = card.x + 16, wx = card.x + 150, ww = card.w - 166;
    const auto row = [&](int i) { return card.y + 55 + float(i) * 34; };
    const auto label = [&](const char* s, int i) { text(s, {x, row(i) + 5, 126, 14}, 12, C::textMuted); };
    label("Language", 0);
    choiceField("dlg:language", {wx, row(0), ww, 24}, {std::begin(kLanguages), std::end(kLanguages)}, d.choice["language"]);
    label("Quality", 1);
    const auto offered = models();
    std::vector<std::string> names;
    for (const Model& m : offered) names.push_back(shownText(m.name) + (m.ready ? "" : "  ·  " + shownText("downloads") + " " + sizeOf(m.megabytes)));
    choiceField("dlg:model", {wx, row(1), ww, 24}, names, d.choice["model"]);
    label("Line length", 2);
    numericField("dlg:characters", {wx, row(2), 60, 24}, d.text["characters"], 1, 16, 80, nullptr);
    text("characters", {wx + 70, row(2) + 5, 120, 14}, 12, C::textFaint);
    label("Lines", 3);
    choiceField("dlg:lines", {wx, row(3), 90, 24}, {"1", "2"}, d.choice["lines"]);
    label("Make", 4);
    if (d.text["path"].empty()) choiceField("dlg:to", {wx, row(4), ww, 24}, {"Captions in the timeline", "A caption file (SRT)"}, d.choice["to"]);
    else text("A caption file (SRT)", {wx, row(4) + 5, ww, 14}, 12, C::text);
    text("The sound never leaves this computer.", {x, row(5) + 2, card.w - 32, 14}, 11, C::textFaint);
}

bool Editor::acceptTranscribe(const Dialog& d) {
    const auto offered = models();
    const Model model = offered.at(std::size_t(std::clamp(d.choice.at("model"), 0, int(offered.size()) - 1)));
    if (!model.ready &&
        m_host.ask("Create Captions", "Turning speech into text needs a language model of " + sizeOf(model.megabytes) + ". It is downloaded once from huggingface.co and stays on this computer.", 2,
                   {"Download", "Cancel"}) != 0)
        return false;  // the dialog stays: a smaller one may do
    std::string file;
    if (d.choice.at("to") == 1) {
        file = m_host.saveFile("Save Captions", kSubRip, "srt", pathOf(d.text.at("name")).stem().string());
        if (file.empty()) return false;
    }
    m_dialog.reset();
    m_editId.clear();
    m_editText = nullptr;

    const int characters = std::clamp(std::atoi(d.text.at("characters").c_str()), 16, 80), lines = d.choice.at("lines") + 1;
    Json ask = Json::object();
    if (d.text.at("path").empty()) {
        ask["sequence"] = Json(m_seq);
        if (m_in >= 0 && m_out > m_in) ask["from"] = m_in, ask["to"] = m_out;
    } else ask["mediaPath"] = d.text.at("path");
    ask["language"] = kCodes[std::size_t(std::clamp(d.choice.at("language"), 0, 2))];
    ask["model"] = model.id;
    ask["allowDownload"] = true;  // asked above, when there is something to download
    ask["maxCharsPerLine"] = characters;
    ask["maxLines"] = lines;
    auto job = std::make_shared<qd_id>(0);
    qd_project* p = m_project;
    const qd_id seq = m_seq;
    runWork("Turning speech into text", d.text.at("name"),
            [this, p, job, file, options = ask.dump(0)](const std::function<void(double)>& tell) -> std::string {
                *job = qd_transcribe_start(p, options.c_str());
                if (!*job) return qd_last_error();
                for (bool told = false;;) {
                    const auto now = Json::parse(qd_transcribe_status_json(*job));
                    if (!now) return "the work was lost";
                    const std::string state = now.value().at("state").asString();
                    if (state == "done") break;
                    if (state == "failed" || state == "canceled") return now.value().at("error").asString();
                    tell(now.value().at("progress").asNumber(0));
                    if (m_workCancel && !told) told = qd_transcribe_cancel(*job) == 1;
                    std::this_thread::sleep_for(std::chrono::milliseconds(100));
                }
                if (file.empty()) return {};
                const char* srt = qd_transcribe_result_srt(*job);
                if (!srt) return qd_last_error();
                std::ofstream out(pathOf(file), std::ios::binary | std::ios::trunc);
                out << srt;
                out.close();
                return out ? std::string() : "the file could not be written";
            },
            [this, job, file, seq, characters, lines](const std::string& why) {
                if (!why.empty()) {
                    m_host.ask("Create Captions", why, 1);
                    return;
                }
                if (!file.empty()) {
                    if (m_host.ask("Create Captions", "Saved:\n" + file + "\n\nShow it in its folder?", 2) == 0) m_host.reveal(file);
                    return;
                }
                const Step oneStep(*this);
                const int made = qd_transcribe_apply_to_timeline(m_project, seq, 0, *job, captionStyle(characters, lines).c_str());
                edited();
                if (made < 0) m_host.ask("Create Captions", qd_last_error(), 1);
                else if (made == 0) m_host.ask("Create Captions", "No speech was found.", 1);
                else say(std::to_string(made) + " " + shownText("captions added"));
            });
    return true;
}

void Editor::importCaptions() {
    const auto files = m_host.openFiles("Import Captions", kSubRip, false);
    if (files.empty()) return;
    const Step oneStep(*this);
    const int characters = std::clamp(std::atoi(prefString("Transcription", "Caption line length", "42").c_str()), 16, 80);
    const int made = qd_captions_import(m_project, m_seq, 0, files.front().c_str(), captionStyle(characters, 2).c_str());
    edited();
    if (made < 0) m_host.ask("Import Captions", qd_last_error(), 1);
    else say(std::to_string(made) + " " + shownText("captions added"));
}

}  // namespace fd
