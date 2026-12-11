#pragma once

class Processor
{
public:
    Processor( const std::string& name );
    virtual ~Processor() = default;

    const std::string& name() const { return name_; }
    virtual void setUpdateCallback( const std::function<void()> callback );
    virtual Json::Value action( const Json::Value& ) = 0;
    Json::Value getState() const;
protected:
    virtual void getState_( Json::Value& ) const = 0;

    void notifyChanges() const;
private:
    const std::string name_;
    std::function<void()> updateCallback_;
};
