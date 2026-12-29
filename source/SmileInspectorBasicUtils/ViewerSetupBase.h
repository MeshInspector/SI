#pragma once
#include "exports.h"

#include "MRViewer/MRSetupViewer.h"

namespace AppUtils
{

// Base of every application's viewer setup: making it installs loop of window as loop of main thread
// (Threading::installMainLoop) and MR::Locale as translator (Utils::installTranslator), so that DataModelUtils posts to
// window and translates without knowing MRViewer
class ViewerSetupBase : virtual public MR::ViewerSetup
{
public:
    BASICUTILS_API ViewerSetupBase();
    ViewerSetupBase( const ViewerSetupBase& ) = default;
    ViewerSetupBase( ViewerSetupBase&& ) noexcept = default;
    virtual ~ViewerSetupBase() = default;
};

} // namespace AppUtils
