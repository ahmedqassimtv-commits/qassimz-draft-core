#include "application/app_engine.hpp"
#include "formats/psd_codec.hpp"

namespace ps {

size_t ApplicationEngine::createDocument(const DocumentSpec& spec) {
    auto sess = std::make_unique<OpenDocumentSession>();
    sess->doc = Document(spec);
    sess->history.initialize(sess->doc, "New Document");
    sessions_.push_back(std::move(sess));
    activeIndex_ = sessions_.size() - 1;
    return activeIndex_;
}

bool ApplicationEngine::closeDocument(size_t index) {
    if (index >= sessions_.size()) return false;
    sessions_.erase(sessions_.begin() + static_cast<ptrdiff_t>(index));
    if (activeIndex_ >= sessions_.size() && !sessions_.empty()) activeIndex_ = sessions_.size() - 1;
    return true;
}

OpenDocumentSession* ApplicationEngine::activeDocument() {
    if (sessions_.empty() || activeIndex_ >= sessions_.size()) return nullptr;
    return sessions_[activeIndex_].get();
}

bool ApplicationEngine::writeRecoveryAutosave(size_t index, const std::string& recoveryPsdPath) {
    if (index >= sessions_.size()) return false;
    sessions_[index]->recoveryPath = recoveryPsdPath;
    return PsdCodec::write(sessions_[index]->doc, recoveryPsdPath, false);
}

bool ApplicationEngine::recoverFromAutosave(const std::string& recoveryPsdPath) {
    auto res = PsdCodec::read(recoveryPsdPath);
    if (!res.success) return false;
    auto sess = std::make_unique<OpenDocumentSession>();
    sess->doc = std::move(res.document);
    sess->history.initialize(sess->doc, "Recovered Document");
    sessions_.push_back(std::move(sess));
    activeIndex_ = sessions_.size() - 1;
    return true;
}

} // namespace ps
