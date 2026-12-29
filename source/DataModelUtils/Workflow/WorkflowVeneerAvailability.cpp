#include "WorkflowAvailability.h"
#include "WorkflowState.h"

#include "DataModelUtils/DataModelCheckers.h"

namespace
{

MR::Expected<void> checkVeneerOcclusalFacialSetup( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    // the same as ortodontical
    return Workflow::checkWorkflowTypeAvailable(
        Utils::CaseType::Orthodontical, WorkflowType::OcclusalFacialSetup, jawPair );
}
MR::Expected<void> checkVeneerArticulation( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    if ( const auto check = DataModel::checkJawScanExists( jawPair ); !check )
        return check;

    const auto checkUpperJawScan = DataModel::checkJawScanExists( jawPair, JawType::Upper );
    const auto checkLowerJawScan = DataModel::checkJawScanExists( jawPair, JawType::Lower );
    if ( checkUpperJawScan || checkLowerJawScan )
    {
        return DataModel::checkScansFacialOcclusalAdjusted( jawPair );
    }
    return !checkUpperJawScan ? checkUpperJawScan : checkLowerJawScan;
}
MR::Expected<void> checkVeneerSegmentation( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    // the same as ortodontical
    return Workflow::checkWorkflowTypeAvailable( Utils::CaseType::Orthodontical, WorkflowType::Segmentation, jawPair );
}
MR::Expected<void> checkVeneerMatchTeeth( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    const auto availableJaws = DataModel::getJawTypes( jawPair );
    for ( const auto jawType : availableJaws )
    {
        if ( const auto check = DataModel::checkCrownsExists( jawPair, jawType ); !check )
            return check;

        if ( const auto check = DataModel::checkCrownsForGeneratingVeneers( jawPair, jawType ); !check )
            return check;
    }
    return {};
}
MR::Expected<void> checkVeneerTrimLine( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    const auto availableJaws = DataModel::getJawTypes( jawPair );
    for ( const auto jawType : availableJaws )
    {
        if ( const auto check = DataModel::checkJawScanExists( jawPair, jawType ); !check )
            return check;

        if ( const auto check = DataModel::checkCrownsExists( jawPair, jawType ); !check )
            return check;

        if ( const auto check = DataModel::checkTeethExists( jawPair, jawType ); !check )
            return check;

        if ( const auto check = DataModel::checkTeethForGeneratingVeneers( jawPair, jawType ); !check )
            return check;
    }
    return {};
}
MR::Expected<void> checkVeneerGenerator( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    if ( const auto checkTrimLine = checkVeneerTrimLine( jawPair ); !checkTrimLine )
        return checkTrimLine;

    const auto availableJaws = DataModel::getJawTypes( jawPair );
    for ( const auto jawType : availableJaws )
    {
        if ( const auto jawScan = DataModel::getJawScan( jawPair, jawType ) )
        {
            const auto& savedTrimline = jawScan->getTrimLine();
            if ( savedTrimline.empty() )
            {
                return MR::unexpected(
                    fmt::format( "Jaw Scan {} has no veneer trim line determined", toString( jawType ) ) );
            }
        }
    }
    return {};
}
MR::Expected<void> checkVeneerExport( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    if ( const auto check = DataModel::checkTeethExists( jawPair ); !check )
        return check;

    for ( const auto jawType : DataModel::getJawTypes( jawPair ) )
    {
        if ( const auto check = DataModel::checkVeneerExists( jawPair, jawType ); !check )
            return check;
    }
    return {};
}

} // namespace

extern MR::Expected<void> checkWorkflowVeneerTypeAvailableImpl(
    const WorkflowType workFlowType, const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    switch ( workFlowType )
    {
    case WorkflowType::OcclusalFacialSetup:
        return checkVeneerOcclusalFacialSetup( jawPair );
    case WorkflowType::Articulation:
        return checkVeneerArticulation( jawPair );
    case WorkflowType::Segmentation:
        return checkVeneerSegmentation( jawPair );
    case WorkflowType::MatchTeeth:
        return checkVeneerMatchTeeth( jawPair );
    case WorkflowType::VeneerTrimLine:
        return checkVeneerTrimLine( jawPair );
    case WorkflowType::VeneerGenerator:
        return checkVeneerGenerator( jawPair );
    case WorkflowType::VeneerExport:
        return checkVeneerExport( jawPair );
    default:
        return {};
    };
}
