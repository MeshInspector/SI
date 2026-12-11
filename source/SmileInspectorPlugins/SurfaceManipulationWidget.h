#pragma once

#include "SmileInspectorCommonPlugins/HistoryActions.h"

#include "MRViewer/MRSurfaceManipulationWidget.h"

class SurfaceManipulationWidget : public MR::SurfaceManipulationWidget
{
public:
    bool onMouseMove( int x, int y );
    /// Set widget settings. Special method to increase force by disabling clamping relax force value
    void setSettings( const Settings& settings );
protected:
    virtual void appendMeshDataChangeHistory_(
        MR::ObjectMeshData&& newMeshData, const MR::FaceBitSet& newFaces ) override;
    virtual bool checkModifiers_( int modifier ) const override;

    virtual bool onMouseDown_( MR::Viewer::MouseButton button, int ) override;
    virtual bool onMouseUp_( MR::Viewer::MouseButton button, int ) override;
private:
    std::shared_ptr<MR::ScopeHistory> scopeHistory_;
    std::shared_ptr<SI::HistoryActions::PonticStagesChanged> ponticsAction_;
    void clearHistory_();
};
