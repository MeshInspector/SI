#pragma once

#include "exports.h"

#include "DentalGeometry/AlveolarDiscrepancy.h"

// Alveolar discrepancy of the active setup at the stage on screen, for the plugins that show it: landmarks are
// collected once, the rest is recalculated on demand after teeth or jaws changed. The computation itself is
// AlveolarDiscrepancy (DentalGeometry). Not thread safe, but for getSharedCalculator
class AlveolarDiscrepancyCalculator
{
public:
    using LandmarksPair = AlveolarDiscrepancy::LandmarksPair;
    using AlveolarData = AlveolarDiscrepancy::AlveolarData;

    AlveolarDiscrepancyCalculator();
    ~AlveolarDiscrepancyCalculator();

    // Currently not prohibited but recommended to take shared instance
    COREPLUGINS_API static std::shared_ptr<AlveolarDiscrepancyCalculator> getSharedCalculator();

    // We listen for changes.
    // Perform recalculations with this method.
    COREPLUGINS_API void processQueuedChanges();

    COREPLUGINS_API const std::map<JawType, AlveolarData>& getCalculatedData() const;
private:
    void calculate_();

    AlveolarDiscrepancy::Data alveolarDataMap_;

    std::atomic<bool> needUpdate_ = false;
    boost::signals2::scoped_connection dataConnection_;
};
