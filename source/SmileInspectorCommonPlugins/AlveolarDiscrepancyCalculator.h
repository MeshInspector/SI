#pragma once

#include "exports.h"

// Calculates data on start,
// Listens for changes, but recalculations are done only on demand.
// No thread safety( with exception for static method that creates shared instance).
// It is responsibility of methods caller.
class AlveolarDiscrepancyCalculator
{
public:
    struct LandmarksPair
    {
        MR::Vector3f mesialPoint; // MIP landmark
        MR::Vector3f distalPoint; // DIP landmark
    };

    struct AlveolarData
    {
        DentalContainer<LandmarksPair> landmarksMapNoXf;
        std::map<ToothID, std::shared_ptr<LandmarksPair>> landmarksMap;
        std::vector<MR::Vector3f> pointsToCompareWith;

        float requiredLength = 0.f;
        float availableLength = 0.f;
        float delta = 0.f; // available - required
        std::string diagnosis;
        bool measured = false; // false for a jaw with too few teeth to measure: delta and diagnosis mean nothing then
    };

    AlveolarDiscrepancyCalculator();
    ~AlveolarDiscrepancyCalculator();

    // Currently not prohibited but recommended to take shared instance
    COREPLUGINS_API static std::shared_ptr<AlveolarDiscrepancyCalculator> getSharedCalculator();

    // We listen for changes.
    // Perform recalculations with this method.
    COREPLUGINS_API void processQueuedChanges();

    COREPLUGINS_API const std::map<JawType, AlveolarData>& getCalculatedData() const;
private:
    void reprojectRequiredPointsOntoPlane_();
    void calculateAvailablePoints_();
    void updateAlveolarData_();
    void collectLandmarks_();

    void calculateAndClassify_();
    void classify_();
    void reclassify_();

    std::map<std::string, std::pair<float, float>> limitsMap_;
    std::map<JawType, AlveolarData> alveolarDataMap_;

    std::atomic<bool> needUpdate_ = false;
    boost::signals2::scoped_connection dataConnection_;
};
