#include "AttachmentsProblemsColoring.h"

#include "DefaultAppearance.h"

#include "DataModelUtils/AttachmentsCorrectness.h"

#include "DataModel/Attachment.h"
#include "DataModel/CaseObjects.h"

namespace AttachmentsProblemsColoring
{

bool isEnabled()
{
    return MLHelpers::getConfig<bool, "technical.Attachments.highlightProblemsInScene">();
}

void paint(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const std::vector<AttachmentsCorrectness::Problem>& problems )
{
    if ( !jawPair )
        return;

    std::set<DataModel::Attachment*> problemSet;
    for ( const auto& problem : problems )
    {
        if ( const auto att = problem.attachment.lock() )
            problemSet.insert( att.get() );
        if ( const auto att = problem.otherAttachment.lock() )
            problemSet.insert( att.get() );
    }

    const auto problemColor =
        MLHelpers::getConfig<MR::Color, "technical.VisualProperties.ObjectsColors.AttachmentTooClose">();
    for ( const auto& tooth : DataModel::getTeeth( jawPair ) )
    {
        for ( const auto& att : DataModel::getAttachments( tooth ) )
        {
            if ( !att )
                continue;
            if ( problemSet.count( att.get() ) )
                att->setFrontColor( problemColor, false );
            else
                att->setFrontColor( Coloring::attachmentColor( att->getVolumeModificationType() ), false );
        }
    }
}

} // namespace AttachmentsProblemsColoring
