// Draft Core engine (Qassimz Draft) - background export queue implementation.
#include "qd/media/ExportQueue.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <shared_mutex>

#include "qd/media/ExportFormats.h"
#include "qd/media/ImageSequence.h"
#include "qd/media/StillImage.h"
#include "qd/render/Renderer.h"

namespace qd {

namespace {

namespace fs = std::filesystem;

Time timeFromSeconds(double s) { return Rational(static_cast<int64_t>(std::llround(s * 1'000'000.0)), 1'000'000); }

Result<const ExportFormat*> validateRequest(const ExportJobRequest& req) {
    if (req.path.empty()) return makeError("no output file");
    const std::string id = req.format.empty() ? "h264-mp4" : req.format;
    const ExportFormat* f = findExportFormat(id);
    if (!f) return makeError("unknown export format '" + id + "'");
    if (!f->available) return makeError(f->label + " cannot be written here: " + f->reason);
    if (!req.audioCodec.empty() && req.audioCodec != f->audioCodec) {
        const auto& options = f->audioOptions;
        const bool allowed = std::any_of(options.begin(), options.end(),
                                         [&](const ExportAudioOption& a) { return a.codec == req.audioCodec; });
        if (!allowed) return makeError(f->label + " does not take " + req.audioCodec + " sound");
    }
    if (f->group == "still") {
        const std::string ext = "." + f->extension;
        if (req.path.size() < ext.size() || req.path.compare(req.path.size() - ext.size(), ext.size(), ext) != 0)
            return makeError("a " + f->label + " export writes " + ext + ": '" + req.path + "' does not end in it");
    }
    EncodeSettings unused;
    if (auto r = applyPageSettings(req, *f, unused); !r) return r.error();
    return f;
}

uint64_t measureOutputBytes(const std::string& path, const std::string& group) {
    std::error_code ec;
    if (group == "sequence") {
        uint64_t total = 0;
        if (fs::is_directory(path, ec)) {
            for (const auto& entry : fs::directory_iterator(path, ec)) {
                if (entry.is_regular_file(ec)) total += entry.file_size(ec);
            }
        }
        return total;
    }
    if (fs::is_regular_file(path, ec)) return fs::file_size(path, ec);
    return 0;
}

} // namespace

Result<void> applyPageSettings(const ExportJobRequest& req, const ExportFormat& f, EncodeSettings& e) {
    if (req.audioBitrate > 0) e.audioBitrate = req.audioBitrate;
    if (req.rateControl < 0 || req.rateControl > 2) return makeError("rate control: 0, 1 or 2");
    if (req.rateControl) {
        if (!(req.targetMbps >= 0.1 && req.targetMbps <= 800)) return makeError("the target bit rate is between 0.1 and 800 Mbps");
        using Rate = EncodeSettings::RateControl;
        e.rateControl = req.rateControl == 1 ? Rate::Constant : Rate::Variable;
        e.targetBitrate = std::llround(req.targetMbps * 1e6);
        e.maxBitrate = std::llround(std::clamp(req.maxMbps, req.targetMbps, 800.0) * 1e6);
    }
    if (req.keyFrameDistance > 0) e.gop = std::min(req.keyFrameDistance, 10000);
    e.audioSampleRate = std::max(0, req.audioSampleRate);
    e.audioChannels = std::clamp(req.audioChannels, 0, 2);
    if (const std::string& v = req.videoProfile; !v.empty() && (f.codec == "h264" || f.codec == "libx264")) {
        if (v != "baseline" && v != "main" && v != "high") return makeError("H.264 profile: baseline, main or high");
        e.profile = v;
    }
    const Json& x = req.extras;
    if (x.isObject()) {
        e.level = static_cast<int>(std::clamp<int64_t>(x.at("level").asInt(0), 0, 62));
        if (const int64_t depth = x.at("depth").asInt(8); depth == 10 || depth == 12) e.bitDepth = static_cast<int>(depth);
        if (const std::string hdr = x.at("hdr").asString(); !hdr.empty()) {
            if (hdr != "hlg" && hdr != "pq") return makeError("HDR: hlg or pq");
            if (f.codec != "hevc" && f.codec != "libx265") return makeError("HDR files are written in HEVC");
            if (f.externalEncoder) return makeError("no encoder on this machine writes HEVC in 10 bits");  // the separate program takes 8
            e.transfer = hdr == "pq" ? EncodeTransfer::PQ : EncodeTransfer::HLG;
            e.primaries = EncodePrimaries::Rec2020;
            e.matrix = EncodeMatrix::BT2020NCL;
            e.bitDepth = std::max(e.bitDepth, 10);
        }
        e.alpha = x.at("alpha").asBool(false);
        e.ditherAlpha = x.at("alphaDither").asBool(false);
        e.separateChannels = x.at("separateChannels").asBool(false);
        if (x.at("metadata").isObject())
            for (const auto& [key, v] : x.at("metadata").asObject())
                if (v.isString() && !v.asString().empty()) e.metadata[key] = v.asString();
    }
    return {};
}

const char* exportJobStateName(ExportJobState s) {
    switch (s) {
    case ExportJobState::Waiting: return "waiting";
    case ExportJobState::Exporting: return "exporting";
    case ExportJobState::Done: return "done";
    case ExportJobState::Failed: return "failed";
    case ExportJobState::Canceled: return "canceled";
    }
    return "unknown";
}

ExportQueue::ExportQueue() = default;

ExportQueue::~ExportQueue() {
    {
        std::lock_guard lk(m_mutex);
        m_stopping = true;
        for (auto& e : m_entries) {
            if (e.info.state == ExportJobState::Exporting) {
                e.cancelFlag->store(true, std::memory_order_relaxed);
            } else if (e.info.state == ExportJobState::Waiting) {
                e.info.state = ExportJobState::Canceled;
            }
        }
    }
    m_cv.notify_all();
    if (m_worker.joinable()) m_worker.join();
}

Result<ObjectId> ExportQueue::add(const Project& project, const ExportJobRequest& req) {
    auto fmtR = validateRequest(req);
    if (!fmtR) return fmtR.error();
    const ExportFormat* f = fmtR.value();

    Entry entry;
    entry.req = req;
    if (entry.req.format.empty()) entry.req.format = f->id;
    entry.info.id = generateId();
    entry.info.sequenceId = req.sequenceId;
    entry.info.path = req.path;
    entry.info.formatId = f->id;
    entry.info.formatLabel = f->label;
    entry.info.state = ExportJobState::Waiting;

    {
        std::shared_lock pl(project.lock);
        auto seq = project.findSequence(req.sequenceId);
        if (!seq) return makeError("sequence not found");
        entry.info.sequenceName = seq->name;
        entry.info.width = seq->width;
        entry.info.height = seq->height;
        entry.projectSnapshot = project.toJson();
        entry.renderCache = project.renderCache;
    }

    const ObjectId id = entry.info.id;
    {
        std::lock_guard lk(m_mutex);
        m_entries.push_back(std::move(entry));
    }
    m_cv.notify_one();
    return id;
}

void ExportQueue::start() {
    std::lock_guard lk(m_mutex);
    if (m_stopping) return;
    m_paused = false;
    m_started = true;
    if (!m_worker.joinable()) {
        m_worker = std::thread(&ExportQueue::workerLoop, this);
    }
    m_cv.notify_one();
}

void ExportQueue::pause() {
    std::lock_guard lk(m_mutex);
    m_paused = true;
    m_idleCv.notify_all();
}

bool ExportQueue::cancel(ObjectId jobId) {
    bool changed = false;
    {
        std::lock_guard lk(m_mutex);
        for (auto& e : m_entries) {
            if (e.info.id != jobId) continue;
            if (e.info.state == ExportJobState::Waiting) {
                e.info.state = ExportJobState::Canceled;
                e.cancelFlag->store(true, std::memory_order_relaxed);
                changed = true;
            } else if (e.info.state == ExportJobState::Exporting) {
                e.cancelFlag->store(true, std::memory_order_relaxed);
                changed = true;
            }
            break;
        }
    }
    if (changed) {
        m_cv.notify_one();
        m_idleCv.notify_all();
    }
    return changed;
}

bool ExportQueue::retry(ObjectId jobId) {
    bool changed = false;
    {
        std::lock_guard lk(m_mutex);
        for (auto& e : m_entries) {
            if (e.info.id != jobId) continue;
            if (e.info.state == ExportJobState::Failed || e.info.state == ExportJobState::Canceled) {
                e.info.state = ExportJobState::Waiting;
                e.info.progress = 0.0;
                e.info.elapsedSeconds = 0.0;
                e.info.etaSeconds = -1.0;
                e.info.outputBytes = 0;
                e.info.completionOrder = 0;
                e.info.error.clear();
                e.info.encoder.clear();
                e.cancelFlag = std::make_shared<std::atomic<bool>>(false);
                changed = true;
            }
            break;
        }
    }
    if (changed) m_cv.notify_one();
    return changed;
}

size_t ExportQueue::clearFinished() {
    std::lock_guard lk(m_mutex);
    const size_t before = m_entries.size();
    std::erase_if(m_entries, [](const Entry& e) {
        return e.info.state == ExportJobState::Done || e.info.state == ExportJobState::Failed ||
               e.info.state == ExportJobState::Canceled;
    });
    return before - m_entries.size();
}

std::vector<ExportJobInfo> ExportQueue::list() const {
    std::lock_guard lk(m_mutex);
    std::vector<ExportJobInfo> out;
    out.reserve(m_entries.size());
    for (const auto& e : m_entries) out.push_back(e.info);
    return out;
}

Json ExportQueue::listJson() const {
    std::lock_guard lk(m_mutex);
    Json root = Json::object();
    root["running"] = m_started && !m_paused && !m_stopping;
    root["paused"] = m_paused;
    root["activeJob"] = Json(m_activeJob);

    int waiting = 0, exporting = 0, done = 0, failed = 0, canceled = 0;
    Json jobs = Json::array();
    for (const auto& e : m_entries) {
        const auto& info = e.info;
        switch (info.state) {
        case ExportJobState::Waiting: ++waiting; break;
        case ExportJobState::Exporting: ++exporting; break;
        case ExportJobState::Done: ++done; break;
        case ExportJobState::Failed: ++failed; break;
        case ExportJobState::Canceled: ++canceled; break;
        }
        Json j = Json::object();
        j["id"] = Json(info.id);
        j["sequenceId"] = Json(info.sequenceId);
        j["sequenceName"] = info.sequenceName;
        j["path"] = info.path;
        j["format"] = info.formatId;
        j["formatLabel"] = info.formatLabel;
        j["encoder"] = info.encoder;
        j["width"] = info.width;
        j["height"] = info.height;
        j["state"] = exportJobStateName(info.state);
        j["progress"] = info.progress;
        j["elapsedSeconds"] = info.elapsedSeconds;
        j["etaSeconds"] = info.etaSeconds;
        j["outputBytes"] = Json(info.outputBytes);
        j["completionOrder"] = info.completionOrder;
        j["error"] = info.error;
        jobs.push(std::move(j));
    }

    Json counts = Json::object();
    counts["waiting"] = waiting;
    counts["exporting"] = exporting;
    counts["done"] = done;
    counts["failed"] = failed;
    counts["canceled"] = canceled;
    root["counts"] = std::move(counts);
    root["jobs"] = std::move(jobs);
    return root;
}

bool ExportQueue::waitIdle(int timeoutMs) {
    std::unique_lock lk(m_mutex);
    auto isIdle = [&] {
        if (m_activeJob != 0) return false;
        if (!m_started || m_paused || m_stopping) return true;
        for (const auto& e : m_entries) {
            if (e.info.state == ExportJobState::Waiting || e.info.state == ExportJobState::Exporting) return false;
        }
        return true;
    };
    if (timeoutMs < 0) {
        m_idleCv.wait(lk, isIdle);
        return true;
    }
    return m_idleCv.wait_for(lk, std::chrono::milliseconds(timeoutMs), isIdle);
}

void ExportQueue::workerLoop() {
    for (;;) {
        size_t jobIndex = 0;
        Entry snap;
        {
            std::unique_lock lk(m_mutex);
            m_cv.wait(lk, [&] {
                if (m_stopping) return true;
                if (!m_started || m_paused) return false;
                for (const auto& e : m_entries) {
                    if (e.info.state == ExportJobState::Waiting) return true;
                }
                return false;
            });
            if (m_stopping) break;
            if (m_paused) continue;

            bool found = false;
            for (size_t i = 0; i < m_entries.size(); ++i) {
                if (m_entries[i].info.state == ExportJobState::Waiting) {
                    m_entries[i].info.state = ExportJobState::Exporting;
                    m_entries[i].info.progress = 0.0;
                    m_entries[i].info.error.clear();
                    m_activeJob = m_entries[i].info.id;
                    jobIndex = i;
                    snap = m_entries[i];
                    found = true;
                    break;
                }
            }
            if (!found) continue;
        }

        runJob(jobIndex, snap);

        {
            std::lock_guard lk(m_mutex);
            m_activeJob = 0;
            m_idleCv.notify_all();
        }
    }
}

void ExportQueue::runJob(size_t /*index*/, const Entry& snap) {
    const auto t0 = std::chrono::steady_clock::now();
    const ObjectId jobId = snap.info.id;
    const ExportFormat* f = findExportFormat(snap.req.format);

    auto updateEntry = [&](auto&& fn) {
        std::lock_guard lk(m_mutex);
        for (auto& e : m_entries) {
            if (e.info.id == jobId) {
                fn(e.info);
                break;
            }
        }
    };

    Result<void> result;
    std::string usedEncoder;

    if (!f || !f->available) {
        result = makeError(f ? (f->label + " cannot be written here: " + f->reason) : "unknown export format");
    } else if (snap.cancelFlag->load(std::memory_order_relaxed)) {
        result = makeError("export cancelled");
    } else {
        auto projR = Project::fromJson(snap.projectSnapshot);
        if (!projR) {
            result = projR.error();
        } else {
            ProjectPtr jobProj = projR.value();
            jobProj->renderCache = snap.renderCache;
            bool whole = false;
            const auto dressed = dressForExport(*jobProj, snap.req, &whole);
            auto seq = dressed ? jobProj->findSequence(dressed.value()) : nullptr;
            if (!dressed) result = dressed.error();
            else
            if (!seq) {
                result = makeError("sequence not found in snapshot");
            } else {
                Renderer renderer(*jobProj);
                renderer.setUseProxies(false);

                Renderer::ExportOptions eo;
                if (!whole) {
                    eo.rangeStart = timeFromSeconds(snap.req.from);
                    if (snap.req.to > snap.req.from) eo.rangeEnd = timeFromSeconds(snap.req.to);
                }
                eo.useProxies = snap.req.extras.at("useProxies").asBool(false);
                eo.cancel = snap.cancelFlag.get();
                eo.usePreviews = snap.req.usePreviews;
                eo.smartRender = snap.req.smartRender;
                eo.width = std::max(0, snap.req.width);
                eo.encode.profile = snap.req.profile.empty() ? f->profile : snap.req.profile;
                (void)applyPageSettings(snap.req, *f, eo.encode);  // add() has refused what it cannot take
                eo.onProgress = [&](double p) {
                    const double clamped = std::clamp(p, 0.0, 1.0);
                    const double elapsed =
                        std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
                    const double eta = clamped > 0.01 ? elapsed * (1.0 - clamped) / clamped : -1.0;
                    updateEntry([&](ExportJobInfo& info) {
                        info.progress = clamped;
                        info.elapsedSeconds = elapsed;
                        info.etaSeconds = eta;
                    });
                };
                eo.onEncoder = [&](const std::string& enc) {
                    usedEncoder = enc;
                    updateEntry([&](ExportJobInfo& info) { info.encoder = enc; });
                };

                if (f->group == "audio") {
                    eo.encode.audioOnly = true;
                    eo.encode.withAudio = true;
                    eo.encode.audioCodec = snap.req.audioCodec.empty() ? f->codec : snap.req.audioCodec;
                    eo.encode.container = f->container;
                    if (snap.req.crf > 0) eo.encode.crf = snap.req.crf;
                    usedEncoder = eo.encode.audioCodec;
                    result = renderer.exportSequence(*seq, snap.req.path, eo);
                } else if (f->group == "sequence") {
                    ImageSequenceSettings settings;
                    settings.directory = snap.req.path;
                    settings.baseName = snap.req.name.empty() ? "frame" : snap.req.name;
                    settings.extension = "." + f->extension;
                    settings.startNumber = snap.req.startNumber > 0 ? snap.req.startNumber : 1;
                    settings.digits = snap.req.digits > 0 ? snap.req.digits : 4;
                    settings.bitDepth = snap.req.bitDepth == 16 ? 16 : 8;
                    result = renderer.exportImageSequence(*seq, settings, eo);
                } else if (f->group == "still") {
                    auto img = renderer.renderFrame(*seq, eo.rangeStart, {});
                    if (!img) {
                        result = img.error();
                    } else if (snap.cancelFlag->load(std::memory_order_relaxed)) {
                        result = makeError("export cancelled");
                    } else {
                        ImageWriteOptions wo;
                        wo.bitDepth = snap.req.bitDepth == 16 ? 16 : 8;
                        if (snap.req.crf > 0) wo.quality = std::clamp(100 - (snap.req.crf - 10) * 2, 1, 100);
                        result = writeImage(*img.value(), snap.req.path, wo);
                    }
                } else {
                    eo.encode.videoCodec = f->codec;
                    eo.encode.container = f->container;
                    eo.encode.audioCodec = snap.req.audioCodec.empty() ? f->audioCodec : snap.req.audioCodec;
                    eo.encode.withAudio = !eo.encode.audioCodec.empty() && !snap.req.noAudio;
                    eo.encode.hardware = snap.req.hardware ? HardwareMode::Auto : HardwareMode::Off;
                    eo.encode.allowGpl = snap.req.allowGpl;
                    eo.encode.useExternalEncoder = f->externalEncoder;
                    if (snap.req.crf > 0) eo.encode.crf = snap.req.crf;
                    result = renderer.exportSequence(*seq, snap.req.path, eo);
                }
            }
        }
    }

    const double elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    const bool wasCanceled = snap.cancelFlag->load(std::memory_order_relaxed);
    if (wasCanceled && f && f->group != "sequence") {
        std::error_code ec;
        fs::remove(snap.req.path, ec);
    }
    const uint64_t bytes = (!wasCanceled && result && f) ? measureOutputBytes(snap.req.path, f->group) : 0;

    std::lock_guard lk(m_mutex);
    for (auto& e : m_entries) {
        if (e.info.id != jobId) continue;
        e.info.elapsedSeconds = elapsed;
        e.info.etaSeconds = 0.0;
        if (!usedEncoder.empty()) e.info.encoder = usedEncoder;
        if (wasCanceled) {
            e.info.state = ExportJobState::Canceled;
            e.info.error.clear();
        } else if (result) {
            e.info.state = ExportJobState::Done;
            e.info.progress = 1.0;
            e.info.outputBytes = bytes;
            e.info.completionOrder = ++m_completionSeq;
            e.info.error.clear();
        } else {
            e.info.state = ExportJobState::Failed;
            e.info.error = result.error().message;
        }
        break;
    }
}

} // namespace qd
