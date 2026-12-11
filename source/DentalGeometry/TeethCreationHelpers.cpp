#include "TeethCreationHelpers.h"

namespace DentalUtils
{

// try to setup first approximation of tooth localBasis (occlusial and buccal directions).
// Use Jaw occlusial direction as occlusion and direction from jaw center to tooth bounding box center as buccal.
void setupDefaultToothBasis(
    std::shared_ptr<DataModel::JawPair> jp, std::shared_ptr<DataModel::Tooth> t, bool force /*= false*/ )
{
    if ( jp && t )
    {
        if ( force || ( t->getOcclusalDirection() == MR::Vector3f() ) )
        {
            // TODO replace next line to occlusalDir = DataModel::getJawOcclusalDirectionLocal( jp,
            // t->getToothID().jawType() ); --- after fix bug with reading O/F from config.
            auto occlusalDir = ( t->getToothID().jawType() == JawType::Lower )
                ? jp->getGlobalOcclusalDirection().value()
                : -jp->getGlobalOcclusalDirection().value();
            auto center = t->meshPtr()->getBoundingBox().center();
            MR::Vector3f jawCenter;
            auto occlusalPlane = MR::Plane3f::fromDirAndPt( occlusalDir, { 0, 0, 0 } );
            auto buccalDir = ( occlusalPlane.project( center ) - occlusalPlane.project( jawCenter ) ).normalized();
            t->setBuccalDirection( buccalDir );
            t->setOcclusalDirection( occlusalDir );
            t->setOrigin( center );
            Logs::trace(
                "Setup o/b direction to tooth fdi: {} as ocl: {} buc: {}", t->getToothID().fdi(),
                MLHelpers::JsonReflection::serializeObject( occlusalDir ).toStyledString(),
                MLHelpers::JsonReflection::serializeObject( buccalDir ).toStyledString() );
        }
        else
        {
            Logs::trace( "Setup o/b direction for tooth fdi: {} already setup", t->getToothID().fdi() );
        }
    }
}

} // namespace DentalUtils
