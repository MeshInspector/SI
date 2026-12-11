#ifdef _WIN32
#include "SharedMemory.h"

#pragma warning( push )
#pragma warning( disable : 4191 )
#pragma warning( disable : 4459 )
#pragma warning( disable : 4619 )
#pragma warning( disable : 4643 )
#pragma warning( disable : 5204 )
#pragma warning( disable : 5220 )
#pragma warning( disable : 5267 )
#include <boost/interprocess/sync/scoped_lock.hpp>
#include <boost/interprocess/sync/interprocess_condition.hpp>
#include <boost/interprocess/sync/interprocess_mutex.hpp>
#pragma warning( pop )

#ifndef BOOST_INTERPROCESS_FORCE_NATIVE_EMULATION
#error "Windows API is required for releasing mutex and semaphore resources during a process crash or forced stop."
#endif

namespace Interprocess
{

namespace
{

// This wrapper function checks if a call to lock within function() was unsuccessful due to an 'owner dead' error and
// retries locking. The function repeats the attempt until a successful lock is obtained or another exception is thrown.
template <typename T>
T wrapOwnerDeadError( const std::function<T()>& function )
{
    namespace bip = boost::interprocess;

    while ( true )
    {
        try
        {
            return function();
        }
        catch ( const bip::interprocess_exception& e )
        {
            Logs::error( "SharedMemory: Exception occurred during locking with error: {}", e.what() );
            if ( e.get_error_code() == bip::owner_dead_error )
            {
                Logs::error( "SharedMemory: Another process crashed before releasing the mutex; trying to lock again" );
                continue;
            }
            throw;
        }
    }
}

} // namespace

class SharedMemory::Data
{
public:
    using Mutex = boost::interprocess::interprocess_mutex;
    using Lock = boost::interprocess::scoped_lock<Mutex>;
public:
    [[nodiscard]] Lock makeLock();
public:
    Mutex mutex_;
    size_t listenersCounter_{ 0 };
};

auto SharedMemory::Data::makeLock() -> Lock
{
    return wrapOwnerDeadError<Lock>( [&] { return Lock( mutex_ ); } );
}

class SharedMemory::ProcessData
{
public:
    using Mutex = boost::interprocess::interprocess_mutex;
    using Condition = boost::interprocess::interprocess_condition;
    using Lock = boost::interprocess::scoped_lock<Mutex>;
public:
    explicit ProcessData( size_t id ) : id_( id ) {}
public:
    [[nodiscard]] Lock makeLock();
    void wait( Lock& lock, const std::function<bool()>& predicate );
public:
    size_t id_{ 0 };
    Mutex mutex_;
    Condition condition_;
    bool needToUpdate_{ false };
};

auto SharedMemory::ProcessData::makeLock() -> Lock
{
    return wrapOwnerDeadError<Lock>( [&] { return Lock( mutex_ ); } );
}

void SharedMemory::ProcessData::wait( Lock& lock, const std::function<bool()>& predicate )
{
    wrapOwnerDeadError<void>( [&] { condition_.wait( lock, predicate ); } );
}

SharedMemory::SharedMemory( const std::string& name, bool isListener )
{
    namespace bip = boost::interprocess;

    // Note: If there are significant changes in data structures or layout in shared memory, you should use different
    // names for different applications
    sharedMemory_ =
        bip::managed_windows_shared_memory( bip::open_or_create, name.c_str(), bip::mapped_region::get_page_size() );

    data_ = sharedMemory_.find_or_construct<Data>( bip::unique_instance )();

    SharedMemoryAllocator allocatorInstance( sharedMemory_.get_segment_manager() );
    map_ = sharedMemory_.find_or_construct<Map>( bip::unique_instance )( std::less<Key>(), allocatorInstance );

    if ( isListener )
    {
        const auto dataLock = data_->makeLock();
        if ( map_->find( data_->listenersCounter_ ) == map_->end() )
        {
            currentId_ = data_->listenersCounter_;
            auto processDataPtr = bip::make_managed_unique_ptr(
                sharedMemory_.construct<ProcessData>( bip::anonymous_instance )( currentId_ ), sharedMemory_ );
            map_->emplace( currentId_, std::move( processDataPtr ) );
            ++data_->listenersCounter_;
        }
    }
}

SharedMemory::~SharedMemory() = default;

void SharedMemory::wait( const std::function<void()>& readFunction )
{
    namespace bip = boost::interprocess;

    Logs::info( "SharedMemory: Starting to wait for notification" );
    while ( true )
    {
        auto processDataPtr = currentDataPtr();
        auto lock = processDataPtr->makeLock();
        Logs::info( "SharedMemory: Waiting for an update of the data" );
        processDataPtr->wait( lock, [&] { return processDataPtr->needToUpdate_ || stop_; } );
        if ( stop_ )
            break;
        processDataPtr->needToUpdate_ = false;
        Logs::info( "SharedMemory: Reading data" );
        readFunction();
    }
    Logs::info( "SharedMemory: Stopping wait for notification" );
}

void SharedMemory::notify( const std::function<void()>& writeFunction )
{
    namespace bip = boost::interprocess;

    Logs::info( "SharedMemory: Starting notification to other processes" );
    auto dataLock = data_->makeLock();
    Logs::info( "SharedMemory: Writing data" );
    writeFunction();
    for ( auto& [id, processDataUniquePtr] : *map_ )
    {
        auto processDataPtr = processDataUniquePtr.get();
        {
            auto lock = processDataPtr->makeLock();
            processDataPtr->needToUpdate_ = true;
        }
        Logs::info( "SharedMemory: Notifying process with ID {}", id );
        processDataPtr->condition_.notify_all();
    }
    Logs::info( "SharedMemory: Stopping notification to other processes" );
}

void SharedMemory::stop()
{
    auto processDataPtr = currentDataPtr();
    {
        auto lock = processDataPtr->makeLock();
        stop_ = true;
    }
    processDataPtr->condition_.notify_all();
}

auto SharedMemory::currentDataPtr() -> ProcessDataUniquePtr::pointer
{
    auto dataLock = data_->makeLock();
    auto iterator = map_->find( currentId_ );
    if ( iterator == map_->end() )
    {
        Logs::error( "SharedMemory: Cannot find related mutex and condition for process with ID {}", currentId_ );
        return nullptr;
    }
    return iterator->second.get();
}

} // namespace Interprocess
#endif // _WIN32
