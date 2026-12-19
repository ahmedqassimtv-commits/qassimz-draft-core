// FilmDraft Pro sign-in: the session check (see qd/account/Account.h and docs/ACCOUNT_API.md).
#include "qd/account/Account.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <fstream>
#include <span>
#include <sstream>
#include <string>
#include <vector>

#include "qcore/security/crypto.hpp"
#include "qcore/security/signature.hpp"
#include "qd/core/Json.h"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace qd::account {

namespace {
std::string machineId() {
#ifdef _WIN32
    wchar_t buf[128];
    DWORD size = sizeof buf;
    if (RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Cryptography", L"MachineGuid", RRF_RT_REG_SZ | RRF_SUBKEY_WOW6464KEY, nullptr,
                     buf, &size) != ERROR_SUCCESS)
        return {};
    std::string out;
    for (const wchar_t* p = buf; *p; ++p) out += char(*p & 0x7F);
    return out;
#else
    std::ifstream f("/etc/machine-id");
    std::string id;
    std::getline(f, id);
    return id;
#endif
}

std::vector<std::uint8_t> base64(const std::string& s) {
    static const std::string chars = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::vector<std::uint8_t> out;
    unsigned bits = 0;
    int n = 0;
    for (char c : s) {
        if (c == '=' || c == '\n' || c == '\r') continue;
        const auto at = chars.find(c);
        if (at == std::string::npos) return {};
        bits = (bits << 6) | unsigned(at);
        n += 6;
        if (n >= 8) {
            n -= 8;
            out.push_back(std::uint8_t((bits >> n) & 0xFF));
        }
    }
    return out;
}

// The rollback guard for this one check: the device's stored "last seen" is checked by gate(), so here every
// version above 0 is new.
class NoHistory final : public qcore::security::rollback_guard {
public:
    qcore::result<std::uint64_t> highest_seen(std::string_view) const override { return qcore::result<std::uint64_t>::ok(0); }
    qcore::result<void> record_seen(std::string_view, std::uint64_t) override { return qcore::result<void>::ok(); }
};
}  // namespace

Result<std::string> deviceId() {
    const std::string id = machineId();
    if (id.empty()) return makeError("this computer's id cannot be read");
    std::string salted = "EffectDraft/FilmDraftPro/device/v1";
    salted += '\0';
    salted += id;
    const auto digest = qcore::security::sha256(std::span(reinterpret_cast<const std::uint8_t*>(salted.data()), salted.size()));
    if (!digest.has_value()) return makeError("cannot hash this computer's id");
    std::string hex;
    char b[3];
    for (std::uint8_t v : digest.value()) {
        std::snprintf(b, sizeof b, "%02x", v);
        hex += b;
    }
    return hex;
}

Result<Session> verifySession(const std::string& payloadJson, const std::string& signatureBase64) {
    auto parsed = Json::parse(payloadJson);
    if (!parsed || !parsed.value().isObject()) return makeError("the session is not valid");
    const Json& j = parsed.value();
    Session s;
    s.userId = j.at("user").asString();
    s.email = j.at("email").asString();
    s.displayName = j.at("name").asString();
    s.deviceId = j.at("device").asString();
    s.issuedAt = j.at("issued").isNumber() ? std::int64_t(j.at("issued").asNumber()) : 0;
    s.banned = j.at("banned").isBool() && j.at("banned").asBool();
    if (s.userId.empty() || s.deviceId.empty() || s.issuedAt <= 0) return makeError("the session is not valid");
    const auto sig = base64(signatureBase64);
    if (sig.size() != qcore::security::kEd25519SignatureBytes) return makeError("the session's signature is not valid");
    NoHistory guard;
    const qcore::security::signed_payload_request req{
        "account.session", std::span(reinterpret_cast<const std::uint8_t*>(payloadJson.data()), payloadJson.size()), sig,
        std::uint64_t(s.issuedAt)};
    const auto ok = qcore::security::verify_session_payload(req, guard);
    if (!ok.has_value())
        return makeError(qcore::security::is_session_key_configured() ? "the session was not signed by the EffectDraft account server"
                                                                      : "the account server is not set up in this build yet");
    auto me = deviceId();
    if (!me) return me.error();
    if (s.deviceId != me.value()) return makeError("the session belongs to another computer");
    return s;
}

Gate gate(const Session* session, std::int64_t now, std::int64_t highWater, std::int64_t lastSeen, bool deviceBanned) {
    if (deviceBanned || (session && session->banned)) return Gate::Banned;
    if (!session) return Gate::SignIn;
    if (session->issuedAt < lastSeen) return Gate::SignIn;  // an older session put back: not accepted
    // Time since the server issued the session, as far as this computer can tell: the latest its clock has shown.
    // A clock behind the server's (set back, wrong after a battery or another system) counts as no time passed,
    // never as a reason to lock; setting it back gains nothing because the latest time shown is kept.
    const std::int64_t latest = std::max({now, highWater, session->issuedAt});
    return latest - session->issuedAt > kOfflineSeconds ? Gate::CheckIn : Gate::Open;
}

}  // namespace qd::account
