#pragma once

#include "exports.h"

#include <filesystem>
#include <functional>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace Utils
{

// What marks a thing as in the hands of a running instance of the application - a process on the desktop, a tab in
// wasm. The mark goes when the instance lets it go or ends, crashed or not, so another instance tells work left behind
// from work in hand. A lock of the OS on a file on the desktop, a Web Lock of the origin in wasm.
struct InstanceLockId
{
    std::string name; // of the Web Lock in wasm; also what queryHeldInstanceLocks answers with
    std::filesystem::path file; // locked on the desktop; Windows deletes it when let go, Linux and macOS leave it
};

// Held from construction till destruction. One that another instance holds is not taken, and is logged
class InstanceLock
{
public:
    UTILS_API explicit InstanceLock( InstanceLockId id );
    UTILS_API ~InstanceLock();
    InstanceLock( const InstanceLock& ) = delete;
    InstanceLock& operator=( const InstanceLock& ) = delete;

    // The lock of @p id if nobody holds it, taken without waiting: @p onDone gets it, or nullptr - with @p
    // heldElsewhere when another instance, or another lock of this one, has it, without it when it could not be taken
    // for a reason of its own: a file that cannot be written, an error of the Web Locks. At once on the desktop, later
    // on the main thread in wasm
    UTILS_API static void tryTake(
        InstanceLockId id, std::function<void( std::unique_ptr<InstanceLock> lock, bool heldElsewhere )> onDone );

    // Whether it is held. In wasm one constructed directly waits in the queue of its Web Lock, and counts as held
    UTILS_API bool held() const;

    const InstanceLockId& id() const { return id_; }
private:
#ifdef __EMSCRIPTEN__
    // one whose Web Lock tryTake already holds
    struct Adopted
    {};
    InstanceLock( InstanceLockId id, Adopted ) : id_( std::move( id ) ) {}
#endif

    InstanceLockId id_;
#ifndef __EMSCRIPTEN__
    bool heldElsewhere_ = false; // not taken because another holder has it, rather than for an error of its own
#endif
#if defined( _WIN32 )
    void* handle_ = nullptr;
#elif !defined( __EMSCRIPTEN__ )
    int fd_ = -1;
#endif
};

// The names of @p ids a running instance holds now, this one included. On the desktop @p onDone is called at once, in
// wasm later, on the main thread
UTILS_API void queryHeldInstanceLocks(
    const std::vector<InstanceLockId>& ids, std::function<void( const std::set<std::string>& held )> onDone );

} // namespace Utils
