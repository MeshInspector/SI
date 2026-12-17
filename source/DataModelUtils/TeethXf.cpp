#include "TeethXf.h"

#include "DataModel/CaseObjects.h"

namespace
{

TeethXf::Watching gWatching;

void sChangeCrownXf( const std::shared_ptr<DataModel::Tooth>& tooth, const MR::AffineXf3f& xf )
{
    const auto jawPair = DataModel::getJawPairFromChild( tooth );
    if ( const auto crown = DataModel::getCrown( jawPair, tooth->getToothID() ) )
        crown->setXf( xf );
}

} // namespace

namespace TeethXf
{

void setWatching( Watching watching )
{
    gWatching = std::move( watching );
}

DentalBitset setTeethXf(
    const DentalContainer<std::shared_ptr<DataModel::Tooth>>& teeth, const DentalContainer<MR::AffineXf3f>& transforms,
    const bool sendSignal )
{
    if ( gWatching.pause )
        gWatching.pause();

    const bool doTransformCrowns = MLHelpers::getConfig<bool, "technical.DoTransformCrownsAccordingToStages">();

    DentalBitset changedIdsXf;
    for ( const std::shared_ptr<DataModel::Tooth>& tooth : teeth )
    {
        const auto tid = tooth->getToothID();
        if ( transforms.index()[tid] )
        {
            const MR::AffineXf3f& xf = transforms[tid];
            if ( tooth->xf() != xf )
            {
                tooth->setXf( xf );
                changedIdsXf.insert( tid );

                if ( doTransformCrowns )
                    sChangeCrownXf( tooth, xf );
            }
        }
    }

    if ( gWatching.resume )
        gWatching.resume();

    if ( sendSignal && !changedIdsXf.empty() )
    {
        EventDataTeethChanged eventData{ changedIdsXf };
        DataModel::signal()( { Event::Type::TeethXfChanged, &eventData } );
    }
    return changedIdsXf;
}

} // namespace TeethXf
