#pragma once

class Processor;
class RemoteController : public MR::MultiListener<MR::PostDrawListener>
{
public:
    static RemoteController& instance();
    ~RemoteController();

    void registerProcessor( Processor* processor );
    std::vector<std::string> availableProcessors() const;
    Json::Value availableProcessorsJson() const;

    Json::Value setUpdateListener( std::function<void( std::vector<std::string> )> callback );

    Json::Value getState( const std::string& processor );
    Json::Value action( const std::string& json );
private:
    RemoteController() = default;

    virtual void postDraw_() override;

    Processor* findProcessor_( const std::string& processorName ) const;

    std::map<std::string, Processor*> processors_;

    std::function<void( std::vector<std::string> )> callback_ = nullptr;
    std::map<std::string, bool> processorStatesChanged_;

    bool initialized_ = false;
};
