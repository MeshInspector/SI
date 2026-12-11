#pragma once

#include "DataModelUtils/TaskManager.h"

#include "MRViewer/MRViewerPlugin.h"

class TaskStatus
{
public:
    void draw();
private:
    void drawTask_(
        const TaskManager::TaskInfo& task, const int index, ImVec2& currentPos, const float width, const float height );
    void drawActivityButton_( const TaskManager::TaskState state );

    static ImU32 getTaskStateColor( const TaskManager::TaskState state );
    static std::string getTaskStateText( const TaskManager::TaskState state );

    bool drawTasks_ = false;
};

class TaskStatusPlugin : public MR::ViewerPlugin, public MR::MultiListener<MR::PreDrawListener>
{
public:
    TaskStatusPlugin();
    virtual ~TaskStatusPlugin() override;

    static TaskStatusPlugin* instance();
private:
    virtual void init( MR::Viewer* viewer_ ) override;
    virtual void shutdown() override;

    virtual void preDraw_() override;

    TaskStatus taskStatus_;
};
