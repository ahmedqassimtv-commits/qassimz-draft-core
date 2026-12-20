# EffectDraft account server: what FilmDraft Pro 2027 asks of it

> **About the name.** The account service is still called the EffectDraft account in this document and in the
> code. EffectDraft is an older product name: the program that uses this account is FilmDraft Pro 2027, and the
> account brand itself has not been renamed yet. The settled program names, and every old name they replace, are
> in [README.md](../README.md) ("أسماء البرامج").

This document describes the optional EffectDraft sign-in integration for FilmDraft Pro 2027 (`QD_REQUIRE_SIGN_IN=ON`). This is the contract the app is written
against (`apps/filmdraft-2027/ui/AccountUi.cpp`, `engine/src/account/Account.cpp`); a server that answers it makes
sign-in, check-in, bans and the cloud work with no change in the app.

The build names the server with `-DQD_ACCOUNT_SERVER=https://...`. A development build can be pointed at a test
server with the environment variable `FILMDRAFT_ACCOUNT_SERVER`. Only `https://` is used (WinHTTP, the system's
proxy and certificate checks).

## Sessions

A session is a JSON object the server signs:

```json
{"user": "u_123", "email": "karim@example.com", "name": "Karim", "device": "<64 hex>", "issued": 1797654000, "banned": false}
```

- `device` is the computer the session is for: `qd_account_device_id()`, SHA-256 of
  `"EffectDraft/FilmDraftPro/device/v1\0"` + the machine's id (Windows `MachineGuid`). The app refuses a session
  for another computer.
- `issued` is the server's time in seconds. It is the signed version: the app keeps the newest it has seen and
  refuses an older session put back.
- `banned: true` closes the app on this computer for good (the app keeps the ban even after sign-out).

The signature is Ed25519 over qcore's signed transcript (`qcore::security`, payload type `account.session`,
version = `issued`): `"QASSIMZ/account.session/v1\0"` + 8-byte little-endian `issued` + the payload bytes exactly
as sent. The app checks it with `qcore::security::verify_session_payload` against the session key pinned in
`qcore/engine/qcore-security/src/signature.cpp` (`kSessionPinnedPublicKeys`, REG-280). That key is the server's
own, made offline like the production key; it is all-zero until then, and every session is refused.

Replies carrying a session are `{"payload": "<the JSON above, as a string>", "signature": "<base64, 64 bytes>"}`.
Errors are `{"error": "<a sentence the app shows as it is>"}`.

## Calls

| Call | Body | Reply |
|---|---|---|
| `POST /v1/session` | `{"email", "password", "device", "app": "filmdraft-pro", "version"}` | 200 session; 401 `{"error"}` (wrong email or password); 403 session with `banned: true` for a banned account or device |
| `POST /v1/session/refresh` | `{"payload", "signature", "device"}` | 200 a new session (new `issued`); 401 when the session is no longer accepted (sign in again); a banned account or device gets a session with `banned: true` |
| `POST /v1/session/sign-out` | `{"payload", "signature"}` | 200 |
| `GET /forgot` | (opened in the browser) | the password reset page |
| `GET /v1/sso/start?device=` | (opened in the browser) | company sign-in; it ends by giving the app a session (the return path is defined with the server) |

The app refreshes at every launch when the server can be reached. Without it the app keeps working for
**7 days** (`qd::account::kOfflineSeconds`, the owner's choice of 2026-12-19); after that it asks to connect once.
The server's clock decides: the 7 days run from the session's `issued` to the latest time the computer's clock has
shown since (kept sealed in `account.dat`). A computer clock behind the server's (a flat board battery, dual boot,
a clock set after installing Windows, a user's mistake) counts as no time passed, never as cheating, so nobody is
locked out by it; and setting the clock back gains nothing, because the latest time shown is kept. Only reaching
the server gives a new `issued`.

## The cloud (projects, fonts, effects)

Calls carry `Authorization: Session <base64 payload>.<base64 signature>`.

| Call | Reply |
|---|---|
| `GET /v1/library?kind=projects\|fonts\|effects` | `{"items": [{"id", "name", "kind", "size", "updated", "sha256"}]}` |
| `GET /v1/library/<id>` | the file; the app checks its `sha256` before using it |

The library's screen has no design board yet; the calls are fixed here so the screen can be added on them.

## Where things are kept

`%LOCALAPPDATA%\FilmDraft Pro\account.dat`, sealed for the Windows user with DPAPI: the session and its signature
(only with "Keep me signed in"), the newest `issued` seen, and a ban. The password is sent once and never kept.
