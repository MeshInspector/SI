#pragma once

namespace RevisionStatus
{

void approve( const std::shared_ptr<DataModel::JawPair>& jawPair );
void reject( const std::shared_ptr<DataModel::JawPair>& jawPair );

} // namespace RevisionStatus
