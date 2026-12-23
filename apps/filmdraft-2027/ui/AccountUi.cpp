// FilmDraft Pro 2027 - sign-in (board Account-SignIn-Licence, its sign-in card; the app is free, so the licence and
// trial cards are not used). The release build opens only signed in to an EffectDraft account; the session the
// account server signs is kept for this Windows user, checked at every launch, and refreshed with the server when
// it can be reached - after 7 days without it (counted from the server's time; a clock set back neither locks nor
// adds days) the app asks to connect. A ban the server sends closes the app on
// this computer. The server's API is docs/ACCOUNT_API.md.
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <thread>

#include "Editor.h"
#include "Style.h"
#include "Version.h"

#ifndef QD_ACCOUNT_SERVER
#define QD_ACCOUNT_SERVER ""
#endif

namespace fd {
using namespace draftui;
using qd::Json;

namespace {
long long unixNow() {
    return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}

std::string deviceIdOrEmpty() {
    char id[80] = {};
    return qd_account_device_id(id, int(sizeof id)) == 1 ? std::string(id) : std::string();
}
}  // namespace

std::string Editor::accountServer() const {
    // the build's server; FILMDRAFT_ACCOUNT_SERVER points a development build at a test server
    if (const char* env = std::getenv("FILMDRAFT_ACCOUNT_SERVER"); env && *env) return env;
    return QD_ACCOUNT_SERVER;
}

std::string Editor::accountFile() const { return (std::filesystem::path(m_host.settingsDir()) / "account.dat").string(); }

void Editor::loadAccount() {
    m_account = {};
    std::ifstream in(std::filesystem::path(accountFile()), std::ios::binary);
    if (!in) return;
    std::stringstream ss;
    ss << in.rdbuf();
    auto j = Json::parse(m_host.unprotect(ss.str()));
    if (!j || !j.value().isObject()) return;
    const Json& a = j.value();
    m_account.lastSeen = a.at("lastSeen").isNumber() ? (long long)a.at("lastSeen").asNumber() : 0;
    m_account.highWater = a.at("highWater").isNumber() ? (long long)a.at("highWater").asNumber() : 0;
    m_account.deviceBanned = a.at("deviceBanned").isBool() && a.at("deviceBanned").asBool();
    const std::string payload = a.at("payload").isString() ? a.at("payload").asString() : "";
    const std::string sig = a.at("signature").isString() ? a.at("signature").asString() : "";
    if (payload.empty()) return;
    // the stored session is checked again: a file written or edited by hand is not a session
    auto v = Json::parse(qd_account_session_json(payload.c_str(), sig.c_str()));
    if (!v || !v.value().at("ok").asBool()) return;
    const Json& s = v.value();
    m_account.payload = payload;
    m_account.signature = sig;
    m_account.user = s.at("user").asString();
    m_account.email = s.at("email").asString();
    m_account.name = s.at("name").asString();
    m_account.issued = (long long)s.at("issued").asNumber();
    m_account.banned = s.at("banned").asBool();
}

void Editor::saveAccount() {
    Json a = Json::object();
    a["payload"] = m_keepSignedIn || m_account.banned ? m_account.payload : std::string();
    a["signature"] = m_keepSignedIn || m_account.banned ? m_account.signature : std::string();
    a["lastSeen"] = double(m_account.lastSeen);
    a["highWater"] = double(m_account.highWater);
    a["deviceBanned"] = m_account.deviceBanned;
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::path(m_host.settingsDir()), ec);
    writeOwned(std::filesystem::path(accountFile()), m_host.protect(a.dump()), "your account record");
}

void Editor::updateGate() {
    const long long now = unixNow();
    if (now > m_account.highWater && !m_account.payload.empty()) {  // the latest time shown, kept
        m_account.highWater = now;
        saveAccount();
    }
    m_gate = qd_account_gate(m_account.issued, m_account.banned ? 1 : 0, now, m_account.highWater, m_account.lastSeen,
                             m_account.deviceBanned ? 1 : 0);
    m_host.invalidate();
}

// A reply of the account server: {"payload": "<session JSON>", "signature": "<base64>"} or {"error": "..."}.
bool Editor::acceptSession(const std::string& reply, std::string& error) {
    auto j = Json::parse(reply);
    if (!j || !j.value().isObject()) {
        error = "The account server's answer could not be read.";
        return false;
    }
    if (j.value().at("error").isString() && !j.value().at("payload").isString()) {
        error = j.value().at("error").asString();
        return false;
    }
    const std::string payload = j.value().at("payload").asString(), sig = j.value().at("signature").asString();
    auto v = Json::parse(qd_account_session_json(payload.c_str(), sig.c_str()));
    if (!v || !v.value().at("ok").asBool()) {
        error = v ? v.value().at("error").asString() : "The session could not be checked.";
        return false;
    }
    const Json& s = v.value();
    m_account.payload = payload;
    m_account.signature = sig;
    m_account.user = s.at("user").asString();
    m_account.email = s.at("email").asString();
    m_account.name = s.at("name").asString();
    m_account.issued = (long long)s.at("issued").asNumber();
    m_account.banned = s.at("banned").asBool();
    m_account.lastSeen = std::max(m_account.lastSeen, m_account.issued);
    m_account.highWater = m_account.issued;  // the server's clock decides; this computer's counts from here
    if (m_account.banned) m_account.deviceBanned = true;  // kept on this computer
    saveAccount();
    updateGate();
    return true;
}

void Editor::signIn() {
    m_signInError.clear();
    const std::string server = accountServer();
    if (server.empty()) {
        m_signInError = "The EffectDraft account server is not set up in this build yet.";
        return;
    }
    if (m_signInEmail.find('@') == std::string::npos || m_signInPassword.empty()) {
        m_signInError = "Enter your email and password.";
        return;
    }
    Json body = Json::object();
    body["email"] = m_signInEmail;
    body["password"] = m_signInPassword;
    body["device"] = deviceIdOrEmpty();
    body["app"] = "filmdraft-pro";
    body["version"] = std::string(FILMDRAFT_VERSION);
    const HttpReply r = m_host.http("POST", server + "/v1/session", body.dump(), "");
    m_signInPassword.clear();  // never kept
    if (r.status == 0) {
        m_signInError = "The account server cannot be reached. Check the internet connection.";
        return;
    }
    std::string err;
    if (!acceptSession(r.body, err)) m_signInError = err.empty() ? "Sign-in failed." : err;
}

// At launch and while running: the session is refreshed with the server when it can be reached (a ban arrives here).
void Editor::checkIn() {
    const std::string server = accountServer();
    if (server.empty() || m_account.payload.empty()) return;
    Json body = Json::object();
    body["payload"] = m_account.payload;
    body["signature"] = m_account.signature;
    body["device"] = deviceIdOrEmpty();
    const HttpReply r = m_host.http("POST", server + "/v1/session/refresh", body.dump(), "");
    if (r.status == 0) return;  // offline: the 7 days decide
    std::string err;
    if (!acceptSession(r.body, err) && r.status == 401) {
        // the server no longer accepts this session (signed out elsewhere, password changed): sign in again
        m_account.payload.clear();
        m_account.issued = 0;
        saveAccount();
        updateGate();
    }
}

void Editor::signOut() {
    const std::string server = accountServer();
    if (!server.empty() && !m_account.payload.empty()) {
        Json body = Json::object();
        body["payload"] = m_account.payload;
        body["signature"] = m_account.signature;
        (void)m_host.http("POST", server + "/v1/session/sign-out", body.dump(), "");
    }
    const bool banned = m_account.deviceBanned;
    const long long seen = m_account.lastSeen;
    m_account = {};
    m_account.deviceBanned = banned;  // signing out does not lift a ban
    m_account.lastSeen = seen;
    saveAccount();
    updateGate();
}

void Editor::startAccount() {
#ifdef QD_REQUIRE_SIGN_IN
    m_requireSignIn = true;
#endif
    loadAccount();
    updateGate();
    checkIn();  // with the internet: the session renewed (and a ban, if there is one)
}

// ---------------------------------------------------------------- the sign-in screen (board's sign-in card)
void Editor::paintSignIn(float w, float h) {
    m_c->clear(rgb(0x111111));
    const Rect card{std::round((w - 380) / 2), std::round((h - 361) / 2), 380, 361};
    m_c->fillRoundRect(card, 8, rgb(0x1E1E1E));
    const float x = card.x, y = card.y;
    auto field = [&](const std::string& id, float fy, std::string& value, bool secret) {
        const Rect r{x + 90, fy, 274, 24};
        const bool editing = m_editId == id;
        m_c->fillRoundRect(r, 4, T(C::field));
        m_c->strokeRoundRect(r, 4, editing ? 1.5f : 1.f, T(editing ? C::accent : C::fieldRing));
        std::string dots;
        if (secret)
            for (std::size_t i = 0; i < value.size(); ++i) dots += "\xE2\x80\xA2";
        text(secret ? dots : value, {r.x + 8, r.y + 5, r.w - 16, 14}, 12, C::text);
        if (editing) {
            if (m_editText != &value) m_editText = &value;
            m_caret = std::min(m_caret, value.size());
            const float cx = r.x + 8 + measure(secret ? std::string_view(dots).substr(0, m_caret * 3) : std::string_view(value).substr(0, m_caret), 12);
            m_c->fillRect({cx, r.y + 5, 1, 14}, T(C::accent));
        }
        hit(r, id, Cursor::IBeam).down = [this, id, &value](const Mouse&) {
            m_editId = id;
            m_editText = &value;
            m_caret = value.size();
        };
    };
    if (m_gate == 3) {
        text("FilmDraft Pro can't open on this computer", {x + 22, y + 60, 340, 22}, 18, C::textStrong, 700);
        TextStyle st;
        st.size = 11.5f;
        st.color = T(C::textMuted);
        st.wrap = true;
        st.lineHeight = 16;
        (void)m_c->text("The EffectDraft account used here was closed for breaking the terms of use, and this computer can no "
                        "longer open FilmDraft Pro. Your project files stay on this computer.",
                        {x + 22, y + 94, 336, 70}, st);
        dialogButton("acct:quit", {card.right() - 79, card.bottom() - 37, 57, 24}, "Quit", true, [this] { m_host.quit(); });
        return;
    }
    const bool stale = m_gate == 2;
    text(stale ? "Connect to keep working" : "Sign in to FilmDraft Pro", {x + 22, y + 60, 340, 22}, 18, C::textStrong, 700);
    TextStyle st;
    st.size = 11.5f;
    st.color = T(C::textMuted);
    st.wrap = true;
    st.lineHeight = 16;
    (void)m_c->text(stale ? "FilmDraft Pro has not reached the account server for 7 days. Connect to the internet once to keep using it."
                            : "Use your EffectDraft account. Your cloud projects, fonts and effects sync to this computer.",
                    {x + 22, y + 94, 336, 34}, st);
    if (stale) {
        dialogButton("acct:retry", {card.right() - 101, card.bottom() - 37, 79, 24}, "Try again", true, [this] { checkIn(); });
        dialogButton("acct:other", {x + 22, card.bottom() - 37, 140, 24}, "Sign in again", false, [this] { signOut(); });
        if (!m_signInError.empty()) text(m_signInError, {x + 22, y + 150, 336, 14}, 11.5f, C::peak);
        return;
    }
    text("Email", {x + 16, y + 152, 70, 14}, 12, C::textMuted);
    field("acct:email", y + 148, m_signInEmail, false);
    text("Password", {x + 16, y + 186, 70, 14}, 12, C::textMuted);
    field("acct:password", y + 182, m_signInPassword, true);
    bool keep = m_keepSignedIn;
    checkBox("acct:keep", x + 16, y + 220, keep, "Keep me signed in", true, [this](bool on) { m_keepSignedIn = on; });
    const std::string server = accountServer();
    text("Forgot password?", {x + 264, y + 216, 110, 14}, 12, server.empty() ? C::textOff : C::accent);
    if (!server.empty())
        hit({x + 260, y + 212, 110, 22}, "acct:forgot", Cursor::Hand).down = [this, server](const Mouse&) { m_host.openUrl(server + "/forgot"); };
    text("or", {x + 175, y + 248, 30, 13}, 11, C::textOff, 400, 1);
    m_c->fillRect({x + 16, y + 255, 161, 1}, T(C::barBorder));
    m_c->fillRect({x + 203, y + 255, 161, 1}, T(C::barBorder));
    // company sign-in (SSO) goes through the browser; it needs the server
    const Rect sso{x + 16, y + 274, 348, 24};
    if (!server.empty()) {
        dialogButton("acct:sso", sso, "Continue with company sign-in (SSO)", false, [this, server] {
            m_host.openUrl(server + "/v1/sso/start?device=" + deviceIdOrEmpty());
        });
    } else {
        m_c->fillRoundRect(sso, 12, T(C::control));
        text("Continue with company sign-in (SSO)", sso, 12, C::textOff, 400, 1);
    }
    if (!m_signInError.empty()) text(m_signInError, {x + 22, y + 330, 270, 14}, 11.5f, C::peak);
    dialogButton("acct:signin", {x + 301, y + 324, 57, 24}, "Sign in", true, [this] { signIn(); });
    if (m_editId.empty()) {  // typing starts in the email field
        m_editId = "acct:email";
        m_caret = m_signInEmail.size();
    }
}

}  // namespace fd
