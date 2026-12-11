#pragma once

#include "DataModel/JawPair.h"

#include <memory>

namespace EmbeddedViewerBridge
{

void notifySetupStatusChanged(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const DataModel::RevisionStatus oldStatus,
    const std::string& revisionComment = {} );
void notifyEditModeEntered();
void notifyEditModeExited();
void notifyRevisionSaved( const std::shared_ptr<DataModel::JawPair>& jawPair );

} // namespace EmbeddedViewerBridge
