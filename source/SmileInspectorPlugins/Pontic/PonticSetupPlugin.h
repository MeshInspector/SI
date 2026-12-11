#pragma once

#include "PonticSetupPluginHistoryAction.h"

#include "SmileInspectorCommonPlugins/SmileBasePlugin.h"

#include "DataModelUtils/LibrariesTeethManager.h"

class PonticSetupPlugin : public SmileBasePlugin
{
public:
    PonticSetupPlugin();
    virtual ~PonticSetupPlugin();
    static PonticSetupPlugin* instance();
private:
    virtual void init( MR::Viewer* _viewer ) override;
    virtual void shutdown() override;
    virtual void onPluginEnable_() override;
    virtual void onPluginDisable_() override;

    virtual std::string disableReason_() const override;
    virtual bool onSmilePluginEnable_() override;
    virtual bool onSmilePluginDisable_() override;
    virtual bool blocking() const override { return false; }

    void createDialogStyle_() override;

    virtual void visibilityOnEnable_() override;
    virtual void visibilityOnDisable_() override {}
    virtual void viewportOnEnable_() override {}
    virtual void viewportOnDisable_() override {}

    virtual void drawDialogContent_( ImGuiContext* ) override;

    void updateComboLists_();

    void onStartPositioning_();
    void onStopPositioning_();

    void onObjectMoved_( DataModel::Tooth* modifiedObject );

    std::shared_ptr<DataModel::Pontic> checkIfPickedObjectIsPontic_( const std::shared_ptr<MR::VisualObject>& obj );

    std::vector<Libraries::LibrariesTeeth::LibraryFileInfo> availableLibrariesForCurrentCase_;
    int usedLibraryIndex_ = -1;

    bool showDebug_ = false;

    std::shared_ptr<DataModel::Pontic> pontic_; // Pontic
    int toothIdx_ = 0;
    int toothAssignIdx_ = 0;
    std::vector<ToothID> libraryToothIds_, assignableToothIds_;
    std::vector<std::string> startStageComboList_, stopStageComboList_;
    std::vector<ToothID> leftNeiToothIDList_, rightNeiToothIDList_;
    void addHistory_();
    void load_();
    void deletePontic_( const std::shared_ptr<DataModel::Pontic>& pontic );
    void askToDeletePontic_( const std::shared_ptr<DataModel::Pontic>& pontic );

    void drawPonticsTable_();
    void drawPonticRow_( const std::shared_ptr<DataModel::Pontic>& pontic, const std::string& deletionBlockReason );
    void selectPontic_( const std::shared_ptr<DataModel::Pontic>& pontic );
    void pickPonticAwaitingCompass_();
    bool scrollToSelectedRow_ = false;
    // picked by the compass once it is on: a closing enemy may turn it on frames after the row was clicked
    std::weak_ptr<DataModel::Pontic> ponticAwaitingCompass_;

    int registeredCompassObject_ = -1;
    bool replaceTheTooth_ = false;

    boost::signals2::scoped_connection compassConnection_;

    friend class AddPontic;
    friend class RemovePontic;
    int leftNeighborIdUIIdx_ = 0;
    int rightNeighborIdUIIdx_ = 0;
    int stageStartUIIdx_ = 0;
    int stageEndUIIdx_ = 1;
    int stageStart_ = 0;
    int stageEnd_ = 1;
    // Activation itself does not change the data model, so sendSignal is true only where the pontic
    // data really changed and the rest of the app has to react.
    void onActivatePontic_( bool sendSignal );
    void verifyNeighboursOnPresenceChanged_();
    void updatePonticPositioning_();
    void findBestPrevCandidateAndUpdate_();
    void findBestNextCandidateAndUpdate_();
};
