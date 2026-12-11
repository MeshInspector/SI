#pragma once

class VelocityVectorsWidget
{
public:
    void enable();
    void disable();
private:
    void makeArrowObjects_();
    void addTranslationArrow_( DataModel::Tooth& tooth, const MR::AffineXf3f& toothXf );
    void addRotationArrow_( DataModel::Tooth& tooth, const MR::AffineXf3f& toothXf );

    void removeArrowObjects_();

    boost::signals2::scoped_connection dataConnection_;
    DentalContainer<std::shared_ptr<MR::ObjectMesh>> translationArrows_;
    DentalContainer<std::shared_ptr<MR::ObjectMesh>> rotationArrows_;
};
