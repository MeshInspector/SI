#pragma once
#include "exports.h"

#include "DataModel/GingivaBaseSettings.h"
#include "DataModel/JawType.h"

#include <memory>
#include <vector>

namespace DataModel
{
class JawPair;
} // namespace DataModel

// A live edit of a jaw's gingiva base, and the base it started from.
struct GingivaBaseEdit
{
    JawType jawType = JawType::Unknown;
    DataModel::GingivaBaseSettings baseBeforeEdit;
};

// The base of each jaw's gingiva, both models: edited live, committed once the control is let go.
class GingivaBaseEditor
{
public:
    COREPLUGINS_API void draw( const std::shared_ptr<DataModel::JawPair>& jawPair );
    // Keeps the base the jaw had before a live edit made by another control, for the commit.
    COREPLUGINS_API void recordEdit(
        const std::shared_ptr<DataModel::JawPair>& jawPair, JawType jawType,
        const DataModel::GingivaBaseSettings& baseBeforeEdit );
    // Commits the edits once no control is held; called on every frame, the editor drawn or not. True if it did.
    COREPLUGINS_API bool commitReleasedEdits();
    // Commits every edit still pending, as when the editor closes.
    COREPLUGINS_API void commitPendingEdits();
private:
    std::weak_ptr<DataModel::JawPair> pendingJawPair_;
    std::vector<GingivaBaseEdit> pendingEdits_;
};

// Records the edits and stands the real gingivas on the new base; a wall that cannot stand gets its old base back.
COREPLUGINS_API void commitGingivaBaseEdits(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const std::vector<GingivaBaseEdit>& edits );
