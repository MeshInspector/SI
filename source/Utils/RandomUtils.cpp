#include "RandomUtils.h"

#include <boost/uuid/uuid.hpp> // uuid class
#include <boost/uuid/uuid_generators.hpp> // generators
#include <boost/uuid/uuid_io.hpp> // streaming operators etc.

namespace Utils
{
namespace Random
{

std::string generateUuidStr()
{
    boost::uuids::uuid uuid = boost::uuids::random_generator()();
    return boost::uuids::to_string( uuid );
}

} // namespace Random
} // namespace Utils
