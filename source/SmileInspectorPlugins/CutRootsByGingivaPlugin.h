#pragma once

#include "MRMesh/MRExpected.h"
#include "MRViewer/MRRibbonMenuItem.h"

#include <functional>

// Ribbon action reshaping teeth roots so that they stay under the gingiva on every stage.
class CutRootsByGingivaPlugin : public MR::RibbonMenuItem
{
public:
    CutRootsByGingivaPlugin();
    virtual bool action() override;
    virtual std::string isAvailable( const std::vector<std::shared_ptr<const MR::Object>>& objs ) const override;

    // The same job as the ribbon button does; onFinished runs on the GUI thread and reports whether the roots
    // are reshaped: an error means the job failed or was canceled and the teeth are left as they were.
    static void order( std::function<void( const MR::Expected<void>& result )> onFinished = {} );
};
