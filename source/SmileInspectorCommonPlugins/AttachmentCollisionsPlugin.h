#pragma once

#include "SmileBasePlugin.h"

template <typename T>
struct UnorderedPair
{
    T a;
    T b;
    bool operator==( const UnorderedPair& other ) const
    {
        return ( a == other.a && b == other.b ) || ( a == other.b && b == other.a );
    }
};

struct Attach2ToothCollidePair
{
    std::shared_ptr<DataModel::Attachment> attach;
    std::shared_ptr<DataModel::Tooth> tooth;
    bool operator==( const Attach2ToothCollidePair& other ) const = default;
};

namespace std
{
// partial specialization
template <typename T>
struct hash<UnorderedPair<T>>
{
    size_t operator()( const UnorderedPair<T>& p ) const
    {
        size_t h1 = std::hash<T>()( p.a );
        size_t h2 = std::hash<T>()( p.b );
        return h1 ^ h2; // must be symmetric for given type
    };
};

template <>
struct hash<Attach2ToothCollidePair>
{
    size_t operator()( const Attach2ToothCollidePair& p ) const
    {
        size_t h1 = std::hash<std::shared_ptr<DataModel::Tooth>>()( p.tooth );
        size_t h2 = std::hash<std::shared_ptr<DataModel::Attachment>>()( p.attach );
        return h1 ^ ( h2 << 1 ); // quite common variant
    };
};
} // namespace std

class AttachmentCollisionsPlugin : public SmileListenerPlugin<MR::PreDrawListener>
{
public:
    using AttachUnorderedPair = UnorderedPair<std::shared_ptr<DataModel::Attachment>>;

    AttachmentCollisionsPlugin();
    virtual ~AttachmentCollisionsPlugin();
    static AttachmentCollisionsPlugin* instance();
private:
    struct CollidePairs
    {
        std::vector<Attach2ToothCollidePair> attach2ToothPairs;
        std::unordered_set<AttachUnorderedPair> attachmentsPairs;
    };

    CollidePairs collectAllCollidePairesToTest_() const;

    virtual bool onSmilePluginEnable_() override;
    virtual bool onSmilePluginDisable_() override;
    virtual bool blocking() const override { return false; }
    // disable showing dialog from base class
    virtual void drawDialog( ImGuiContext* ) override {}

    virtual void preDraw_() override;

    virtual void visibilityOnEnable_() override {}
    virtual void visibilityOnDisable_() override {}
    virtual void viewportOnEnable_() override {}
    virtual void viewportOnDisable_() override {}
    virtual void selectionOnEnable_() override {}
    virtual void selectionOnDisable_() override {}
    virtual void clearHistoryOnDisable_() override {}

    virtual void connectDataOnEnable_() override;
    virtual void disconnectDataOnDisable_() override;

    std::unordered_map<AttachUnorderedPair, std::shared_ptr<MR::ObjectLines>> attach2AttachCollisionsGfx_;
    std::unordered_map<Attach2ToothCollidePair, std::shared_ptr<MR::ObjectLines>> attach2ToothCollisionsGfx_;

    boost::signals2::scoped_connection dataConnection_;
    void findCollisions_( const std::vector<Attach2ToothCollidePair> attach2ToothPairs );
    void findCollisions_( std::unordered_set<AttachUnorderedPair> attachmentsPairs );
    void clearAllCollisionsGfx_();

    // To update in predraw!
    DentalBitset teethChangedBS_;
    std::vector<std::shared_ptr<DataModel::Attachment>> attachmentsChanged_;
    void updateCollisionsGfxVisibility_();
};
