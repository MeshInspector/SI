#pragma once
#include "exports.h"

// The teeth of the event a gingiva has to follow: moved, remeshed, cut anew, appeared or gone on the active stage.
BASICUTILS_API DentalBitset collectTeethGingivaFollows(
    const Event& event, const std::shared_ptr<DataModel::JawPair>& jawPair, const DataModel::ExactToothType toothType );
