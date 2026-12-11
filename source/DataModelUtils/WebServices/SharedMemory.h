#pragma once
#include "../exports.h"

#ifdef _WIN32
// appeared in boost 1.91
#pragma warning( disable : 5032 ) // detected #pragma warning(push) with no corresponding #pragma warning(pop)

#pragma warning( push )
#pragma warning( disable : 4191 )
#pragma warning( disable : 4459 )
#pragma warning( disable : 4619 )
#pragma warning( disable : 4643 )
#pragma warning( disable : 5204 )
#pragma warning( disable : 5220 )
#pragma warning( disable : 5267 )
#include <boost/interprocess/allocators/allocator.hpp>
#include <boost/interprocess/managed_windows_shared_memory.hpp>
#include <boost/interprocess/smart_ptr/unique_ptr.hpp>
#pragma warning( pop )

#pragma warning( default : 5032 )

#include <functional>
#include <map>
#include <string>

namespace Interprocess
{

// Manages shared memory and its data. Enables control over notification mechanisms and error handling for process
// disruptions
class DATAMODELUTILS_CLASS SharedMemory
{
public:
    // Constructor: Initializes shared memory with a unique name across the operating system and sets up
    // synchronization data if it is a listener.
    DATAMODELUTILS_API SharedMemory( const std::string& name, bool isListener );
    DATAMODELUTILS_API ~SharedMemory();

    // Begins waiting for notifications such as notify() or stop()
    DATAMODELUTILS_API void wait( const std::function<void()>& readFunction );

    // Writes data to shared memory and notifies listeners. Allows listeners to send notifications.
    DATAMODELUTILS_API void notify( const std::function<void()>& writeFunction );

    // Stops the listening to notifications if it is configured as a listener
    DATAMODELUTILS_API void stop();
private:
    class Data;
    class ProcessData;
private:
    using ManagedSharedMemory = boost::interprocess::managed_windows_shared_memory;
    using Key = size_t;
    using ProcessDataUniquePtr = boost::interprocess::managed_unique_ptr<ProcessData, ManagedSharedMemory>::type;
    using Mapped = ProcessDataUniquePtr;
    using Value = std::pair<const Key, Mapped>;
    using SharedMemoryAllocator = boost::interprocess::allocator<Value, ManagedSharedMemory::segment_manager>;
    using Map = std::map<Key, Mapped, std::less<Key>, SharedMemoryAllocator>;
private:
    ProcessDataUniquePtr::pointer currentDataPtr();
private:
    ManagedSharedMemory sharedMemory_;
    Data* data_{ nullptr };
    Map* map_{ nullptr };
    bool stop_{ false };
    size_t currentId_{ 0 };
};

} // namespace Interprocess
#endif // _WIN32
