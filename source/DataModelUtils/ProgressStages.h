#pragma once

#include <functional>

// A long operation done by a ...Sync function reports one progress, 0..1, weighing its stages as it sees fit
// (MR::subprogress), and names each stage as it starts: what it is called and whether it may be stopped there.
struct ProgressStage
{
    const char* name = nullptr; // msgid: whoever shows it translates it
    bool cancelable = true; // false once stopping would leave things half done, as a half uploaded case
};
using OnProgressStage = std::function<void( const ProgressStage& stage )>;
