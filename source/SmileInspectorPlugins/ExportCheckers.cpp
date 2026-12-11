#include "ExportCheckers.h"

#include "DentalGeometry/CaseExport.h"
#include "DentalGeometry/TeethContacts.h"

#include "DataModel/TeethContact.h"

struct TeethIntersectionsChecker : public iExportChecker
{
    virtual ~TeethIntersectionsChecker() = default;
    virtual std::string name() override final { return "TeethIntersections"; }
    virtual std::optional<Violation> run() override final;
};

std::optional<iExportChecker::Violation> TeethIntersectionsChecker::run()
{
    iExportChecker::Violation violation;
    violation.critical = false;
    const auto jawPair = DataModel::getActiveJawPair();
    for ( int stageIndex = DataModel::StageController::instance().getInitial().index;
          stageIndex <= DataModel::StageController::instance().getFinal().index; ++stageIndex )
    {
        // Only teeth/pontics present on this stage can intersect on it.
        const auto teeth = CaseExport::getTeethPresentedForExport( jawPair, stageIndex );
        DentalContainer<MR::AffineXf3f> transforms;
        for ( const auto& tooth : teeth )
        {
            transforms[tooth.id()] = DataModel::calcToothStageTransform( *tooth, stageIndex );
        }
        const auto teethContacts = TeethContacts::calculateTeethContacts(
            teeth, transforms, TeethContacts::ContactMeasurer::onStage( *jawPair, stageIndex ) );
        for ( const auto& toothContactIt : teethContacts )
        {
            const auto& toothContact = *toothContactIt;
            if ( !toothContact )
            {
                continue;
            }
            if ( toothContact->distance < 0.0f )
            {
                if ( !violation.description.empty() )
                {
                    violation.description += '\n';
                }
                violation.description += "Intersection " + std::to_string( toothContact->distance ) +
                    " of teeth: " + toString( toothContact->toothPair.toothId ) + " and " +
                    toString( toothContact->toothPair.nextToothId ) + " on stage " + std::to_string( stageIndex );
                violation.points.push_back( toothContact->a.point );
                violation.points.push_back( toothContact->b.point );
            }
        }
    }
    return violation.description.empty() ? std::optional<iExportChecker::Violation>() : violation;
}

std::shared_ptr<iExportChecker> makeChecker( const std::string& name )
{
    if ( name == TeethIntersectionsChecker().name() )
    {
        return std::make_shared<TeethIntersectionsChecker>();
    }
    return {};
}
