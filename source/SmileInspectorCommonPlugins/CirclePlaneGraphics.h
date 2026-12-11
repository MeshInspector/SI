#pragma once

class CirclePlaneGraphics : public MR::Object
{
public:
    struct Params
    {
        struct Colors
        {
            MR::Color color;
            MR::Color borderColor;
        } colors;

        bool highlightBorder = false;
        float radius = 0;
        int pointsCount = 0;
    };
    CirclePlaneGraphics( const Params& params );
    virtual ~CirclePlaneGraphics() override;

    // Position is relative to parent.
    void setPosition( const MR::Vector3f& p, const MR::Vector3f& dir );

    bool isVisible() const;
    void setVisible( bool v );
    void setVisible( bool v, MR::ViewportMask viewportMask );
private:
    std::shared_ptr<MR::ObjectMesh> circleGfx_;
};
