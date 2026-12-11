#pragma once

struct iExportChecker
{
    struct Violation
    {
        bool critical = false;
        std::string description;
        std::vector<MR::Vector3f> points;
    };

    virtual ~iExportChecker() = default;
    virtual std::string name() = 0;
    virtual std::optional<Violation> run() = 0;
};

std::shared_ptr<iExportChecker> makeChecker( const std::string& name );
