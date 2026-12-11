#include "Validating.h"

#include "DataModelUtils.h"
#include "FakeGingiva.h"
#include "Jaw.h"
#include "JawPair.h"

// #pragma optimize( "", off )

namespace
{

// A jaw used to write its articulation whatever happened, so a case saved then reads as articulated even
// when it never was. A pair with neither crowns nor directions cannot have been: the service refuses to
// articulate without an occlusal direction, and the dialog does not open without one either
bool sResetArticulationNeverDone( DataModel::Case* caseInst )
{
    for ( const auto& jawPair : caseInst->getJawPairs() )
    {
        if ( !jawPair || DataModel::hasCrowns( jawPair ) )
            continue;
        if ( jawPair->getGlobalOcclusalDirection() && jawPair->getGlobalFacialDirection() )
            continue;

        for ( const auto jawType : DataModel::getJawTypes( jawPair ) )
        {
            if ( const auto jaw = DataModel::getJaw( jawPair, jawType ) )
                jaw->resetArticulation();
        }
    }
    return true;
}

bool sRemoveWrongFakeGingivas( DataModel::Case* caseInst )
{
    // Get all objects in tree (excluding root)
    std::vector<std::shared_ptr<MR::Object>> toRemove;

    for ( const auto& jawPair : caseInst->getJawPairs() )
    {
        for ( const auto jawType : { JawType::Upper, JawType::Lower } )
        {
            if ( const auto jaw = DataModel::getJaw( jawPair, jawType ) )
            {
                for ( const auto& obj : jaw->children() )
                {
                    if ( !obj )
                        continue;

                    // 1) Object name must be exactly "Fake Gingiva"
                    if ( obj->name() != "Fake gingiva" )
                        continue;

                    // 2) Object type must NOT be FakeGingiva
                    if ( std::dynamic_pointer_cast<DataModel::FakeGingiva>( obj ) )
                        continue;

                    toRemove.push_back( obj );
                }
            }
        }
    }

    // Remove objects after traversal
    for ( auto obj : toRemove )
    {
        obj->detachFromParent();
    }
    return true;
}

bool sMoveGingivaBaseToJaws( DataModel::Case* caseInst )
{
    for ( const auto& jawPair : caseInst->getJawPairs() )
        for ( const auto jawType : DataModel::getJawTypes( jawPair ) )
            DataModel::takeDeprecatedGingivaBase( jawPair, jawType );
    return true;
}

using ValidateMethod = std::function<bool( DataModel::Case*, int )>;
static std::vector<ValidateMethod> validateMethods = {
    // upgrade from version 0 to 1
    // version 0 is skipped. Do nothing
    []( DataModel::Case* /*caseInst*/, int /*version*/ ) -> bool { return true; },

    // upgrade from version 1 to 2
    // Update Gingiva representations. Gingiva no longer a independent object. It's an interface. So all old ( v<1 )
    // will incorrectly deserialized, due to  "Gingiva" type not resolved yet and object is deserialized as ObjectMesh.
    []( DataModel::Case* caseInst, int /*version*/ ) -> bool { return sRemoveWrongFakeGingivas( caseInst ); },

    // upgrade from version 2 to 3
    // version 2 is skipped. Do nothing
    []( DataModel::Case* /*caseInst*/, int /*version*/ ) -> bool { return true; },

    // upgrade from version 3 to 4
    // version 3 is skipped. Do nothing
    []( DataModel::Case* /*caseInst*/, int /*version*/ ) -> bool { return true; },

    // upgrade from version 4 to 5
    // A staging key point records its origin; one saved before the field carries none and reads as Unknown, which
    // is what an algorithm leaves alone anyway - the same as a point placed by hand. An attachment likewise records
    // the activator that placed it, and one saved before carries none, as a hand-placed one does. Nothing to do
    // for either. The articulation of a jaw did need doing: it became optional and is now what says the step is
    // done, while a case of this version carries it whether or not anyone articulated anything.
    []( DataModel::Case* caseInst, int /*version*/ ) -> bool { return sResetArticulationNeverDone( caseInst ); },

    // upgrade from version 5 to 6: a jaw saved before the gingiva type reads as the fake gingiva, which it is
    []( DataModel::Case* /*caseInst*/, int /*version*/ ) -> bool { return true; },

    // upgrade from version 6 to 7: a fake gingiva saved before the margin corner softness reads it as none, that is 0
    []( DataModel::Case* /*caseInst*/, int /*version*/ ) -> bool { return true; },

    // upgrade from version 7 to 8: the jaw takes the gingiva base from the fake gingiva's params
    []( DataModel::Case* caseInst, int /*version*/ ) -> bool { return sMoveGingivaBaseToJaws( caseInst ); },

    // upgrade from version 8 to 9: what changed is read the old way while the case is read, so nothing is left to do
    []( DataModel::Case* /*caseInst*/, int /*version*/ ) -> bool { return true; },
};

} // namespace

namespace DataModel
{

namespace Validating
{

bool validateDataModel( Case* caseInst, const int storedVersion )
{
    for ( auto currVersion = storedVersion; currVersion < DataModel::getCurrentDataModelVersion(); ++currVersion )
    {
        // The table is indexed by the version being left behind, so it grows with every bump of the
        // current one. Saying so beats walking off the end of it.
        if ( currVersion < 0 || size_t( currVersion ) >= validateMethods.size() )
        {
            Logs::error(
                "No upgrade from case version {} is known: {} of them are, the application is at {}.", currVersion,
                validateMethods.size(), DataModel::getCurrentDataModelVersion() );
            return false;
        }

        if ( validateMethods[currVersion]( caseInst, currVersion ) == false )
        {
            Logs::error( "Unable to upgrade case version up to {}.", currVersion + 1 );
            return false;
        }
    }
    return true;
}

} // namespace Validating

} // namespace DataModel
