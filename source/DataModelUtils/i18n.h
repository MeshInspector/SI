#pragma once
// Header-only and without "exports.h" on purpose: the PCH includes it, and DataModelUtils consumes that PCH,
// so an export macro baked in there as dllimport would clash with the project's own definitions.

// SP:: MeshLib localization
#include "MRMesh/MRExpected.h"
#include "MRViewer/MRI18n.h"

#include <string>

// forward declaration from MRLocale.h
namespace MR::Locale
{
MRVIEWER_API LocaleDomainId findDomain( const char* domainName );
}

inline constexpr const char* SMILEINSPECTOR_I18N_DOMAIN = "SmileInspector";
inline constexpr const char* SMILEINSPECTOR_I18N_ITEMS_JSON_NAME = "SmileInspectorPlugins";

// redefine the i18n macros to use SmileInspector's domain by default
#undef _tr
#undef s_tr
#undef f_tr
#define _tr( ... ) MR::Locale::translate( __VA_ARGS__, MR::Locale::findDomain( SMILEINSPECTOR_I18N_DOMAIN ) ).c_str()
#define s_tr( ... ) MR::Locale::translate( __VA_ARGS__, MR::Locale::findDomain( SMILEINSPECTOR_I18N_DOMAIN ) )
#define f_tr( ... ) \
    fmt::runtime( MR::Locale::translate( __VA_ARGS__, MR::Locale::findDomain( SMILEINSPECTOR_I18N_DOMAIN ) ) )

// _t( "literal" ) is a compile-time no-op marker (defined in MRMesh/MRMeshFwd.h as
// MR::Locale::translate_noop). It returns the literal unchanged at runtime, but the
// xgettext extraction action picks it up so the string ends up in the SmileInspector
// translation catalog. Use it for string literals that are stored now and rendered
// later by other code (which must call _tr / Locale::translate at the display site):
//
//   SCOPED_HISTORY( _t( "Delete Selection" ) );
//   AppendHistory<ChangeMeshAction>( _t( "Reset Transform" ), obj_ );
//
// Do not wrap with _t when the argument is a variable, an expression, or contains a
// "##suffix" ImGui-style ID. _t requires a plain string literal.

// DataModel returns its errors as untranslated msgids. Cancellation stays as it is:
// callers recognise it by comparing with MR::stringOperationCanceled().
inline std::string translateError( const std::string& error )
{
    if ( error == MR::stringOperationCanceled() )
        return error;
    return s_tr( error );
}
