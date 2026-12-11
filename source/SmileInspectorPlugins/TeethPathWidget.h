#pragma once

class TeethPathWidget
{
public:
    void enable();
    void disable();
private:
    void removePath_();
    void removePositions_();

    void makePath_();
    void makePositions_();

    boost::signals2::scoped_connection dataConnection_;
    DentalContainer<std::shared_ptr<MR::ObjectLines>> teethPath_;
    DentalContainer<std::shared_ptr<MR::ObjectPoints>> teethPositions_;
};
