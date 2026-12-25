#pragma once
#include <cstdint>

namespace DAW
{
// One message-thread operation can touch several parameters in succession
// (e.g. enabling, positioning and setting the width of a new EQ band).
class PluginEditScope
{
public:
    PluginEditScope() noexcept : previous_(current_) { if (!current_) current_=next(); }
    ~PluginEditScope() { current_=previous_; }
    PluginEditScope(const PluginEditScope&)=delete;
    PluginEditScope& operator=(const PluginEditScope&)=delete;
    static std::uint64_t current() noexcept { return current_; }
    static std::uint64_t next() noexcept { return ++sequence_; }

    // Reading this flag in an automation callback must not acquire a lock.
    inline static thread_local bool replaying=false;
private:
    std::uint64_t previous_;
    inline static thread_local std::uint64_t current_=0, sequence_=0;
};
}
