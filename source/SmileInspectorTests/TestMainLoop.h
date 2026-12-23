#pragma once

#include "DataModelUtils/MainThread.h"

#include <chrono>
#include <memory>

// Loop of main thread in tests: main() installs it once, test whose work is posted runs that itself
inline const std::shared_ptr<Threading::QueueMainLoop>& testMainLoop()
{
    static const auto loop = std::make_shared<Threading::QueueMainLoop>();
    return loop;
}

// Runs what is posted by now, waiting for nothing
inline void drainTestMainLoop()
{
    testMainLoop()->drain( std::chrono::milliseconds( 0 ) );
}
