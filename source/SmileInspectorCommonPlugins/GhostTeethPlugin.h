#pragma once

#include "exports.h"

#include "SmileBasePlugin.h"

class GhostTeethPlugin : public SmileBasePlugin
{
public:
    GhostTeethPlugin();
    virtual ~GhostTeethPlugin();

    COREPLUGINS_API static GhostTeethPlugin* instance();
private:
    virtual bool blocking() const override { return false; }

    virtual std::string disableReason_() const override;
    virtual bool onSmilePluginEnable_() override;
    virtual bool onSmilePluginDisable_() override;
    virtual void connectDataOnEnable_() override;
    virtual void disconnectDataOnDisable_() override;
    virtual void visibilityOnEnable_() override {}
    virtual void visibilityOnDisable_() override {}
    virtual void viewportOnEnable_() override {}
    virtual void viewportOnDisable_() override {}
    virtual void selectionOnEnable_() override {}
    virtual void selectionOnDisable_() override {}
    virtual void clearHistoryOnDisable_() override {}

    // disable showing dialog from base class
    virtual void drawDialog( ImGuiContext* ) override {}

    void createData_();
    void deleteData_();
    void updateData_( const DentalBitset& changedIds );

    std::shared_ptr<DataModel::JawPair> jawPair_;

    std::shared_ptr<MR::Object> ghostTeethUpper_;
    std::shared_ptr<MR::Object> ghostTeethLower_;

    DentalContainer<std::shared_ptr<MR::ObjectMesh>> ghostTeeth_;
    boost::signals2::scoped_connection dataConnection_;
};
