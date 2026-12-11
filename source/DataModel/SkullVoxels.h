#pragma once

#include "Case.h"
#include "CBCTSource.h"

#include "MRVoxels/MRObjectVoxels.h"

namespace DataModel
{

// Simple wrapper, serialization is disabled because data is huge.
// We may want another data only object that contains some data to serialize.
class SkullVoxels : public MR::ObjectVoxels, public SerializationPreventer
{
public:
    SkullVoxels();

    // the data the skull was read from; it is what tells two skulls apart, since the skull itself is not saved
    const CBCTSource& getSource() const { return source_; }
    void setSource( CBCTSource source ) { source_ = std::move( source ); }
private:
    CBCTSource source_;
};

} // namespace DataModel
