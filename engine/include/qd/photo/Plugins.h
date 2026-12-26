#pragma once
// Draft Core engine - filter plug-ins made for Photoshop (.8bf). What a file holds is read from the file itself, nothing
// of it is run for that. Running one is the work of qd-8bf-host.exe, a process of its own: a plug-in that falls takes that
// process with it and nothing else. The host stays after it is done, so the same filter can be done again with what its
// window was left at. Windows only; elsewhere nothing starts, and the reason is said.
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

#include "qd/core/Result.h"
#include "qd/photo/Raster.h"

namespace qd::photo {

struct FilterPlugin {
    std::string path, name, category;
    std::string entry;            // the function in the file that is called
    std::string why;              // it cannot run here, and why
    bool told = false;            // the file says what pictures it takes:
    std::array<std::uint8_t, 28> takes{};  // seven kinds of picture, four bytes each: how it goes in, how it comes out, flags
};
// Every filter in one file; empty when it is no filter at all. An error only for a file that is broken.
Result<std::vector<FilterPlugin>> readFilterPlugins(std::span<const std::uint8_t> file, const std::string& path);
// In these folders and what is in them, by category and name. A name that starts with '~' is left out, as Photoshop does.
std::vector<FilterPlugin> findFilterPlugins(const std::vector<std::string>& folders);
std::vector<std::string> pluginFolders();  // where the makers of plug-ins put them on this machine

struct PluginAsk {
    int w = 0, h = 0;
    std::vector<std::uint8_t> rgba, selection;  // the selection may be empty: all of it
    Rect filter;                                // where something may change
    std::array<std::uint8_t, 3> fore{0, 0, 0}, back{255, 255, 255};
    double ppi = 72;
    std::string title;
    std::array<int, 4> window{};                // the program's, on the screen: the plug-in's own opens over it
    bool silent = false;                        // with what it was left at, without its window
};

// Which of the seven kinds of picture the plug-in is given this one as (1..7), or 0 when it takes none.
int pluginCase(const FilterPlugin& plugin, bool clear, bool selected);

class PluginRun {
public:
    enum class State : std::uint8_t { Running, Done, Cancelled, Failed };
    // `host`: qd-8bf-host.exe; empty: beside the running program.
    static Result<std::unique_ptr<PluginRun>> start(const FilterPlugin& plugin, PluginAsk ask, const std::string& host = {});
    ~PluginRun();
    PluginRun(const PluginRun&) = delete;
    PluginRun& operator=(const PluginRun&) = delete;

    Result<void> again(PluginAsk ask);        // the same plug-in, in the process it was left in
    bool alive() const;                       // that process is there and waits
    State state();                            // also ends a host that does not hear it was told to stop
    int progress() const noexcept { return m_progress.load(); }
    std::string why() const;                  // after Failed
    std::vector<std::uint8_t> take();         // after Done
    void cancel();
    const FilterPlugin& plugin() const noexcept { return m_plugin; }

private:
    struct Process;
    PluginRun(FilterPlugin plugin, std::unique_ptr<Process> process);
    void work(PluginAsk ask);
    FilterPlugin m_plugin;
    std::unique_ptr<Process> m_process;
    std::atomic<State> m_state{State::Running};
    std::atomic<int> m_progress{0};
};

}  // namespace qd::photo
