#include "PrintableMatrix.h"

#include "MRMesh/MRObjectFactory.h"

namespace DataModel
{

MR_ADD_CLASS_FACTORY( PrintableMatrix )

PrintableMatrix::PrintableMatrix()
{
    setLocked( true );
}

std::shared_ptr<MR::Object> PrintableMatrix::clone() const
{
    auto res = std::make_shared<PrintableMatrix>( ProtectedStruct{}, *this );
    if ( data_.mesh )
        res->setMesh_( std::make_shared<MR::Mesh>( *data_.mesh ) );
    return res;
};

std::shared_ptr<MR::Object> PrintableMatrix::shallowClone() const
{
    auto res = std::make_shared<PrintableMatrix>( ProtectedStruct{}, *this );
    (void)res->setSharedModel_( *this );
    return res;
}

} // namespace DataModel
