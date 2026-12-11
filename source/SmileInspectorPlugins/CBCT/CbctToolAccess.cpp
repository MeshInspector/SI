#include "CbctToolAccess.h"

#include "../CBCTDataLoader.h"

#include "DataModelUtils/DataModelCheckers.h"

#include "DataModel/DataModelUtils.h"

#include "MRMesh/MRObjectsAccess.h"
#include "MRMesh/MRSceneRoot.h"
#include "MRVoxels/MRObjectVoxels.h"

namespace CbctTools
{

std::string unavailableReason()
{
    if ( const auto caseEditable = DataModel::checkCaseOpenedAndEditable(); !caseEditable )
        return caseEditable.error();
    if ( const auto scanAvailable = CBCTDataLoader::checkCBCTScanAvailable( DataModel::getActiveJawPair() );
         !scanAvailable )
        return scanAvailable.error();
    return {};
}

void selectFirstVolume()
{
    if ( const auto obj =
             MR::getDepthFirstObject<MR::ObjectVoxels>( &MR::SceneRoot::get(), MR::ObjectSelectivityType::Selectable ) )
        obj->select( true );
}

} // namespace CbctTools
