#pragma once
#include "exports.h"

class InitialFinal
{
public:
    enum class ViewportsType
    {
        Single,
        Vertical,
        Horizontal,
    };

    PATIENTVIEWERPLUGINS_API static InitialFinal& instance();

    PATIENTVIEWERPLUGINS_API bool enable();
    PATIENTVIEWERPLUGINS_API bool disable();
    bool isEnabled() const { return enabled_; }
    ViewportsType getViewportsType() const { return viewportsType_; }
    PATIENTVIEWERPLUGINS_API void switchType( const ViewportsType type );
private:
    InitialFinal() = default;

    void calculateInitGingiva_();

    bool enabled_ = false;
    ViewportsType viewportsType_ = ViewportsType::Single;
    std::shared_ptr<MR::Object> initGingivaUpper_;
    std::shared_ptr<MR::Object> initGingivaLower_;
};
