#pragma once

#include "MRViewer/MRRibbonMenuItem.h"

// Main-menu ribbon buttons for AI CBCT segmentation; both delegate to AICBCTSegmentationManager.

class CreateAICBCTSegmentationTaskItem : public MR::RibbonMenuItem
{
public:
    CreateAICBCTSegmentationTaskItem();
    virtual bool action() override;
    virtual std::string isAvailable( const std::vector<std::shared_ptr<const MR::Object>>& objs ) const override;
};

class TakeAICBCTSegmentationResultsItem : public MR::RibbonMenuItem
{
public:
    TakeAICBCTSegmentationResultsItem();
    virtual bool action() override;
    virtual std::string isAvailable( const std::vector<std::shared_ptr<const MR::Object>>& objs ) const override;
};
