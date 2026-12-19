#pragma once
// FilmDraft Pro sign-in (docs/ACCOUNT_API.md). The app is free; an EffectDraft account is what opens it and what
// reaches the cloud (projects, fonts, effects). The account server issues a session signed with its own Ed25519
// key (qcore::security::verify_session_payload); this module checks a session before every launch:
//   - signed by the server (a session file cannot be written or edited by hand),
//   - for this device (the session names the device it was issued to),
//   - not older than the last one this device saw (an old session cannot be put back),
//   - fresh: the app may run 7 days without reaching the server; after that it must check in once,
//   - not banned: a ban the server sent is kept on this device and the app does not open again.
#include <cstdint>
#include <string>

#include "qd/core/Result.h"

namespace qd::account {

// Seven days without reaching the account server (the owner's choice, 2026-12-19).
inline constexpr std::int64_t kOfflineSeconds = 7LL * 24 * 3600;

struct Session {
    std::string userId, email, displayName, deviceId;
    std::int64_t issuedAt = 0;  // seconds since 1970, the server's clock; the signed version
    bool banned = false;        // the server's verdict for this account or device
};

enum class Gate { Open, SignIn, CheckIn, Banned };

// This computer's id as the server sees it: a hash of the machine's own id (never the id itself).
Result<std::string> deviceId();

// The session the server sent, as JSON (payload) + its signature (64 bytes, base64). Checks the signature and that
// it is for this device; returns the session.
Result<Session> verifySession(const std::string& payloadJson, const std::string& signatureBase64);

// What the app may do now with the session it holds (or none: empty payload).
// `now` is the computer's clock; `lastSeen` the newest issue time this device stored.
Gate gate(const Session* session, std::int64_t now, std::int64_t lastSeen, bool deviceBanned);

}  // namespace qd::account
