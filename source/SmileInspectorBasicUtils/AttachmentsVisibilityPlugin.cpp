#include "AttachmentsVisibilityPlugin.h"

#include "AppUtils.h"
#include "VisibilityUtils.h"

#include "DataModel/Attachment.h"

void AttachmentsVisibilityPlugin::init( MR::Viewer* viewer_ )
{
    MR::ViewerPlugin::init( viewer_ );
    connect( viewer_ );
}

void AttachmentsVisibilityPlugin::shutdown()
{
    disconnect();
}

void AttachmentsVisibilityPlugin::preDraw_()
{
    const auto& jawPair = DataModel::getActiveJawPair();
    const int currentStage = AppUtils::getCurrentStage();
    const bool switchedOn = Visibility::areAttachmentsVisible( jawPair );
    for ( const auto& tooth : DataModel::getTeethPresented( jawPair, currentStage ) )
    {
        const auto attachments = DataModel::getAttachments( tooth );
        for ( const auto& attachment : attachments )
        {
            attachment->setVisible( switchedOn && attachment->isAvailableOnStage( currentStage ) );
        }
    }
}

MRVIEWER_PLUGIN_REGISTRATION( AttachmentsVisibilityPlugin )
