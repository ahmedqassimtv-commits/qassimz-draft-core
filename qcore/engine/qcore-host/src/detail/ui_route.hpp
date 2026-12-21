#pragma once
// Which resource requests the host answers, and whether it registers the handler at all.
//
// The handler serves the UI's own files out of the app's folder; the /results/ route is one branch inside it. It
// used to be registered only when the host had a frame-result lookup, so a host with a UI and no preview route
// (FontDraft) registered nothing: the page was never served, and the fallback page is on the same origin, so that
// did not load either - a window with nothing in it.
//
// Portable on purpose (no WebView2, no Win32): this is the part of webview.cpp a test can reach on any platform.
#include <string>
#include <string_view>

namespace qcore::host::detail {

enum class ui_request {
  ui_asset,      // a file of the UI itself, served out of the app's folder
  frame_result,  // the optional same-origin results route
  ignore,        // anything else: not this handler's business
};

// The handler is registered whenever the host has a virtual host name to serve. Nothing about the frame-result
// route can turn it off: that route is a branch inside the handler, not a condition on the handler.
inline bool registers_ui_handler(std::string_view allowed_host) { return !allowed_host.empty(); }

// The results prefix is tested first because it shares the UI origin: "https://host/results/x" also starts with
// "https://host", and reading it as a UI asset would look for a file called "results/x" in the UI folder.
inline ui_request classify_ui_request(std::string_view url, std::string_view ui_origin,
                                      std::string_view result_origin) {
  if (url.starts_with(std::string(result_origin) + "/results/")) return ui_request::frame_result;
  if (url.starts_with(ui_origin)) return ui_request::ui_asset;
  return ui_request::ignore;
}

}  // namespace qcore::host::detail
